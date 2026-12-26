#if defined(_WIN32)
#include "telemetry/monitor.h"
#include "core/logger.h"
#include "core/util.h"
#include "providers/lhm_wmi_provider.h"
#include "providers/nvml_provider.h"
#include "providers/amd_adl_provider.h"
#include "telemetry/gpu_match.h"
#include "platform/os_info.h"

#include <pdh.h>
#include <pdhmsg.h>
#include <psapi.h>
#include <powrprof.h>
#include <tlhelp32.h>
#include <winioctl.h>
#include <dxgi.h>

#include <algorithm>
#include <bitset>
#include <map>
#include <tuple>

#ifdef _MSC_VER
#pragma comment(lib, "pdh.lib")
#pragma comment(lib, "psapi.lib")
#pragma comment(lib, "powrprof.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "advapi32.lib")
#endif

namespace quadrest {
namespace {

using Arr = std::vector<std::pair<std::wstring, double>>;

bool valid(const PDH_FMT_COUNTERVALUE& v) {
    return v.CStatus == PDH_CSTATUS_VALID_DATA || v.CStatus == PDH_CSTATUS_NEW_DATA;
}

HANDLE addCounter(HANDLE q, const wchar_t* path) {
    HANDLE c = nullptr;
    PDH_STATUS st = PdhAddEnglishCounterW(q, path, 0, &c);
    if (st != ERROR_SUCCESS) {
        logWarn(wfmt(L"Counter not available: %ls (0x%08lX)", path, (unsigned long)st));
        return nullptr;
    }
    return c;
}

bool getDouble(HANDLE c, double& out) {
    if (!c) return false;
    PDH_FMT_COUNTERVALUE v{};
    DWORD type = 0;
    if (PdhGetFormattedCounterValue(c, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &type, &v) != ERROR_SUCCESS) return false;
    if (!valid(v)) return false;
    out = v.doubleValue;
    return true;
}

bool getArray(HANDLE c, Arr& out) {
    out.clear();
    if (!c) return false;
    DWORD size = 0, count = 0;
    PDH_STATUS st = PdhGetFormattedCounterArrayW(c, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &size, &count, nullptr);
    if (st != (PDH_STATUS)PDH_MORE_DATA || size == 0) return false;
    std::vector<uint64_t> buf(size / 8 + 2); // 8-byte aligned storage
    auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buf.data());
    st = PdhGetFormattedCounterArrayW(c, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &size, &count, items);
    if (st != ERROR_SUCCESS) return false;
    out.reserve(count);
    for (DWORD i = 0; i < count; ++i) {
        if (!valid(items[i].FmtValue)) continue;
        out.emplace_back(items[i].szName ? items[i].szName : L"", items[i].FmtValue.doubleValue);
    }
    return true;
}

double clampPct(double v) { return std::clamp(v, 0.0, 100.0); }

// Same layout as Windows' PROCESSOR_POWER_INFORMATION (not declared by every toolchain's headers).
struct QProcPower { ULONG Number, MaxMhz, CurrentMhz, MhzLimit, MaxIdleState, CurrentIdleState; };

std::wstring regString(HKEY root, const wchar_t* sub, const wchar_t* name) {
    wchar_t buf[256];
    DWORD size = sizeof(buf);
    if (RegGetValueW(root, sub, name, RRF_RT_REG_SZ, nullptr, buf, &size) == ERROR_SUCCESS) return buf;
    return L"";
}

std::wstring trim(std::wstring s) {
    while (!s.empty() && iswspace(s.front())) s.erase(s.begin());
    while (!s.empty() && iswspace(s.back())) s.pop_back();
    return s;
}

std::wstring osName() {
    const auto os = platform::detectOsInfo();
    std::wstring name = fromUtf8(os.displayName());
    std::wstring ver = fromUtf8(os.displayVersion());
    std::wstring arch = fromUtf8(os.arch);
    std::wstring out = name;
    if (!ver.empty() && ver != L"Not available") out += L" " + ver;
    if (!os.buildNumber.empty()) out += L" (build " + fromUtf8(os.buildNumber) + L")";
    if (!arch.empty()) out += L" " + arch;
    return out.empty() ? L"Windows (version unknown)" : out;
}

std::wstring driveKind(wchar_t letter) {
    wchar_t path[] = L"\\\\.\\X:";
    path[4] = letter;
    HANDLE h = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return L"Unknown";
    STORAGE_PROPERTY_QUERY q{};
    q.PropertyId = StorageDeviceSeekPenaltyProperty;
    q.QueryType = PropertyStandardQuery;
    DEVICE_SEEK_PENALTY_DESCRIPTOR d{};
    DWORD ret = 0;
    BOOL ok = DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof q, &d, sizeof d, &ret, nullptr);
    CloseHandle(h);
    if (!ok) return L"Unknown";
    return d.IncursSeekPenalty ? L"HDD" : L"SSD";
}

