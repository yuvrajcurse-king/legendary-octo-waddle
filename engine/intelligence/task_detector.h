#pragma once
// QUADREST Phase 3 - task detection (opt-in). Scores each task mode from evidence about running programs and explains
// every point it awards, so the UI can answer "why was this profile suggested?". It only ever SUGGESTS; the user decides.
#include "intelligence/modes.h"
#include "intelligence/process_catalog.h"
#include "intelligence/types.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <string>
#include <vector>

namespace quadrest::intel {

struct Reason { std::string code, text; int mode = 0; };   // mode = TaskMode this reason is evidence for   // `code` is safe to export (no program names); `text` is local-only

struct DetectionResult {
    bool performed = false;
    TaskMode suggested = TaskMode::Balanced;
    double confidence = 0;                    // 0..1
    std::array<double, kModeCount> scores{};
    std::vector<Reason> reasons;
};

// sysCpuAvg: recent average total CPU load (0..100).
inline DetectionResult detectTask(const std::vector<AppGroup>& groups, double sysCpuAvg) {
    DetectionResult r;
    r.performed = true;
    auto reason = [&](int mode, const char* code, std::string text) { r.reasons.push_back({code, std::move(text), mode}); };
    char b[200];
    const AppGroup* topCpu = nullptr;
    for (const auto& g : groups) {
        if (g.info.isProtected || g.info.excluded) continue;
        if (!topCpu || g.cpuPct > topCpu->cpuPct) topCpu = &g;
        const int m = (int)g.info.modeHint;
        if (m == 0) continue;
        const double w = g.info.weak ? 0.5 : 1.0;
        const char* what = g.info.userDefined ? "an app you assigned to this mode" : categoryName(g.info.category);
        if (g.foreground) {
            r.scores[m] += 50 * w;
            snprintf(b, sizeof b, "The foreground app '%s' is %s %s.", g.name.c_str(), g.info.userDefined ? "" : "a", what);
            reason(m, "foreground_app", b);
        } else if (g.cpuPct >= 5.0 || (g.gpuOk && g.gpuPct >= 10.0)) {
            r.scores[m] += 15 * w;
            snprintf(b, sizeof b, "'%s' (%s) is running and active in the background (CPU %.0f%%).", g.name.c_str(), what, g.cpuPct);
            reason(m, "background_active", b);
        } else {
            r.scores[m] += 5 * w;
        }
        switch (g.info.modeHint) {
            case TaskMode::Gaming:
                if (g.gpuOk && g.gpuPct >= 30.0) { r.scores[m] += 20; snprintf(b, sizeof b, "'%s' is using %.0f%% of the GPU.", g.name.c_str(), g.gpuPct); reason(m, "gpu_heavy_game", b); }
                break;
            case TaskMode::Coding:
                if (g.info.category == AppCategory::BuildTool && g.cpuPct >= 10.0) { r.scores[m] += 25; snprintf(b, sizeof b, "Build tool '%s' is using %.0f%% of the CPU.", g.name.c_str(), g.cpuPct); reason(m, "build_active", b); }
                break;
            case TaskMode::VideoEditing:
                if ((g.gpuOk && g.gpuPct >= 20.0) || g.cpuPct >= 20.0) { r.scores[m] += 15; snprintf(b, sizeof b, "'%s' is doing heavy work (CPU %.0f%%).", g.name.c_str(), g.cpuPct); reason(m, "editor_heavy", b); }
                break;
            case TaskMode::HeavyTask:
                if (g.cpuPct >= 30.0) { r.scores[m] += 25; snprintf(b, sizeof b, "'%s' is using %.0f%% of the CPU.", g.name.c_str(), g.cpuPct); reason(m, "compute_active", b); }
                break;
            default: break;
        }
    }
    if (sysCpuAvg >= 85.0 && topCpu && topCpu->cpuPct >= 40.0 && (topCpu->info.modeHint == TaskMode::Balanced || topCpu->info.modeHint == TaskMode::HeavyTask)) {
        r.scores[(int)TaskMode::HeavyTask] += 30;
        snprintf(b, sizeof b, "The CPU has been above 85%% and '%s' accounts for %.0f%% of it.", topCpu->name.c_str(), topCpu->cpuPct);
        reason((int)TaskMode::HeavyTask, "sustained_cpu", b);
    }
    int best = 0;
    double bestScore = 0, second = 0;
    for (int m = 1; m < kModeCount; ++m) {
        if (r.scores[m] > bestScore) { second = bestScore; bestScore = r.scores[m]; best = m; }
        else if (r.scores[m] > second) second = r.scores[m];
    }
    if (bestScore >= 40.0 && bestScore - second >= 10.0) {
        r.suggested = (TaskMode)best;
        r.confidence = std::min(1.0, bestScore / 100.0) * (bestScore - second >= 25.0 ? 1.0 : 0.8);
        std::vector<Reason> keep;
        for (auto& x : r.reasons) if (x.mode == best) keep.push_back(x);
        r.reasons = std::move(keep);
    } else {
        r.suggested = TaskMode::Balanced;
        r.confidence = 0;
        r.reasons.clear();
        reason(0, "no_clear_task", "No specific task detected - Balanced is the right default.");
    }
    return r;
}

} // namespace quadrest::intel
