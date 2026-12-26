#pragma once
// QUADREST Phase 3 - task mode definitions. A mode never changes the system in Phase 3: it decides which findings matter
// and which categories of apps may be mentioned as "optional background activity".
#include "intelligence/types.h"
#include <cstdint>

namespace quadrest::intel {

struct ModePolicy {
    const char* name;
    const char* summary;
    uint32_t backgroundMask;      // bit per AppCategory that may be named as optional background activity
    double bgCpuFlagPct;          // a background app above this share of total CPU is worth mentioning
    double bgGpuFlagPct;          // same for GPU
    double diskLatencyWarnMs;     // sustained average latency above this is worth mentioning
    bool watchGpuHeat;            // GPU thermals are part of this task's findings
    bool watchCpuHeat;
};

constexpr uint32_t catBit(AppCategory c) { return 1u << (unsigned)c; }

inline const ModePolicy& policyFor(TaskMode m) {
    constexpr uint32_t optionalAll = (1u << (unsigned)AppCategory::Browser) | (1u << (unsigned)AppCategory::Communication) |
                                     (1u << (unsigned)AppCategory::Media) | (1u << (unsigned)AppCategory::Office) |
                                     (1u << (unsigned)AppCategory::Utility);
    constexpr uint32_t launcher = 1u << (unsigned)AppCategory::Launcher;
    static const ModePolicy p[kModeCount] = {
        {"Balanced", "Normal Windows behaviour with monitoring and recommendations.", 0, 25.0, 25.0, 30.0, true, true},
        {"Gaming", "Responsiveness while gaming: GPU/CPU headroom and background activity. No FPS promises.", optionalAll, 5.0, 8.0, 25.0, true, true},
        {"Coding", "Builds and IDEs: memory pressure, CPU saturation during compiles, background load.", optionalAll | launcher, 8.0, 15.0, 30.0, false, true},
        {"Video Editing", "Premiere / Resolve / Blender: CPU, GPU, RAM and disk together.", optionalAll | launcher, 8.0, 10.0, 20.0, true, true},
        {"Heavy Task", "Rendering, compiling, data processing: sustained CPU load, thermals, memory.", optionalAll | launcher, 8.0, 10.0, 30.0, true, true},
    };
    return p[(int)m];
}
inline const char* modeName(TaskMode m) { return policyFor(m).name; }
inline bool isBackgroundCandidate(TaskMode m, AppCategory c) { return (policyFor(m).backgroundMask & catBit(c)) != 0; }

} // namespace quadrest::intel
