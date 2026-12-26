#pragma once
// QUADREST Phase 4 - OS-neutral description of THIS computer. Everything the adaptive layer decides is derived from this
// struct, so every decision can be unit-tested with a fake PC (a 4 GB / 2-core netbook, a 24-core workstation, a hybrid
// laptop...) on any platform. The Windows-only code that fills it lives in adaptive/hardware_detect.cpp.
#include "intelligence/types.h"
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace quadrest::adapt {

enum class CpuVendor { Unknown, Intel, Amd, Arm, Other };
enum class GpuVendor { Unknown, Nvidia, Amd, Intel, Other };
enum class StorageKind { Unknown, Hdd, SataSsd, Nvme };
enum class FormFactor { Unknown, Desktop, Laptop, Tablet, Server };

inline const char* cpuVendorName(CpuVendor v) { switch (v) { case CpuVendor::Intel: return "Intel"; case CpuVendor::Amd: return "AMD"; case CpuVendor::Arm: return "Arm"; case CpuVendor::Other: return "Other"; default: return "Unknown"; } }
inline const char* gpuVendorName(GpuVendor v) { switch (v) { case GpuVendor::Nvidia: return "NVIDIA"; case GpuVendor::Amd: return "AMD"; case GpuVendor::Intel: return "Intel"; case GpuVendor::Other: return "Other"; default: return "Unknown"; } }
inline const char* storageKindName(StorageKind k) { switch (k) { case StorageKind::Hdd: return "HDD"; case StorageKind::SataSsd: return "SATA SSD"; case StorageKind::Nvme: return "NVMe SSD"; default: return "Unknown"; } }
inline const char* formFactorName(FormFactor f) { switch (f) { case FormFactor::Desktop: return "Desktop"; case FormFactor::Laptop: return "Laptop"; case FormFactor::Tablet: return "Tablet / handheld"; case FormFactor::Server: return "Server"; default: return "Unknown"; } }

inline GpuVendor gpuVendorFromPci(uint32_t id) {
    switch (id) { case 0x10DE: return GpuVendor::Nvidia; case 0x1002: case 0x1022: return GpuVendor::Amd; case 0x8086: return GpuVendor::Intel; case 0: return GpuVendor::Unknown; default: return GpuVendor::Other; }
}

struct GpuProfile {
    GpuVendor vendor = GpuVendor::Unknown;
    std::string name;
    bool integrated = false;
    uint64_t vramBytes = 0;
    bool tempTelemetry = false;      // a temperature source is actually delivering data for this adapter
};

// Which telemetry this PC really delivers right now. Filled from live samples, never assumed from the hardware name.
struct TelemetryCaps {
    bool cpuLoad = true, cpuTemp = false, cpuClock = false;
    bool gpuUtil = false, gpuTemp = false;
    bool diskLatency = false, pagesInput = false, perProcessGpu = false;
    bool operator==(const TelemetryCaps& o) const {
        return cpuLoad == o.cpuLoad && cpuTemp == o.cpuTemp && cpuClock == o.cpuClock && gpuUtil == o.gpuUtil && gpuTemp == o.gpuTemp &&
               diskLatency == o.diskLatency && pagesInput == o.pagesInput && perProcessGpu == o.perProcessGpu;
    }
};

struct HardwareProfile {
    // ---- CPU ----
    CpuVendor cpuVendor = CpuVendor::Unknown;
    std::string cpuName;
    unsigned physicalCores = 0, logicalCores = 0;
    unsigned performanceLogical = 0, efficiencyLogical = 0;   // hybrid CPUs: logical processors per efficiency class (0/0 = not hybrid or unknown)
    unsigned l3Domains = 1;                                   // >1: several cache domains (AMD multi-CCD, big server dies)
    unsigned processorGroups = 1;                             // >1: more than 64 logical processors (Windows splits them in groups)
    bool topologyKnown = false;
    bool arm64 = false;
    // ---- memory / storage ----
    uint64_t ramBytes = 0;
    StorageKind systemStorage = StorageKind::Unknown;         // the drive Windows lives on
    bool anyHdd = false, anyNvme = false;
    // ---- graphics ----
    std::vector<GpuProfile> gpus;
    // ---- platform ----
    FormFactor form = FormFactor::Unknown;
    bool batteryPresent = false;
    uint32_t windowsBuild = 0;                                // 19041 = Win10 2004, 22000 = Win11 21H2
    bool virtualMachine = false;
    bool elevated = false;                                    // QUADREST itself runs as administrator
    TelemetryCaps tel;

    bool smt() const { return physicalCores > 0 && logicalCores > physicalCores; }
    bool hybrid() const { return efficiencyLogical > 0 && performanceLogical > 0; }
    double ramGb() const { return (double)ramBytes / 1073741824.0; }
    bool isWindows11() const { return windowsBuild >= 22000; }
    bool supportsEcoQos() const { return windowsBuild >= 16299; }          // process power throttling, Windows 10 1709+
    unsigned dedicatedGpuCount() const { unsigned n = 0; for (auto& g : gpus) if (!g.integrated) ++n; return n; }
    unsigned integratedGpuCount() const { unsigned n = 0; for (auto& g : gpus) if (g.integrated) ++n; return n; }
    bool hybridGraphics() const { return dedicatedGpuCount() > 0 && integratedGpuCount() > 0; }
    bool hasDedicatedGpu() const { return dedicatedGpuCount() > 0; }
};

struct PowerContext {
    bool onBattery = false;
    int batteryPct = -1;          // -1 = unknown
    bool batterySaver = false;
};

// Fills the CPU fields from a detected topology (pure function; used by the Windows detector and by the tests).
inline void applyTopology(HardwareProfile& hp, const intel::CpuTopology& t) {
    hp.topologyKnown = t.detected;
    if (!t.detected) return;
    hp.physicalCores = t.physicalCores();
    hp.logicalCores = (unsigned)t.logical.size();
    hp.l3Domains = std::max(1u, t.l3Domains());
    hp.processorGroups = std::max(1u, t.processorGroups());
    unsigned maxClass = 0;
    for (auto& l : t.logical) maxClass = std::max(maxClass, l.efficiencyClass);
    hp.performanceLogical = hp.efficiencyLogical = 0;
    if (t.hybrid())
        for (auto& l : t.logical) (l.efficiencyClass == maxClass ? hp.performanceLogical : hp.efficiencyLogical)++;
}

// Coarse, non-identifying hardware class for anonymous fleet analytics (opt-in): buckets, never model names or serials.
inline std::string cohortKey(const HardwareProfile& h) {
    auto bucketCores = [](unsigned n) { return n <= 4 ? "le4" : n <= 8 ? "5-8" : n <= 16 ? "9-16" : "gt16"; };
    auto bucketRam = [](double g) { return g < 6 ? "lt6" : g < 12 ? "6-11" : g < 24 ? "12-23" : g < 48 ? "24-47" : "ge48"; };
    GpuVendor gv = GpuVendor::Unknown;
    for (auto& g : h.gpus) if (!g.integrated) { gv = g.vendor; break; }
    if (gv == GpuVendor::Unknown && !h.gpus.empty()) gv = h.gpus.front().vendor;
    std::string k = std::string(cpuVendorName(h.cpuVendor)) + "|" + bucketCores(h.logicalCores) + "|" + bucketRam(h.ramGb()) + "|" +
                    gpuVendorName(gv) + (h.hasDedicatedGpu() ? "-dgpu" : "-igpu") + "|" + storageKindName(h.systemStorage) + "|" +
                    formFactorName(h.form) + (h.hybrid() ? "|hybrid" : "") + (h.virtualMachine ? "|vm" : "");
    return k;
}

} // namespace quadrest::adapt
