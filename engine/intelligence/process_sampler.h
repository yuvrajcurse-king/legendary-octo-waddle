#pragma once
// QUADREST Phase 3 - read-only process sampler (CPU %, working set, I/O rate, GPU %, foreground app).
// It OPENS PROCESSES WITH QUERY-ONLY RIGHTS and never writes to, suspends, terminates or changes any process.
// It only runs while the user has switched Task Detection on. It reads the foreground process id only - never window
// titles, command lines, file names or window contents.
#include "intelligence/types.h"
#include <windows.h>
#include <unordered_map>
#include <vector>

namespace quadrest {

class ProcessSampler {
public:
    explicit ProcessSampler(unsigned logicalCores) : cores_(logicalCores ? logicalCores : 1) {}
    ~ProcessSampler();
    ProcessSampler(const ProcessSampler&) = delete;
    ProcessSampler& operator=(const ProcessSampler&) = delete;

    bool init();                                    // opens the optional per-process GPU counter; false only if nothing could be opened
    void reset();                                   // forget baselines (call when detection is switched on again)
    // Returns the latest list. `fresh` is true only if a new reading was taken (calls closer than minIntervalMs reuse the last one).
    const std::vector<intel::ProcessInfo>& sample(bool& fresh, unsigned minIntervalMs = 1900);

private:
    struct Prev { ULONGLONG cpu100ns = 0, io = 0, created = 0; };
    unsigned cores_;
    HANDLE query_ = nullptr, gpuCounter_ = nullptr;
    std::unordered_map<DWORD, Prev> prev_;
    std::vector<intel::ProcessInfo> last_;
    ULONGLONG lastTickMs_ = 0, lastTakenMs_ = 0;
    bool primed_ = false;
};

} // namespace quadrest