std::wstring vendorName(UINT id) {
    switch (id) {
        case 0x10DE: return L"NVIDIA";
        case 0x1002: case 0x1022: return L"AMD";
        case 0x8086: return L"Intel";
        case 0x1414: return L"Microsoft";
        default: return L"Unknown";
    }
}

std::string nowStamp() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    char b[32];
    snprintf(b, sizeof b, "%04d-%02d-%02d %02d:%02d:%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    return b;
}

} // namespace

SystemMonitor::SystemMonitor() = default;

SystemMonitor::~SystemMonitor() {
    if (query_) PdhCloseQuery(query_);
}

void SystemMonitor::detectHardware() {
    hw_.os = osName();
    hw_.cpuName = trim(regString(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"ProcessorNameString"));
    if (hw_.cpuName.empty()) hw_.cpuName = L"Unknown CPU";

    // CPU topology
    DWORD len = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &len);
    if (len) {
        std::vector<BYTE> buf(len);
        if (GetLogicalProcessorInformationEx(RelationProcessorCore, reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data()), &len)) {
            for (DWORD off = 0; off < len;) {
                auto* p = reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data() + off);
                if (p->Relationship == RelationProcessorCore) {
                    ++hw_.physicalCores;
                    for (WORD g = 0; g < p->Processor.GroupCount; ++g)
                        hw_.logicalCores += (unsigned)std::bitset<64>((unsigned long long)p->Processor.GroupMask[g].Mask).count();
                }
                off += p->Size;
            }
        }
    }
    if (hw_.logicalCores == 0) {
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        hw_.logicalCores = si.dwNumberOfProcessors;
    }

    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof ms;
    if (GlobalMemoryStatusEx(&ms)) hw_.ramTotal = ms.ullTotalPhys;

    // GPUs via DXGI (names + dedicated VRAM only; usage comes from performance counters)
    IDXGIFactory1* f = nullptr;
    if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&f))) && f) {
        IDXGIAdapter1* a = nullptr;
        for (UINT i = 0; f->EnumAdapters1(i, &a) != DXGI_ERROR_NOT_FOUND; ++i) {
            DXGI_ADAPTER_DESC1 d{};
            if (SUCCEEDED(a->GetDesc1(&d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
                GpuAdapterInfo g;
                g.name = d.Description;
                g.vendorId = d.VendorId;
                g.deviceId = d.DeviceId;
                g.vendor = vendorName(d.VendorId);
                g.dedicatedVram = d.DedicatedVideoMemory;
                g.key = luidKey((int32_t)d.AdapterLuid.HighPart, (uint32_t)d.AdapterLuid.LowPart);
                g.integratedLikely = likelyIntegrated(g.dedicatedVram);
                hw_.gpus.push_back(g);
            }
            a->Release();
        }
        f->Release();
    } else {
        logWarn(L"DXGI factory unavailable; GPU names not detected");
    }
    // Primary adapter: largest dedicated VRAM among non-integrated GPUs, otherwise the first adapter.
    primaryGpu_ = hw_.gpus.empty() ? -1 : 0;
    uint64_t bestV = 0;
    for (size_t i = 0; i < hw_.gpus.size(); ++i)
        if (!hw_.gpus[i].integratedLikely && hw_.gpus[i].dedicatedVram > bestV) { bestV = hw_.gpus[i].dedicatedVram; primaryGpu_ = (int)i; }
    if (primaryGpu_ >= 0) vramTotal_ = hw_.gpus[(size_t)primaryGpu_].dedicatedVram;
    for (size_t i = 0; i < hw_.gpus.size(); ++i)
        logInfo(wfmt(L"GPU %u: %ls | vendor %ls (0x%04X) | dedicated %ls%ls%ls | %ls", (unsigned)i, hw_.gpus[i].name.c_str(), hw_.gpus[i].vendor.c_str(),
                     hw_.gpus[i].vendorId, formatBytes((double)hw_.gpus[i].dedicatedVram).c_str(), hw_.gpus[i].integratedLikely ? L" (likely integrated)" : L"",
                     (int)i == primaryGpu_ ? L" [primary]" : L"", hw_.gpus[i].key.c_str()));

    // Fixed drives
    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(mask & (1u << i))) continue;
        wchar_t root[] = {(wchar_t)(L'A' + i), L':', L'\\', 0};
        if (GetDriveTypeW(root) != DRIVE_FIXED) continue;
        DriveInfo d;
        d.root = root;
        d.kind = driveKind((wchar_t)(L'A' + i));
        ULARGE_INTEGER freeB{}, totalB{}, totalFree{};
        if (GetDiskFreeSpaceExW(root, &freeB, &totalB, &totalFree)) {
            d.total = totalB.QuadPart;
            d.freeBytes = freeB.QuadPart;
        }
        hw_.drives.push_back(d);
    }
}

