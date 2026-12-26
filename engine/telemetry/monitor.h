#pragma once
// QUADREST - monitoring engine (read-only: never modifies the system).
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "providers/provider.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "providers/lhm_wmi_provider.h"
#endif

namespace quadrest {

struct ProcMem { std::wstring name; uint64_t bytes = 0; unsigned count = 0; };
// One DXGI adapter (every vendor). `key` is the luid string Windows uses in its GPU performance-counter instances.
struct GpuAdapterInfo {
    std::wstring name, vendor, key;
    uint32_t vendorId = 0, deviceId = 0;
    uint64_t dedicatedVram = 0;
    bool integratedLikely = false; // heuristic: <= 512 MB dedicated memory (shares system RAM)
};
struct DriveInfo { std::wstring root, kind; uint64_t total = 0, freeBytes = 0; };

struct HardwareInfo {
    std::wstring os, cpuName;
    unsigned physicalCores = 0, logicalCores = 0;
    uint64_t ramTotal = 0;
    std::vector<GpuAdapterInfo> gpus;
    std::vector<DriveInfo> drives;
};

// Live reading of ONE graphics adapter. Every field has an Ok flag - unavailable data is never guessed.
struct GpuSample {
    unsigned index = 0;            // index into HardwareInfo::gpus
    std::wstring name, vendor;
    uint32_t vendorId = 0;
    bool integratedLikely = false;
    const wchar_t* source = L"Windows counters"; // best source that contributed: NVML / ADL / LibreHardwareMonitor / Windows counters
    bool utilOk = false;   double utilPct = 0;
    bool vramOk = false;   uint64_t vramUsed = 0, vramTotal = 0;
    bool sharedOk = false; uint64_t sharedUsed = 0;
    bool tempOk = false;   double tempC = 0;
    bool powerOk = false;  double powerW = 0;
    bool clockOk = false;  double clockMhz = 0;
    bool fanOk = false;    double fanPct = 0;
};

// Every metric has an "Ok" flag. If Windows does not expose it, it is reported as unavailable - never faked.
struct Snapshot {
    std::string timestamp;
    double cpuTotal = 0;
    std::vector<double> perCore;
    bool cpuClockOk = false;  double cpuMhz = 0;
    bool cpuTempOk = false;   double cpuTempC = 0;   const wchar_t* cpuTempSrc = L"";
    uint64_t ramTotal = 0, ramAvail = 0, commitUsed = 0, commitLimit = 0;
    double ramLoadPct = 0;
    bool pagefileOk = false;  double pagefilePct = 0;
    bool pagesInputOk = false; double pagesInputPerSec = 0;   // hard-fault read rate (Phase 3 memory pressure signal)
    bool diskOk = false;      double diskActivePct = 0, diskReadBps = 0, diskWriteBps = 0, diskLatencyMs = 0;
    bool gpuLoadOk = false;   double gpuLoadPct = 0;
    bool gpuVramOk = false;   uint64_t gpuVramUsed = 0;
    const wchar_t* gpuSrc = L"Windows counters";
    bool gpuTempOk = false;   double gpuTempC = 0;
    bool gpuSharedOk = false; uint64_t gpuSharedUsed = 0; // integrated GPUs use shared system RAM
    bool gpuPowerOk = false;  double gpuPowerW = 0;
    bool gpuClockOk = false;  double gpuClockMhz = 0;
    bool gpuFanOk = false;    double gpuFanPct = 0;
    // All graphics adapters (hybrid laptops, multi-GPU). The gpu* fields above mirror the PRIMARY adapter
    // (largest dedicated-VRAM adapter, otherwise the first one) so single-GPU consumers keep working.
    std::vector<GpuSample> gpus;
    int primaryGpu = -1;
};

class SystemMonitor {
public:
    SystemMonitor();
    ~SystemMonitor();
    SystemMonitor(const SystemMonitor&) = delete;
    SystemMonitor& operator=(const SystemMonitor&) = delete;

    bool init();           // detect hardware + open performance counters
    void prime();          // take a baseline (needed before rate counters are valid)
    Snapshot sample();     // one telemetry reading

    const HardwareInfo& hardware() const { return hw_; }
    const std::vector<ProcMem>& topMemory() const { return topMem_; }
    uint64_t gpuVramTotal() const { return vramTotal_; }  // primary adapter
    std::wstring providerSummary() const;

private:
    void detectHardware();
    void bindGpuProviders();
    void sampleGpus(Snapshot& s, bool collected);
    void refreshTopMemory();

    HardwareInfo hw_;
    std::vector<ProcMem> topMem_;
    uint64_t vramTotal_ = 0;
    unsigned tick_ = 0;
    int primaryGpu_ = -1;

#if defined(_WIN32)
    HANDLE query_ = nullptr;
    HANDLE cCpu_ = nullptr, cDiskTime_ = nullptr, cDiskRead_ = nullptr, cDiskWrite_ = nullptr, cDiskLat_ = nullptr;
    HANDLE cGpuShared_ = nullptr, cPagefile_ = nullptr, cPagesIn_ = nullptr, cGpuEng_ = nullptr, cGpuMem_ = nullptr, cTemp_ = nullptr;
    ULONGLONG prevIdle_ = 0, prevKernel_ = 0, prevUser_ = 0;
    struct GpuBind { IGpuProvider* prov = nullptr; size_t dev = 0; };
    std::vector<std::unique_ptr<IGpuProvider>> gpuProvs_;
    std::vector<GpuBind> gpuBind_;          // one per HardwareInfo::gpus entry
    std::unique_ptr<LhmWmiProvider> lhm_;
    bool lhmLogged_ = false;
#else
    // Linux sampling state
    uint64_t linuxPrevCpu_ = 0, linuxPrevCpuIdle_ = 0;
    std::vector<uint64_t> linuxPrevPerCore_, linuxPrevPerCoreIdle_;
    uint64_t linuxPrevDiskReadSectors_ = 0, linuxPrevDiskWriteSectors_ = 0, linuxPrevDiskIoMs_ = 0;
    uint64_t linuxPrevSampleMs_ = 0;
    bool linuxPrimed_ = false;
    std::string linuxGpuUtilPath_;
    std::string linuxGpuTempPath_;
#endif
};

} // namespace quadrest
