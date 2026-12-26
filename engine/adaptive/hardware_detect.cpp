#include "adaptive/hardware_detect.h"
#include "core/logger.h"
#include "core/util.h"
#include <intrin.h>
#include <winioctl.h>
#include <algorithm>
#include <cstring>

namespace quadrest {
namespace {

adapt::CpuVendor cpuVendorFromName(const std::wstring& name, bool arm) {
    if (arm) return adapt::CpuVendor::Arm;
    std::wstring n = name;
    for (auto& c : n) c = (wchar_t)towlower(c);
    if (n.find(L"intel") != std::wstring::npos) return adapt::CpuVendor::Intel;
    if (n.find(L"amd") != std::wstring::npos || n.find(L"ryzen") != std::wstring::npos) return adapt::CpuVendor::Amd;
    return n.empty() ? adapt::CpuVendor::Unknown : adapt::CpuVendor::Other;
}

bool hypervisorPresent() {
#if defined(_M_X64) || defined(__x86_64__)
    int r[4] = {0, 0, 0, 0};
    __cpuid(r, 1);
    return (r[2] & (1 << 31)) != 0;      // CPUID.1:ECX[31] = "running under a hypervisor"
#else
    return false;
#endif
}

uint32_t windowsBuild() {
    using RtlGetVersionFn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
    RTL_OSVERSIONINFOW vi{};
    vi.dwOSVersionInfoSize = sizeof vi;
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    auto fn = nt ? reinterpret_cast<RtlGetVersionFn>(reinterpret_cast<void*>(GetProcAddress(nt, "RtlGetVersion"))) : nullptr;
    if (!fn || fn(&vi) != 0) return 0;
    return vi.dwMajorVersion >= 10 ? vi.dwBuildNumber : 0;     // below Windows 10 nothing of this layer applies: 0 = unknown
}

bool isElevated() {
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return false;
    TOKEN_ELEVATION e{};
    DWORD n = 0;
    bool r = GetTokenInformation(tok, TokenElevation, &e, sizeof e, &n) && e.TokenIsElevated;
    CloseHandle(tok);
    return r;
}

bool isArm64() {
    using IsWow64Process2Fn = BOOL(WINAPI*)(HANDLE, USHORT*, USHORT*);
    auto fn = reinterpret_cast<IsWow64Process2Fn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "IsWow64Process2")));
    if (!fn) return false;
    USHORT proc = 0, nat = 0;
    return fn(GetCurrentProcess(), &proc, &nat) && nat == 0xAA64;      // IMAGE_FILE_MACHINE_ARM64
}

// Bus type of the drive that holds the Windows directory: NVMe / SATA(ATA) / other. Needs no administrator rights.
adapt::StorageKind kindOfVolume(wchar_t letter, const std::wstring& seekKind) {
    wchar_t path[] = L"\\\\.\\X:";
    path[4] = letter;
    HANDLE h = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    adapt::StorageKind k = adapt::StorageKind::Unknown;
    if (seekKind == L"HDD") k = adapt::StorageKind::Hdd;
    else if (seekKind == L"SSD") k = adapt::StorageKind::SataSsd;
    if (h == INVALID_HANDLE_VALUE) return k;
    STORAGE_PROPERTY_QUERY q{};
    q.PropertyId = StorageDeviceProperty;
    q.QueryType = PropertyStandardQuery;
    alignas(8) BYTE buf[1024]{};
    DWORD ret = 0;
    if (DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof q, buf, sizeof buf, &ret, nullptr) && ret >= sizeof(STORAGE_DEVICE_DESCRIPTOR)) {
        const auto* d = reinterpret_cast<const STORAGE_DEVICE_DESCRIPTOR*>(buf);
        if (d->BusType == BusTypeNvme) k = adapt::StorageKind::Nvme;
    }
    CloseHandle(h);
    return k;
}

} // namespace

