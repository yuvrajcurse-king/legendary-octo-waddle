// Explainable health checks: every finding states the measured value and the rule. No hardware-fault guesses.
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace quadrest::diag {
struct Finding { std::string severity, title, evidence, action; };
inline std::vector<Finding> check(uint64_t diskFree, uint64_t diskTotal, uint64_t ramAvail, uint64_t ramTotal) {
    std::vector<Finding> v;
    auto pct = [](uint64_t a, uint64_t b) { return b ? 100.0 * a / b : 0.0; };
    char e[96];
    if (diskTotal && pct(diskFree, diskTotal) <= 10) {
        std::snprintf(e, sizeof e, "%.1f%% of / is free (rule: 10%% or less)", pct(diskFree, diskTotal));
        v.push_back({"Warning", "Low disk space", e, "Remove files you no longer need."});
    }
    if (ramTotal && pct(ramAvail, ramTotal) <= 10) {
        std::snprintf(e, sizeof e, "%.1f%% of RAM is available (rule: 10%% or less)", pct(ramAvail, ramTotal));
        v.push_back({"Warning", "High memory pressure", e, "Close applications you are not using."});
    }
    return v;
}
}  // namespace quadrest::diag