bool SystemMonitor::init() {
    detectHardware();
    logInfo(wfmt(L"Hardware: %ls | %ls | %uC/%uT | RAM %ls | GPUs: %u | Fixed drives: %u", hw_.os.c_str(), hw_.cpuName.c_str(),
                 hw_.physicalCores, hw_.logicalCores, formatBytes((double)hw_.ramTotal).c_str(), (unsigned)hw_.gpus.size(),
                 (unsigned)hw_.drives.size()));

    if (PdhOpenQueryW(nullptr, 0, &query_) != ERROR_SUCCESS) {
        logError(L"PdhOpenQuery failed - monitoring limited to basic APIs");
        query_ = nullptr;
        return false;
    }
    cCpu_       = addCounter(query_, L"\\Processor Information(*)\\% Processor Time");
    cDiskTime_  = addCounter(query_, L"\\PhysicalDisk(_Total)\\% Disk Time");
    cDiskRead_  = addCounter(query_, L"\\PhysicalDisk(_Total)\\Disk Read Bytes/sec");
    cDiskWrite_ = addCounter(query_, L"\\PhysicalDisk(_Total)\\Disk Write Bytes/sec");
    cDiskLat_   = addCounter(query_, L"\\PhysicalDisk(_Total)\\Avg. Disk sec/Transfer");
    cPagefile_  = addCounter(query_, L"\\Paging File(_Total)\\% Usage");
    cPagesIn_   = addCounter(query_, L"\\Memory\\Pages Input/sec");
    cGpuEng_    = addCounter(query_, L"\\GPU Engine(*)\\Utilization Percentage");
    cGpuMem_    = addCounter(query_, L"\\GPU Adapter Memory(*)\\Dedicated Usage");
    cGpuShared_ = addCounter(query_, L"\\GPU Adapter Memory(*)\\Shared Usage");
    cTemp_      = addCounter(query_, L"\\Thermal Zone Information(*)\\Temperature");
    // Vendor providers are optional and independent: each one that finds its driver is kept (a hybrid laptop can use NVML + ADL).
    {
        auto nv = std::make_unique<NvmlProvider>();
        if (nv->init()) gpuProvs_.push_back(std::move(nv));
        auto amd = std::make_unique<AmdAdlProvider>();
        if (amd->init()) gpuProvs_.push_back(std::move(amd));
    }
    bindGpuProviders();
    lhm_ = std::make_unique<LhmWmiProvider>();
    prime();
    return true;
}

void SystemMonitor::bindGpuProviders() {
    gpuBind_.assign(hw_.gpus.size(), GpuBind{});
    for (auto& prov : gpuProvs_) {
        std::vector<size_t> idx;
        std::vector<std::wstring> names;
        for (size_t i = 0; i < hw_.gpus.size(); ++i)
            if (hw_.gpus[i].vendorId == prov->vendorId()) { idx.push_back(i); names.push_back(hw_.gpus[i].name); }
        auto m = matchGpus(names, prov->deviceNames());
        for (size_t k = 0; k < idx.size(); ++k) {
            if (m[k] < 0) {
                logInfo(wfmt(L"GPU %u (%ls): no %ls device could be paired - using Windows counters", (unsigned)idx[k], names[k].c_str(), prov->id()));
                continue;
            }
            gpuBind_[idx[k]] = GpuBind{prov.get(), (size_t)m[k]};
            logInfo(wfmt(L"GPU %u (%ls) <- %ls device %d", (unsigned)idx[k], names[k].c_str(), prov->id(), m[k]));
        }
    }
}

