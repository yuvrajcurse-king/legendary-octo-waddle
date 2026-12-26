#include "optimizer/win_backend.h"
#include <psapi.h>

namespace quadrest::opt {
namespace {

// PROCESS_POWER_THROTTLING_STATE (Windows 10 1709+). Declared locally so that older SDK / MinGW headers build too; the layout is the documented one.
struct PowerThrottlingState { ULONG Version; ULONG ControlMask; ULONG StateMask; };
constexpr ULONG kThrottlingVersion = 1, kThrottlingExecutionSpeed = 0x1;
constexpr int kProcessPowerThrottlingClass = 4;     // PROCESS_INFORMATION_CLASS::ProcessPowerThrottling

using GetPIFn = BOOL(WINAPI*)(HANDLE, int, LPVOID, DWORD);
using SetPIFn = BOOL(WINAPI*)(HANDLE, int, LPVOID, DWORD);
GetPIFn getPI() { static auto f = reinterpret_cast<GetPIFn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetProcessInformation"))); return f; }
SetPIFn setPI() { static auto f = reinterpret_cast<SetPIFn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessInformation"))); return f; }

// K32GetProcessMemoryInfo lives in kernel32 on Windows 7+ (documented as GetProcessMemoryInfo in psapi.h); loaded dynamically so
// that older SDK / MinGW import libraries build too. PROCESS_QUERY_LIMITED_INFORMATION is enough for it.
using GetPMIFn = BOOL(WINAPI*)(HANDLE, PROCESS_MEMORY_COUNTERS*, DWORD);
GetPMIFn getPMI() { static auto f = reinterpret_cast<GetPMIFn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "K32GetProcessMemoryInfo"))); return f; }
uint64_t workingSetOf(HANDLE h) {
    PROCESS_MEMORY_COUNTERS pmc{};
    pmc.cb = sizeof pmc;
    return getPMI() && getPMI()(h, &pmc, sizeof pmc) ? (uint64_t)pmc.WorkingSetSize : 0;
}

uint64_t u64(const FILETIME& f) { return ((uint64_t)f.dwHighDateTime << 32) | f.dwLowDateTime; }

BackendStatus fromError(DWORD e) {
    if (e == ERROR_ACCESS_DENIED || e == ERROR_PRIVILEGE_NOT_HELD) return BackendStatus::AccessDenied;
    if (e == ERROR_INVALID_PARAMETER || e == ERROR_NOT_FOUND) return BackendStatus::Gone;   // OpenProcess reports a missing pid as invalid parameter
    return BackendStatus::Failed;
}

struct Handle {
    HANDLE h = nullptr;
    ~Handle() { if (h) CloseHandle(h); }
};

// Opens the process and checks that it is still the same instance (creation time) - pid reuse safety.
BackendStatus open(uint32_t pid, uint64_t created, DWORD rights, Handle& out) {
    if (pid <= 4) return BackendStatus::AccessDenied;
    out.h = OpenProcess(rights | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!out.h) return fromError(GetLastError());
    FILETIME c, e, k, u;
    if (!GetProcessTimes(out.h, &c, &e, &k, &u)) return BackendStatus::Failed;
    if (e.dwHighDateTime != 0 || e.dwLowDateTime != 0) return BackendStatus::Gone;          // exit time set: already terminated
    if (created != 0 && u64(c) != created) return BackendStatus::Gone;
    return BackendStatus::Ok;
}

} // namespace

BackendStatus WinProcessBackend::query(uint32_t pid, ProcState& out) {
    out = {};
    Handle h;
    BackendStatus s = open(pid, 0, 0, h);
    if (s != BackendStatus::Ok) return s;
    FILETIME c, e, k, u;
    GetProcessTimes(h.h, &c, &e, &k, &u);
    out.alive = true;
    out.created = u64(c);
    out.priorityClass = GetPriorityClass(h.h);
    out.workingSet = workingSetOf(h.h);
    DWORD_PTR pm = 0, sm = 0;
    if (GetProcessAffinityMask(h.h, &pm, &sm)) { out.affinityMask = pm; out.systemMask = sm; }
    PowerThrottlingState st{kThrottlingVersion, 0, 0};
    if (getPI() && getPI()(h.h, kProcessPowerThrottlingClass, &st, sizeof st)) {
        out.ecoQosControlled = (st.ControlMask & kThrottlingExecutionSpeed) != 0;
        out.ecoQosOn = out.ecoQosControlled && (st.StateMask & kThrottlingExecutionSpeed) != 0;
    }
    return BackendStatus::Ok;
}

