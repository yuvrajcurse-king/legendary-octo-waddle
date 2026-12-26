#pragma once
// QUADREST Phase 5 - learns WHEN you usually do which kind of work and suggests the matching mode ("it is Tuesday 10:00 and you
// usually code now"). Local only, never uploaded, fed only while Task Detection is ON, stores minutes per (weekday, hour, mode) -
// no program names. It only SUGGESTS; switching mode stays your decision.
#include "intelligence/modes.h"
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>

namespace quadrest::predict {

struct ModeSuggestion {
    bool has = false;
    intel::TaskMode mode = intel::TaskMode::Balanced;
    double share = 0, minutesObserved = 0;
    std::string reason;
};

class UsageProfile {
public:
    // dow 0..6 (0 = Sunday), hour 0..23
    void add(int dow, int hour, intel::TaskMode m, double seconds) {
        if (dow < 0 || dow > 6 || hour < 0 || hour > 23 || seconds <= 0 || seconds > 600) return;
        min_[dow][hour][(int)m] += seconds / 60.0;
        dirty_ = true;
    }
    double totalMinutes() const { double s = 0; for (auto& d : min_) for (auto& h : d) for (double v : h) s += v; return s; }
    bool dirty() const { return dirty_; }

    // Needs at least 45 observed minutes in the slot (about 3 different days at 15 min) and a clear majority (>= 60 %) for one non-Balanced mode.
    ModeSuggestion suggest(int dow, int hour) const {
        ModeSuggestion s;
        if (dow < 0 || dow > 6 || hour < 0 || hour > 23) return s;
        const auto& m = min_[dow][hour];
        double tot = 0; for (double v : m) tot += v;
        s.minutesObserved = tot;
        if (tot < 45.0) { s.reason = "Still learning this time slot."; return s; }
        int best = 0; for (int i = 1; i < intel::kModeCount; ++i) if (m[i] > m[best]) best = i;
        s.share = m[best] / tot;
        if (best == 0 || s.share < 0.6) { s.reason = best == 0 ? "You usually have no special workload in this slot." : "No consistent pattern in this slot."; return s; }
        s.has = true; s.mode = (intel::TaskMode)best;
        char b[200];
        snprintf(b, sizeof b, "In this weekday/hour slot you were doing %s work %.0f %% of the %.0f minutes observed.", intel::modeName(s.mode), s.share * 100.0, tot);
        s.reason = b;
        return s;
    }

    std::string serialize() const {
        std::string out = "QUADREST-USAGE 1\n";
        char b[200];
        for (int d = 0; d < 7; ++d) for (int h = 0; h < 24; ++h) {
            double t = 0; for (double v : min_[d][h]) t += v;
            if (t <= 0) continue;
            snprintf(b, sizeof b, "%d %d %.2f %.2f %.2f %.2f %.2f\n", d, h, min_[d][h][0], min_[d][h][1], min_[d][h][2], min_[d][h][3], min_[d][h][4]);
            out += b;
        }
        return out;
    }
    bool parse(const std::string& text) {
        std::istringstream in(text);
        std::string line;
        if (!std::getline(in, line) || line.rfind("QUADREST-USAGE 1", 0) != 0) return false;
        *this = UsageProfile();
        while (std::getline(in, line)) {
            int d, h; double v[5];
            if (std::sscanf(line.c_str(), "%d %d %lf %lf %lf %lf %lf", &d, &h, &v[0], &v[1], &v[2], &v[3], &v[4]) != 7) continue;
            if (d < 0 || d > 6 || h < 0 || h > 23) continue;
            for (int i = 0; i < 5; ++i) min_[d][h][i] = v[i] >= 0 && v[i] < 1e6 ? v[i] : 0;
        }
        dirty_ = false;
        return true;
    }
    void markSaved() { dirty_ = false; }
    void clear() { *this = UsageProfile(); }

private:
    double min_[7][24][intel::kModeCount] = {};
    bool dirty_ = false;
};

} // namespace quadrest::predict