std::wstring SystemMonitor::providerSummary() const {
    std::wstring vp;
    for (auto& p : gpuProvs_) vp += (vp.empty() ? L"" : L" + ") + std::wstring(p->id());
    return wfmt(L"Providers:  Windows PDH + DXGI (all GPUs)  |  Vendor GPU providers: %ls  |  LibreHardwareMonitor WMI (CPU/Intel/any GPU temps): %ls  |  GPUs: %u",
                vp.empty() ? L"none found (NVML / ADL)" : vp.c_str(),
                (lhm_ && lhm_->connected()) ? L"connected" : L"not running", (unsigned)hw_.gpus.size());
}

void SystemMonitor::prime() {
    if (query_) PdhCollectQueryData(query_);
}

void SystemMonitor::refreshTopMemory() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    std::map<std::wstring, ProcMem> agg;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof pe;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID == 0) continue;
            HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
            if (!h) continue; // protected/system processes: skipped, never touched
            PROCESS_MEMORY_COUNTERS_EX pmc{};
            pmc.cb = sizeof pmc;
            if (GetProcessMemoryInfo(h, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof pmc)) {
                auto& m = agg[pe.szExeFile];
                m.name = pe.szExeFile;
                m.bytes += pmc.WorkingSetSize;
                m.count++;
            }
            CloseHandle(h);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    std::vector<ProcMem> v;
    v.reserve(agg.size());
    for (auto& kv : agg) v.push_back(kv.second);
    std::sort(v.begin(), v.end(), [](const ProcMem& a, const ProcMem& b) { return a.bytes > b.bytes; });
    if (v.size() > 6) v.resize(6);
    topMem_ = std::move(v);
}

Snapshot SystemMonitor::sample() {
    Snapshot s;
    s.timestamp = nowStamp();
    bool collected = query_ && PdhCollectQueryData(query_) == ERROR_SUCCESS;

    // ---- CPU load ----
    bool haveTotal = false;
    Arr arr;
    if (collected && getArray(cCpu_, arr)) {
        std::vector<std::tuple<int, int, double>> cores;
        for (auto& [n, v] : arr) {
            if (n == L"_Total") { s.cpuTotal = clampPct(v); haveTotal = true; continue; }
            if (n.find(L"_Total") != std::wstring::npos) continue; // per-group totals
            size_t comma = n.find(L',');
            if (comma == std::wstring::npos) continue;
            cores.emplace_back(_wtoi(n.substr(0, comma).c_str()), _wtoi(n.substr(comma + 1).c_str()), clampPct(v));
        }
        std::sort(cores.begin(), cores.end());
        for (auto& c : cores) s.perCore.push_back(std::get<2>(c));
    }
    {   // GetSystemTimes fallback keeps total CPU working even if PDH is broken
        FILETIME fi, fk, fu;
        if (GetSystemTimes(&fi, &fk, &fu)) {
            auto u64 = [](FILETIME f) { return ((ULONGLONG)f.dwHighDateTime << 32) | f.dwLowDateTime; };
            ULONGLONG i = u64(fi), k = u64(fk), u = u64(fu);
            if (!haveTotal && prevKernel_) {
                ULONGLONG dTotal = (k - prevKernel_) + (u - prevUser_);
                ULONGLONG dIdle = i - prevIdle_;
                if (dTotal > 0) s.cpuTotal = clampPct(100.0 * (double)(dTotal - dIdle) / (double)dTotal);
            }
            prevIdle_ = i; prevKernel_ = k; prevUser_ = u;
        }
    }

    // ---- CPU clock (as reported by Windows power management) ----
    {
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        std::vector<QProcPower> ppi(si.dwNumberOfProcessors);
        if (CallNtPowerInformation(ProcessorInformation, nullptr, 0, ppi.data(), (ULONG)(ppi.size() * sizeof(ppi[0]))) == 0 && !ppi.empty()) {
            double sum = 0;
            for (auto& p : ppi) sum += p.CurrentMhz;
            s.cpuMhz = sum / (double)ppi.size();
            s.cpuClockOk = s.cpuMhz > 0;
        }
    }

    // ---- CPU temperature (ACPI thermal zones only; real die temp needs vendor providers - later phase) ----
    if (lhm_) {
        CpuTempReading r;
        if (lhm_->read(r) && r.ok) { s.cpuTempOk = true; s.cpuTempC = r.tempC; s.cpuTempSrc = L"LibreHardwareMonitor"; }
    }
    if (!s.cpuTempOk && collected && getArray(cTemp_, arr) && !arr.empty()) {
        double best = -1;
        for (auto& kv : arr) {
            double c = kv.second - 273.15;
            if (c > 1.0 && c < 120.0) best = std::max(best, c);
        }
        if (best > 0) { s.cpuTempOk = true; s.cpuTempC = best; s.cpuTempSrc = L"ACPI zone"; }
    }

    // ---- Memory ----
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof ms;
    if (GlobalMemoryStatusEx(&ms)) {
        s.ramTotal = ms.ullTotalPhys;
        s.ramAvail = ms.ullAvailPhys;
        s.ramLoadPct = (double)ms.dwMemoryLoad;
    }
    PERFORMANCE_INFORMATION pi{};
    pi.cb = sizeof pi;
    if (GetPerformanceInfo(&pi, sizeof pi)) {
        s.commitUsed = (uint64_t)pi.CommitTotal * pi.PageSize;
        s.commitLimit = (uint64_t)pi.CommitLimit * pi.PageSize;
    }
    double v = 0;
    if (collected && getDouble(cPagefile_, v)) { s.pagefileOk = true; s.pagefilePct = clampPct(v); }
    if (collected && getDouble(cPagesIn_, v) && v >= 0) { s.pagesInputOk = true; s.pagesInputPerSec = v; }

    // ---- Disk ----
    if (collected) {
        double t = 0, r = 0, w = 0, l = 0;
        bool a = getDouble(cDiskTime_, t);
        bool b = getDouble(cDiskRead_, r);
        bool c = getDouble(cDiskWrite_, w);
        bool d = getDouble(cDiskLat_, l);
        s.diskOk = a || b || c;
        if (a) s.diskActivePct = clampPct(t);
        if (b) s.diskReadBps = r;
        if (c) s.diskWriteBps = w;
        if (d) s.diskLatencyMs = l * 1000.0;
    }

    sampleGpus(s, collected);

    if (tick_++ % 3 == 0) refreshTopMemory();
    return s;
}

