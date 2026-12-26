#include "intelligence/process_sampler.h"
#include "core/logger.h"
#include "core/util.h"
#include "intelligence/process_catalog.h"

#include <pdh.h>
#include <pdhmsg.h>
#include <psapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <map>

namespace quadrest {
namespace {

ULONGLONG u64(const FILETIME& f) { return ((ULONGLONG)f.dwHighDateTime << 32) | f.dwLowDateTime; }

bool pdhArray(HANDLE c, std::vector<std::pair<std::wstring, double>>& out) {
    out.clear();
    if (!c) return false;
    DWORD size = 0, count = 0;
    PDH_STATUS st = PdhGetFormattedCounterArrayW(c, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &size, &count, nullptr);
    if (st != (PDH_STATUS)PDH_MORE_DATA || size == 0) return false;
    std::vector<uint64_t> buf(size / 8 + 2);
    auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buf.data());
    st = PdhGetFormattedCounterArrayW(c, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &size, &count, items);
    if (st != ERROR_SUCCESS) return false;
    for (DWORD i = 0; i < count; ++i) {
        if (items[i].FmtValue.CStatus != PDH_CSTATUS_VALID_DATA && items[i].FmtValue.CStatus != PDH_CSTATUS_NEW_DATA) continue;
        out.emplace_back(items[i].szName ? items[i].szName : L"", items[i].FmtValue.doubleValue);
    }
    return true;
}

} // namespace

ProcessSampler::~ProcessSampler() {
    if (query_) PdhCloseQuery(query_);
}

bool ProcessSampler::init() {
    if (PdhOpenQueryW(nullptr, 0, &query_) != ERROR_SUCCESS) { query_ = nullptr; return false; }
    if (PdhAddEnglishCounterW(query_, L"\\GPU Engine(*)\\Utilization Percentage", 0, &gpuCounter_) != ERROR_SUCCESS) {
        gpuCounter_ = nullptr;
        logInfo(L"Process sampler: per-process GPU counters not available (needs a WDDM 2.x driver); GPU share per app will show N/A");
    }
    return true;
}

void ProcessSampler::reset() {
    prev_.clear();
    last_.clear();
    primed_ = false;
    lastTickMs_ = 0;
}

const std::vector<intel::ProcessInfo>& ProcessSampler::sample(bool& fresh, unsigned minIntervalMs) {
    fresh = false;
    const ULONGLONG nowMs = GetTickCount64();
    if (primed_ && nowMs - lastTakenMs_ < minIntervalMs) return last_;

    // per-process GPU share: sum utilisation per engine type, take the busiest engine type (same idea as Task Manager)
    std::map<DWORD, std::map<std::wstring, double>> gpu;
    bool gpuOk = false;
    if (query_ && gpuCounter_ && PdhCollectQueryData(query_) == ERROR_SUCCESS && primed_) {
        std::vector<std::pair<std::wstring, double>> arr;
        if (pdhArray(gpuCounter_, arr)) {
            gpuOk = true;
            for (auto& [n, v] : arr) {
                size_t p = n.find(L"pid_");
                if (p == std::wstring::npos) continue;
                DWORD pid = (DWORD)_wtoi(n.c_str() + p + 4);
                size_t e = n.find(L"engtype_");
                gpu[pid][e == std::wstring::npos ? L"" : n.substr(e + 8)] += v;
            }
        }
    }

    DWORD fgPid = 0;
    if (HWND fg = GetForegroundWindow()) GetWindowThreadProcessId(fg, &fgPid);   // process id only - no title, no content

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return last_;
    std::vector<intel::ProcessInfo> out;
    std::unordered_map<DWORD, Prev> now;
    const double wall100ns = (double)(nowMs - lastTickMs_) * 10000.0;
    const double wallSec = (double)(nowMs - lastTickMs_) / 1000.0;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof pe;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID == 0) continue;
            HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
            if (!h) continue;   // protected/system processes cannot be opened with query rights: they are skipped, never touched
            FILETIME cr, ex, kr, us;
            PROCESS_MEMORY_COUNTERS pmc{};
            pmc.cb = sizeof pmc;
            IO_COUNTERS io{};
            bool t = GetProcessTimes(h, &cr, &ex, &kr, &us) != 0;
            bool m = GetProcessMemoryInfo(h, &pmc, sizeof pmc) != 0;
            bool o = GetProcessIoCounters(h, &io) != 0;
            CloseHandle(h);
            if (!t || !m) continue;
            intel::ProcessInfo pi;
            pi.pid = pe.th32ProcessID;
            pi.name = intel::lowerAscii(toUtf8(pe.szExeFile));
            pi.workingSet = pmc.WorkingSetSize;
            pi.foreground = pe.th32ProcessID == fgPid;
            pi.created = u64(cr);
            Prev cur;
            cur.cpu100ns = u64(kr) + u64(us);
            cur.io = o ? (io.ReadTransferCount + io.WriteTransferCount) : 0;
            cur.created = u64(cr);
            auto it = prev_.find(pe.th32ProcessID);
            if (primed_ && it != prev_.end() && it->second.created == cur.created && wall100ns > 0) {
                double d = (double)(cur.cpu100ns - std::min(cur.cpu100ns, it->second.cpu100ns));
                pi.cpuPct = std::clamp(100.0 * d / (wall100ns * (double)cores_), 0.0, 100.0);
                if (o && wallSec > 0) pi.ioBps = (double)(cur.io - std::min(cur.io, it->second.io)) / wallSec;
            }
            if (gpuOk) {
                pi.gpuOk = true;
                auto g = gpu.find(pe.th32ProcessID);
                if (g != gpu.end()) {
                    double best = 0;
                    for (auto& kv : g->second) best = std::max(best, kv.second);
                    pi.gpuPct = std::clamp(best, 0.0, 100.0);
                }
            }
            now[pe.th32ProcessID] = cur;
            out.push_back(std::move(pi));
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    prev_ = std::move(now);
    lastTickMs_ = nowMs;
    lastTakenMs_ = nowMs;
    if (!primed_) {            // first pass only establishes baselines; rates are not valid yet
        primed_ = true;
        last_.clear();
        return last_;
    }
    last_ = std::move(out);
    fresh = true;
    return last_;
}

} // namespace quadrest