adapt::HardwareProfile detectHardwareProfile(const HardwareInfo& hw, const intel::CpuTopology& topo) {
    adapt::HardwareProfile p;
    p.cpuName = toUtf8(hw.cpuName);
    p.arm64 = isArm64();
    p.cpuVendor = cpuVendorFromName(hw.cpuName, p.arm64);
    p.physicalCores = hw.physicalCores;
    p.logicalCores = hw.logicalCores;
    adapt::applyTopology(p, topo);          // overrides the counts with the (more precise) topology when available
    p.ramBytes = hw.ramTotal;
    p.windowsBuild = windowsBuild();
    p.virtualMachine = hypervisorPresent();
    p.elevated = isElevated();

    for (const auto& g : hw.gpus) {
        adapt::GpuProfile gp;
        gp.vendor = adapt::gpuVendorFromPci(g.vendorId);
        gp.name = toUtf8(g.name);
        gp.integrated = g.integratedLikely;
        gp.vramBytes = g.dedicatedVram;
        p.gpus.push_back(std::move(gp));
    }

    wchar_t winDir[MAX_PATH] = {0};
    GetWindowsDirectoryW(winDir, MAX_PATH);
    const wchar_t sysLetter = winDir[0] ? (wchar_t)towupper(winDir[0]) : L'C';
    for (const auto& d : hw.drives) {
        if (d.root.empty()) continue;
        const adapt::StorageKind k = kindOfVolume((wchar_t)towupper(d.root[0]), d.kind);
        if (k == adapt::StorageKind::Hdd) p.anyHdd = true;
        if (k == adapt::StorageKind::Nvme) p.anyNvme = true;
        if ((wchar_t)towupper(d.root[0]) == sysLetter) p.systemStorage = k;
    }

    SYSTEM_POWER_STATUS sps{};
    if (GetSystemPowerStatus(&sps)) p.batteryPresent = sps.BatteryFlag != 128 && sps.BatteryFlag != 255;   // 128 = no system battery, 255 = unknown
    // Platform role (Mobile / Desktop / Workstation / Slate / Server) as reported by the OS power manager.
    using RoleFn = POWER_PLATFORM_ROLE(WINAPI*)(ULONG);
    HMODULE pp = LoadLibraryExW(L"powrprof.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto roleFn = pp ? reinterpret_cast<RoleFn>(reinterpret_cast<void*>(GetProcAddress(pp, "PowerDeterminePlatformRoleEx"))) : nullptr;
    if (roleFn) {
        switch ((int)roleFn(2 /*POWER_PLATFORM_ROLE_V2*/)) {
            case 1: case 3: case 4: p.form = adapt::FormFactor::Desktop; break;      // Desktop, Workstation, SOHO server
            case 2: p.form = adapt::FormFactor::Laptop; break;                       // Mobile
            case 8: p.form = adapt::FormFactor::Tablet; break;                       // Slate
            case 5: case 6: case 7: p.form = adapt::FormFactor::Server; break;       // Enterprise / Performance server, Maximum
            default: break;
        }
    }
    if (pp) FreeLibrary(pp);
    if (p.form == adapt::FormFactor::Unknown && p.batteryPresent) p.form = adapt::FormFactor::Laptop;

    logInfo(wfmt(L"Hardware profile: %ls | %u logical / %u physical | hybrid %ls | L3 domains %u | groups %u | RAM %.1f GB | system drive %ls | form %ls | Windows build %lu | VM %ls | admin %ls",
                 fromUtf8(adapt::cpuVendorName(p.cpuVendor)).c_str(), p.logicalCores, p.physicalCores, p.hybrid() ? L"yes" : L"no", p.l3Domains, p.processorGroups, p.ramGb(),
                 fromUtf8(adapt::storageKindName(p.systemStorage)).c_str(), fromUtf8(adapt::formFactorName(p.form)).c_str(), (unsigned long)p.windowsBuild,
                 p.virtualMachine ? L"yes" : L"no", p.elevated ? L"yes" : L"no"));
    return p;
}

bool updateTelemetryCaps(adapt::HardwareProfile& hp, const Snapshot& s) {
    adapt::TelemetryCaps c;
    c.cpuLoad = true;
    c.cpuTemp = s.cpuTempOk;
    c.cpuClock = s.cpuClockOk;
    c.diskLatency = s.diskOk;
    c.pagesInput = s.pagesInputOk;
    for (const auto& g : s.gpus) {
        c.gpuUtil = c.gpuUtil || g.utilOk;
        c.gpuTemp = c.gpuTemp || g.tempOk;
    }
    for (size_t i = 0; i < hp.gpus.size() && i < s.gpus.size(); ++i) hp.gpus[i].tempTelemetry = s.gpus[i].tempOk;
    const bool changed = !(c == hp.tel);
    hp.tel = c;
    return changed;
}

adapt::PowerContext readPowerContext() {
    adapt::PowerContext pc;
    SYSTEM_POWER_STATUS s{};
    if (GetSystemPowerStatus(&s)) {
        pc.onBattery = s.ACLineStatus == 0;                         // 0 offline, 1 online, 255 unknown
        pc.batteryPct = s.BatteryLifePercent <= 100 ? (int)s.BatteryLifePercent : -1;
        pc.batterySaver = (s.SystemStatusFlag & 1) != 0;            // battery saver on
    }
    return pc;
}

} // namespace quadrest