void SystemMonitor::sampleGpus(Snapshot& s, bool collected) {
    using TypeSums = std::map<std::wstring, double>;
    std::map<std::wstring, TypeSums> engByLuid;   // luid -> engine type -> % summed over processes
    std::map<std::wstring, double> dedByLuid, shByLuid;
    TypeSums aggregate;                           // fallback when instance names carry no luid
    Arr arr;
    if (collected && getArray(cGpuEng_, arr))
        for (auto& [n, val] : arr) {
            std::wstring et = engineType(n);
            if (et.empty()) continue;
            aggregate[et] += val;
            std::wstring k = luidKeyFromInstance(n);
            if (!k.empty()) engByLuid[k][et] += val;
        }
    if (collected && getArray(cGpuMem_, arr))
        for (auto& [n, val] : arr) { std::wstring k = luidKeyFromInstance(n); if (!k.empty()) dedByLuid[k] += val; }
    if (collected && getArray(cGpuShared_, arr))
        for (auto& [n, val] : arr) { std::wstring k = luidKeyFromInstance(n); if (!k.empty()) shByLuid[k] += val; }

    // LibreHardwareMonitor (optional, any vendor incl. Intel): pair its GPU entries with adapters of the same vendor.
    std::vector<int> lhmFor(hw_.gpus.size(), -1);
    if (lhm_) {
        const auto& lg = lhm_->gpus();
        std::vector<bool> taken(lg.size(), false);
        for (size_t vi = 0; vi < hw_.gpus.size(); ++vi) {
            unsigned vid = hw_.gpus[vi].vendorId;
            bool done = false;
            for (size_t k = 0; k < vi; ++k) if (hw_.gpus[k].vendorId == vid) done = true;
            if (done) continue; // handle each vendor once
            std::vector<size_t> ad, cand;
            std::vector<std::wstring> an, cn;
            for (size_t i = 0; i < hw_.gpus.size(); ++i)
                if (hw_.gpus[i].vendorId == vid) { ad.push_back(i); an.push_back(hw_.gpus[i].name); }
            for (size_t j = 0; j < lg.size(); ++j)
                if (!taken[j] && (lg[j].vendorId == vid || lg[j].vendorId == 0)) { cand.push_back(j); cn.push_back(lg[j].name); }
            auto m = matchGpus(an, cn);
            for (size_t k = 0; k < ad.size(); ++k)
                if (m[k] >= 0) { lhmFor[ad[k]] = (int)cand[(size_t)m[k]]; taken[cand[(size_t)m[k]]] = true; }
        }
        if (!lhmLogged_ && lhm_->connected()) {
            lhmLogged_ = true;
            logInfo(wfmt(L"LibreHardwareMonitor reports %u GPU sensor group(s)", (unsigned)lg.size()));
        }
    }

    s.gpus.clear();
    for (size_t i = 0; i < hw_.gpus.size(); ++i) {
        const GpuAdapterInfo& ai = hw_.gpus[i];
        GpuSample g;
        g.index = (unsigned)i;
        g.name = ai.name;
        g.vendor = ai.vendor;
        g.vendorId = ai.vendorId;
        g.integratedLikely = ai.integratedLikely;
        g.vramTotal = ai.dedicatedVram;

        // 1) Windows counters, per adapter (works for every vendor on WDDM 2.x+)
        auto e = engByLuid.find(ai.key);
        const TypeSums* ts = e != engByLuid.end() ? &e->second : (hw_.gpus.size() == 1 && engByLuid.empty() && !aggregate.empty() ? &aggregate : nullptr);
        if (ts) {
            double best = 0;
            for (auto& kv : *ts) best = std::max(best, kv.second);
            g.utilOk = true;
            g.utilPct = clampPct(best);
        }
        auto d = dedByLuid.find(ai.key);
        if (d != dedByLuid.end()) { g.vramOk = true; g.vramUsed = (uint64_t)d->second; }
        auto sh = shByLuid.find(ai.key);
        if (sh != shByLuid.end()) { g.sharedOk = true; g.sharedUsed = (uint64_t)sh->second; }

        // 2) vendor provider (richer: temperature, power, clocks, fan, exact VRAM)
        if (i < gpuBind_.size() && gpuBind_[i].prov) {
            GpuReading r;
            if (gpuBind_[i].prov->readDevice(gpuBind_[i].dev, r)) {
                g.source = gpuBind_[i].prov->id();
                if (r.utilOk) { g.utilOk = true; g.utilPct = clampPct(r.utilPct); }
                if (r.memOk) { g.vramOk = true; g.vramUsed = r.memUsed; if (r.memTotal) g.vramTotal = r.memTotal; }
                if (r.tempOk) { g.tempOk = true; g.tempC = r.tempC; }
                if (r.powerOk) { g.powerOk = true; g.powerW = r.powerW; }
                if (r.clockOk) { g.clockOk = true; g.clockMhz = r.clockMhz; }
                if (r.fanOk) { g.fanOk = true; g.fanPct = r.fanPct; }
            }
        }
        // 3) LibreHardwareMonitor fills only what is still missing (this is how Intel GPUs get temperature/power)
        if (lhm_ && lhmFor[i] >= 0) {
            const GpuReading& r = lhm_->gpus()[(size_t)lhmFor[i]].r;
            bool used = false;
            if (!g.tempOk && r.tempOk) { g.tempOk = true; g.tempC = r.tempC; used = true; }
            if (!g.powerOk && r.powerOk) { g.powerOk = true; g.powerW = r.powerW; used = true; }
            if (!g.clockOk && r.clockOk) { g.clockOk = true; g.clockMhz = r.clockMhz; used = true; }
            if (!g.utilOk && r.utilOk) { g.utilOk = true; g.utilPct = clampPct(r.utilPct); used = true; }
            if (used && wcscmp(g.source, L"Windows counters") == 0) g.source = L"LibreHardwareMonitor";
        }
        s.gpus.push_back(std::move(g));
    }

    // Legacy single-GPU fields mirror the primary adapter.
    s.primaryGpu = primaryGpu_;
    if (primaryGpu_ >= 0 && (size_t)primaryGpu_ < s.gpus.size()) {
        const GpuSample& p = s.gpus[(size_t)primaryGpu_];
        s.gpuSrc = p.source;
        s.gpuLoadOk = p.utilOk;   s.gpuLoadPct = p.utilPct;
        s.gpuVramOk = p.vramOk;   s.gpuVramUsed = p.vramUsed;
        s.gpuSharedOk = p.sharedOk; s.gpuSharedUsed = p.sharedUsed;
        s.gpuTempOk = p.tempOk;   s.gpuTempC = p.tempC;
        s.gpuPowerOk = p.powerOk; s.gpuPowerW = p.powerW;
        s.gpuClockOk = p.clockOk; s.gpuClockMhz = p.clockMhz;
        s.gpuFanOk = p.fanOk;     s.gpuFanPct = p.fanPct;
        if (p.vramTotal) vramTotal_ = p.vramTotal;
    }
}

} // namespace quadrest

#endif // _WIN32
