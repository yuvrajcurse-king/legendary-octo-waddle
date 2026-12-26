#pragma once
// QUADREST Phase 3 - CPU load distribution + core-state analysis (advisory only).
// The core states below are LABELS derived from measured load. QUADREST does not park, sleep or pin anything in Phase 3;
// "Reserve" only marks a logical processor that has been idle while other cores are saturated (a candidate for the
// Phase 4 affinity policy). Windows keeps scheduling everything exactly as before.
#include "intelligence/types.h"
#include <algorithm>
#include <cmath>
#include <deque>
#include <map>
#include <string>
#include <vector>

namespace quadrest::intel {

enum class LoadPattern { Unknown, Idle, Light, Balanced, SingleThreadBound, FewThreadsBound, Uneven, Saturated };
enum class CoreState { Monitoring, Idle, Active, HighLoad, ThermalPressure, Reserve };

inline const char* loadPatternName(LoadPattern p) {
    switch (p) {
        case LoadPattern::Idle: return "Idle";
        case LoadPattern::Light: return "Light load";
        case LoadPattern::Balanced: return "Balanced";
        case LoadPattern::SingleThreadBound: return "Single-thread bound";
        case LoadPattern::FewThreadsBound: return "Few threads bound";
        case LoadPattern::Uneven: return "Uneven";
        case LoadPattern::Saturated: return "All cores saturated";
        default: return "Collecting data";
    }
}
inline const char* coreStateName(CoreState s) {
    switch (s) {
        case CoreState::Idle: return "IDLE";
        case CoreState::Active: return "ACTIVE";
        case CoreState::HighLoad: return "HIGH_LOAD";
        case CoreState::ThermalPressure: return "THERMAL_PRESSURE";
        case CoreState::Reserve: return "RESERVE";
        default: return "MONITORING";
    }
}

struct CoreInfo {
    unsigned index = 0;
    double nowPct = 0, avgPct = 0;
    unsigned physical = 0, efficiencyClass = 0;
    CoreState state = CoreState::Monitoring;
};

struct LoadAssessment {
    bool valid = false;
    LoadPattern pattern = LoadPattern::Unknown;
    double meanPct = 0, stddevPct = 0, maxAvgPct = 0;
    double imbalance = 0;                 // 0 = perfectly even, 1 = all load on one core
    unsigned logical = 0, busy = 0, idle = 0, reserve = 0, highLoad = 0, thermal = 0;
    unsigned physicalCores = 0, idlePhysical = 0;
    double smtContention = 0;             // share of SMT cores whose threads are all busy (0 if no SMT / topology unknown)
    bool topologyKnown = false, hybrid = false;
    std::string summary;
    std::vector<CoreInfo> cores;
};

class LoadDistributionAnalyzer {
public:
    explicit LoadDistributionAnalyzer(size_t avgSamples = 10) : win_(std::max<size_t>(3, avgSamples)) {}
    void setTopology(const CpuTopology& t) { topo_ = t; }
    void reset() { hist_.clear(); }