BackendStatus WinProcessBackend::setPriority(uint32_t pid, uint64_t created, uint32_t cls) {
    Handle h;
    BackendStatus s = open(pid, created, PROCESS_SET_INFORMATION, h);
    if (s != BackendStatus::Ok) return s;
    if (cls != 0x20 && cls != 0x4000 && cls != 0x40) return BackendStatus::Unsupported;    // QUADREST only ever sets Normal / Below normal / Idle - never raises
    return SetPriorityClass(h.h, cls) ? BackendStatus::Ok : fromError(GetLastError());
}

BackendStatus WinProcessBackend::setAffinity(uint32_t pid, uint64_t created, uint64_t mask) {
    Handle h;
    BackendStatus s = open(pid, created, PROCESS_SET_INFORMATION, h);
    if (s != BackendStatus::Ok) return s;
    DWORD_PTR pm = 0, sm = 0;
    if (!GetProcessAffinityMask(h.h, &pm, &sm)) return fromError(GetLastError());
    const uint64_t m = mask & (uint64_t)sm;
    if (m == 0) return BackendStatus::Unsupported;                                          // never an empty mask
    return SetProcessAffinityMask(h.h, (DWORD_PTR)m) ? BackendStatus::Ok : fromError(GetLastError());
}

BackendStatus WinProcessBackend::setEcoQos(uint32_t pid, uint64_t created, bool on) {
    if (!setPI()) return BackendStatus::Unsupported;
    Handle h;
    BackendStatus s = open(pid, created, PROCESS_SET_INFORMATION, h);
    if (s != BackendStatus::Ok) return s;
    PowerThrottlingState st{kThrottlingVersion, kThrottlingExecutionSpeed, on ? kThrottlingExecutionSpeed : 0};
    return setPI()(h.h, kProcessPowerThrottlingClass, &st, sizeof st) ? BackendStatus::Ok : fromError(GetLastError());
}

BackendStatus WinProcessBackend::resetEcoQos(uint32_t pid, uint64_t created) {
    if (!setPI()) return BackendStatus::Unsupported;
    Handle h;
    BackendStatus s = open(pid, created, PROCESS_SET_INFORMATION, h);
    if (s != BackendStatus::Ok) return s;
    PowerThrottlingState st{kThrottlingVersion, 0, 0};                                       // ControlMask 0 = hand control back to Windows
    return setPI()(h.h, kProcessPowerThrottlingClass, &st, sizeof st) ? BackendStatus::Ok : fromError(GetLastError());
}

BackendStatus WinProcessBackend::trimWorkingSet(uint32_t pid, uint64_t created) {
    Handle h;
    BackendStatus s = open(pid, created, PROCESS_SET_QUOTA, h);          // the minimum right that SetProcessWorkingSetSizeEx needs
    if (s != BackendStatus::Ok) return s;
    // (SIZE_T)-1 for both limits = "remove as many pages as possible from the working set". Nothing is terminated, suspended or
    // modified: Windows keeps the pages in the standby list / pagefile and faults them back in when the program touches them.
    return SetProcessWorkingSetSizeEx(h.h, (SIZE_T)-1, (SIZE_T)-1, 0) ? BackendStatus::Ok : fromError(GetLastError());
}

namespace {
uint64_t systemCacheBytes() {
    PERFORMANCE_INFORMATION pi{};
    pi.cb = sizeof pi;
    return GetPerformanceInfo(&pi, sizeof pi) ? (uint64_t)pi.SystemCache * (uint64_t)pi.PageSize : 0;
}
bool enableQuotaPrivilege() {       // SetSystemFileCacheSize needs SeIncreaseQuotaPrivilege (present for administrators, disabled by default)
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &tok)) return false;
    TOKEN_PRIVILEGES tp{};
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    bool ok = LookupPrivilegeValueW(nullptr, L"SeIncreaseQuotaPrivilege", &tp.Privileges[0].Luid) && AdjustTokenPrivileges(tok, FALSE, &tp, 0, nullptr, nullptr) && GetLastError() == ERROR_SUCCESS;
    CloseHandle(tok);
    return ok;
}
} // namespace

BackendStatus WinProcessBackend::trimSystemCache(uint64_t& before, uint64_t& after) {
    before = after = systemCacheBytes();
    if (!enableQuotaPrivilege()) return BackendStatus::AccessDenied;
    // (SIZE_T)-1 for both limits = flush the system file cache working set. Files are not touched; pages are re-read on demand.
    if (!SetSystemFileCacheSize((SIZE_T)-1, (SIZE_T)-1, 0)) return fromError(GetLastError());
    after = systemCacheBytes();
    return BackendStatus::Ok;
}

} // namespace quadrest::opt
