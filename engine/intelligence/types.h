#pragma once
// QUADREST Phase 3 - plain data types shared by the intelligence layer.
// This layer is deliberately OS-independent (no <windows.h>, UTF-8 std::string only) so that it can be unit-tested on any
// platform and so that its output can be reused unchanged by a future service / cloud (SaaS) component.
#include <cstdint>
#include <string>
#include <vector>

namespace quadrest::intel {

struct GpuPoint {
    std::string name;
    bool integratedLikely = false;
    bool utilOk = false;   double utilPct = 0;
    bool tempOk = false;   double tempC = 0;
    bool vramOk = false;   uint64_t vramUsed = 0, vramTotal = 0;
    bool sharedOk = false; uint64_t sharedUsed = 0;
};

// One telemetry reading in OS-neutral form. `t` is a monotonic clock in seconds (NOT wall-clock time).
struct TelemetryPoint {
    double t = 0;
    double cpuTotal = 0;
    std::vector<double> perCore;                 // logical processors, Windows order (group, index)
    bool cpuTempOk = false;  double cpuTempC = 0;
    bool cpuClockOk = false; double cpuMhz = 0;
    uint64_t ramTotal = 0, ramAvail = 0, commitUsed = 0, commitLimit = 0;
    double ramLoadPct = 0;
    bool pagefileOk = false;   double pagefilePct = 0;
    bool pagesInputOk = false; double pagesInputPerSec = 0;   // pages read from disk to resolve hard faults
    bool diskOk = false;       double diskActivePct = 0, diskReadBps = 0, diskWriteBps = 0, diskLatencyMs = 0;
    bool driveOk = false;      double minFreePct = 100; uint64_t minFreeBytes = 0; // fullest fixed drive
    std::vector<GpuPoint> gpus;
};

// One OS process, as read (read-only) by the process sampler.
struct ProcessInfo {
    uint32_t pid = 0;
    std::string name;            // lower-case executable name, e.g. "chrome.exe"
    double cpuPct = 0;           // share of TOTAL CPU capacity (all logical processors = 100)
    uint64_t workingSet = 0;
    bool gpuOk = false; double gpuPct = 0;
    double ioBps = 0;            // read+write bytes/s (all I/O, not only disk)
    bool foreground = false;
    uint64_t created = 0;        // process creation time (FILETIME ticks). pid + created identify ONE process instance (pids get reused)
};

enum class TaskMode { Balanced = 0, Gaming, Coding, VideoEditing, HeavyTask };
constexpr int kModeCount = 5;

enum class AppCategory {
    Unknown, System, Security, AntiCheat, Browser, Communication, Game, Launcher, Ide, BuildTool, DevRuntime,
    Emulator, VideoEditor, Encoder, Compute, Office, Media, Utility
};

struct AppInfo {
    AppCategory category = AppCategory::Unknown;
    TaskMode modeHint = TaskMode::Balanced;   // which task mode this app is evidence for (Balanced = none)
    bool weak = false;                        // ambiguous runtime (java, node...) counts half
    bool isProtected = false;                 // never suggested for closing / throttling, ever
    bool mayHaveUnsavedWork = false;
    bool userDefined = false;                 // came from the user's own lists
    bool excluded = false;                    // user excluded it from analysis completely
};

// All processes with the same executable name, summed (browsers have dozens).
struct AppGroup {
    std::string name;
    unsigned count = 0;
    double cpuPct = 0;
    uint64_t workingSet = 0;
    bool gpuOk = false; double gpuPct = 0;
    double ioBps = 0;
    bool foreground = false;
    AppInfo info;
};

// Logical processor -> physical core / efficiency class (from the OS topology API).
struct CpuTopology {
    struct Logical { unsigned physical = 0; unsigned efficiencyClass = 0; unsigned group = 0; unsigned l3 = 0; };  // l3 = index of the L3 cache domain (CCX/CCD/ring)
    std::vector<Logical> logical;
    bool detected = false;
    unsigned processorGroups() const { unsigned m = 0; for (auto& l : logical) m = l.group > m ? l.group : m; return logical.empty() ? 0 : m + 1; }
    unsigned l3Domains() const { unsigned m = 0; for (auto& l : logical) m = l.l3 > m ? l.l3 : m; return logical.empty() ? 0 : m + 1; }
    unsigned physicalCores() const { unsigned m = 0; for (auto& l : logical) m = l.physical > m ? l.physical : m; return logical.empty() ? 0 : m + 1; }
    bool hybrid() const {
        for (auto& l : logical) if (l.efficiencyClass != logical.front().efficiencyClass) return true;
        return false;
    }
};

} // namespace quadrest::intel