    // thermalPressure: 0..100 from the CPU thermal estimator (0 when no temperature is available).
    LoadAssessment update(const std::vector<double>& perCore, double thermalPressure) {
        LoadAssessment a;
        const size_t n = perCore.size();
        if (n == 0) { hist_.clear(); return a; }
        if (hist_.size() != n) hist_.assign(n, {});
        for (size_t i = 0; i < n; ++i) {
            hist_[i].push_back(std::clamp(perCore[i], 0.0, 100.0));
            while (hist_[i].size() > win_) hist_[i].pop_front();
        }
        a.valid = true;
        a.logical = (unsigned)n;
        const bool topoOk = topo_.detected && topo_.logical.size() == n;
        a.topologyKnown = topoOk;
        a.hybrid = topoOk && topo_.hybrid();
        const size_t have = hist_[0].size();
        const bool settled = have >= 5;

        std::vector<double> avg(n);
        double sum = 0, mx = 0;
        for (size_t i = 0; i < n; ++i) {
            double s = 0;
            for (double v : hist_[i]) s += v;
            avg[i] = s / (double)hist_[i].size();
            sum += avg[i];
            mx = std::max(mx, avg[i]);
        }
        a.meanPct = sum / (double)n;
        a.maxAvgPct = mx;
        double var = 0;
        for (double v : avg) var += (v - a.meanPct) * (v - a.meanPct);
        a.stddevPct = std::sqrt(var / (double)n);
        // imbalance: how much of the total busy time sits on the single busiest core, normalised so 1/n -> 0 and 1 -> 1
        if (sum > 1.0 && n > 1) a.imbalance = std::clamp((mx / sum - 1.0 / (double)n) / (1.0 - 1.0 / (double)n), 0.0, 1.0);

        for (double v : avg) { if (v >= 60) ++a.busy; if (v < 10) ++a.idle; }

        // ---- pattern ----
        if (!settled) { a.pattern = LoadPattern::Unknown; }
        else if (a.meanPct < 5 && mx < 20) a.pattern = LoadPattern::Idle;
        else if (a.meanPct < 25 && mx < 60) a.pattern = LoadPattern::Light;
        else if (a.meanPct >= 85) a.pattern = LoadPattern::Saturated;
        else {
            unsigned hot = 0;
            double restSum = 0;
            size_t hotIdx = 0;
            for (size_t i = 0; i < n; ++i) if (avg[i] >= 70) { ++hot; hotIdx = i; }
            for (size_t i = 0; i < n; ++i) if (!(avg[i] >= 70)) restSum += avg[i];
            double restMean = n > hot ? restSum / (double)(n - hot) : 0;
            (void)hotIdx;
            if (n > 2 && hot == 1 && restMean < 35) a.pattern = LoadPattern::SingleThreadBound;
            else if (n >= 6 && hot >= 2 && hot <= std::max<size_t>(2, n / 4) && a.meanPct < 50) a.pattern = LoadPattern::FewThreadsBound;
            else if (a.stddevPct >= 25) a.pattern = LoadPattern::Uneven;
            else a.pattern = LoadPattern::Balanced;
        }

        // ---- per-core labels ----
        a.cores.resize(n);
        bool anyHigh = false;
        for (size_t i = 0; i < n; ++i) {
            CoreInfo& c = a.cores[i];
            c.index = (unsigned)i;
            c.nowPct = hist_[i].back();
            c.avgPct = avg[i];
            c.physical = topoOk ? topo_.logical[i].physical : (unsigned)i;
            c.efficiencyClass = topoOk ? topo_.logical[i].efficiencyClass : 0;
            if (!settled) c.state = CoreState::Monitoring;
            else if (avg[i] >= 85) { c.state = CoreState::HighLoad; anyHigh = true; }
            else if (avg[i] >= 10) c.state = CoreState::Active;
            else c.state = CoreState::Idle;
        }
        if (settled) {
            if (thermalPressure >= 60)
                for (auto& c : a.cores) if (c.state == CoreState::HighLoad || (c.state == CoreState::Active && c.avgPct >= 50)) c.state = CoreState::ThermalPressure;
            const bool pressureOnOthers = anyHigh || a.pattern == LoadPattern::SingleThreadBound || a.pattern == LoadPattern::FewThreadsBound;
            if (pressureOnOthers) {
                size_t cap = std::max<size_t>(1, n / 4), used = 0;
                for (size_t k = n; k-- > 0 && used < cap;)
                    if (a.cores[k].state == CoreState::Idle && avg[k] < 3.0) { a.cores[k].state = CoreState::Reserve; ++used; }
            }
        }
        for (auto& c : a.cores) {
            if (c.state == CoreState::HighLoad) ++a.highLoad;
            else if (c.state == CoreState::ThermalPressure) ++a.thermal;
            else if (c.state == CoreState::Reserve) ++a.reserve;
        }

        // ---- physical cores / SMT ----
        if (topoOk) {
            std::map<unsigned, std::vector<size_t>> byPhys;
            for (size_t i = 0; i < n; ++i) byPhys[topo_.logical[i].physical].push_back(i);
            a.physicalCores = (unsigned)byPhys.size();
            unsigned smt = 0, smtBusy = 0;
            for (auto& kv : byPhys) {
                bool allIdle = true, allBusy = true;
                for (size_t i : kv.second) { if (avg[i] >= 10) allIdle = false; if (avg[i] < 60) allBusy = false; }
                if (allIdle) ++a.idlePhysical;
                if (kv.second.size() > 1) { ++smt; if (allBusy) ++smtBusy; }
            }
            a.smtContention = smt ? (double)smtBusy / (double)smt : 0.0;
        }

        // ---- summary ----
        switch (a.pattern) {
            case LoadPattern::SingleThreadBound: a.summary = "One logical processor is the bottleneck while the rest are mostly free - more cores would not help this workload."; break;
            case LoadPattern::FewThreadsBound: a.summary = "A few threads carry the load; most cores are underused."; break;
            case LoadPattern::Saturated: a.summary = "Nearly every logical processor is busy - the CPU itself is the limit."; break;
            case LoadPattern::Uneven: a.summary = "Load is spread unevenly across cores."; break;
            case LoadPattern::Balanced: a.summary = "Load is spread fairly evenly across cores."; break;
            case LoadPattern::Light: a.summary = "Light load; plenty of headroom."; break;
            case LoadPattern::Idle: a.summary = "The CPU is essentially idle."; break;
            default: a.summary = "Collecting data (about 5 samples)."; break;
        }
        return a;
    }

private:
    size_t win_;
    CpuTopology topo_;
    std::vector<std::deque<double>> hist_;
};

} // namespace quadrest::intel
