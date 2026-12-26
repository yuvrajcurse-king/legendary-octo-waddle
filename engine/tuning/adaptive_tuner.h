#pragma once
// QUADREST Phase 5 - adaptive policy tuning from REAL outcomes on this PC.
// After every finished session the measured outcome (better / worse / no measurable change) is recorded together with
// whether core restriction was part of it. From the last sessions the tuner may only make QUADREST MORE conservative:
//   * core restriction produced regressions more often than improvements  -> core restriction is switched off for this PC
//   * many sessions without any measurable benefit                        -> background apps must use more CPU before they are proposed
//   * repeated regressions overall                                        -> "monitoring only" is SUGGESTED (never forced)
// It can never switch anything on, raise a limit, or override the Safety Manager, a fleet policy or the user.
#include "adaptive/policy.h"
#include "adaptive/session_report.h"
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

namespace quadrest::tuning {

enum class Outcome { Better = 1, Neutral = 0, Worse = -1 };

struct SessionOutcome { bool usedAffinity = false; Outcome outcome = Outcome::Neutral; };

inline Outcome classify(const adapt::SessionSummary& s, int benchVerdict /* -1 = none */) {
    int better = 0, worse = 0;
    for (auto& m : s.metrics) {
        if (!m.available || (m.id != "ram_available" && m.id != "mem_pressure" && m.id != "disk_latency")) continue;
        if (m.verdict == adapt::Verdict::Better) ++better; else if (m.verdict == adapt::Verdict::Worse) ++worse;
    }
    if (benchVerdict == (int)adapt::Verdict::Better) ++better; else if (benchVerdict == (int)adapt::Verdict::Worse) ++worse;
    if (worse > 0 && better == 0) return Outcome::Worse;
    if (better > 0 && worse == 0) return Outcome::Better;
    return Outcome::Neutral;
}

struct TuningDecision {
    bool disableAffinity = false;
    double bgCpuScaleMul = 1.0;
    bool suggestMonitorOnly = false;
    std::vector<std::string> reasons;
    bool any() const { return disableAffinity || bgCpuScaleMul > 1.0 || suggestMonitorOnly; }
};

class AdaptiveTuner {
public:
    void record(const SessionOutcome& o) { v_.push_back(o); if (v_.size() > 30) v_.erase(v_.begin()); }
    size_t size() const { return v_.size(); }
    void clear() { v_.clear(); }

    TuningDecision decide() const {
        TuningDecision d;
        unsigned affN = 0, affBetter = 0, affWorse = 0;
        for (auto& o : v_) if (o.usedAffinity) { ++affN; if (o.outcome == Outcome::Better) ++affBetter; else if (o.outcome == Outcome::Worse) ++affWorse; }
        if (affN >= 4 && affWorse >= 2 && affWorse > affBetter) {
            d.disableAffinity = true;
            char b[160]; snprintf(b, sizeof b, "Core restriction was part of %u sessions: %u got measurably worse, %u better. It is switched off on this PC.", affN, affWorse, affBetter);
            d.reasons.push_back(b);
        }
        const size_t k = std::min<size_t>(v_.size(), 8);
        unsigned recentBetter = 0, recentWorse = 0;
        for (size_t i = v_.size() - k; i < v_.size(); ++i) { if (v_[i].outcome == Outcome::Better) ++recentBetter; if (v_[i].outcome == Outcome::Worse) ++recentWorse; }
        if (k >= 6 && recentBetter == 0) {
            d.bgCpuScaleMul = 1.5;
            d.reasons.push_back("The last sessions showed no measurable benefit: only heavier background apps will be proposed from now on.");
        }
        if (k >= 6 && recentWorse >= 3 && recentWorse > recentBetter) {
            d.suggestMonitorOnly = true;
            d.reasons.push_back("Several recent sessions got measurably worse. Consider using QUADREST in monitoring-only mode on this PC.");
        }
        return d;
    }

    std::string serialize() const { std::string s = "QUADREST-TUNER 1\n"; for (auto& o : v_) s += std::string(o.usedAffinity ? "1" : "0") + " " + std::to_string((int)o.outcome) + "\n"; return s; }
    bool parse(const std::string& t) {
        std::istringstream in(t); std::string line;
        if (!std::getline(in, line) || line.rfind("QUADREST-TUNER 1", 0) != 0) return false;
        v_.clear();
        while (std::getline(in, line)) { int a, o; if (std::sscanf(line.c_str(), "%d %d", &a, &o) == 2 && (a == 0 || a == 1) && o >= -1 && o <= 1) v_.push_back({a == 1, (Outcome)o}); }
        return true;
    }
private:
    std::vector<SessionOutcome> v_;
};

// Monotone: can only restrict.
inline void applyTuning(adapt::AdaptivePolicy& p, const TuningDecision& d) {
    if (d.disableAffinity && p.allowAffinity) { p.allowAffinity = false; p.backgroundLogicalBudget = 0; p.rationale.push_back("Tuned from your own results: core restriction is off on this PC."); }
    if (d.bgCpuScaleMul > 1.0) { p.bgCpuScale *= d.bgCpuScaleMul; p.rationale.push_back("Tuned from your own results: only heavier background apps are proposed."); }
}

} // namespace quadrest::tuning
