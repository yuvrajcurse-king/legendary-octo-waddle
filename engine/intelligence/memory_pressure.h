#pragma once
// QUADREST Phase 3 - memory pressure analysis.
// "RAM used 85%" is NOT pressure by itself: Windows deliberately fills free RAM with cache that it hands back instantly.
// Pressure is scored from signals that actually hurt: little memory left available, commit charge near its limit,
// heavy pagefile use, a high hard-fault (pages-input) rate, and a shrinking availability trend.
#include "intelligence/stats.h"
#include "intelligence/types.h"
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace quadrest::intel {

enum class PressureLevel { Unknown, Low, Moderate, High, Critical };

inline const char* pressureName(PressureLevel l) {
    switch (l) {
        case PressureLevel::Low: return "Low";
        case PressureLevel::Moderate: return "Moderate";
        case PressureLevel::High: return "High";
        case PressureLevel::Critical: return "Critical";
        default: return "Collecting data";
    }
}

// Thresholds for "how little memory is left". Defaults reproduce the Phase 3 behaviour exactly (percent OR megabytes).
// Phase 4 derives them from the installed RAM size (see adaptive/policy.h): 5 % of 128 GB is 6 GB, which is not "critical".
// A percentage of 0 means "ignore the percentage, use megabytes only".
struct MemoryThresholds {
    double critPct = 5.0, critMb = 512.0;
    double lowPct = 10.0, lowMb = 1024.0;
    double limitedPct = 20.0, limitedMb = 0.0;
};

struct MemoryAssessment {
    bool valid = false;
    PressureLevel level = PressureLevel::Unknown;
    double score = 0;                 // 0..100
    double availPct = 0, commitPct = 0;
    double availTrendMbPerMin = 0;    // negative = shrinking
    bool trendOk = false;
    std::vector<std::string> reasonCodes;
    std::vector<std::string> reasons;
};

class MemoryPressureAnalyzer {
public:
    MemoryPressureAnalyzer() : avail_(120.0), faults_(30.0) {}
    void reset() { avail_.clear(); faults_.clear(); }
    void setThresholds(const MemoryThresholds& t) { th_ = t; }
    const MemoryThresholds& thresholds() const { return th_; }

    MemoryAssessment update(const TelemetryPoint& p) {
        MemoryAssessment a;
        if (p.ramTotal == 0) return a;
        a.valid = true;
        const double totalMb = (double)p.ramTotal / 1048576.0, availMb = (double)p.ramAvail / 1048576.0;
        a.availPct = 100.0 * availMb / totalMb;
        a.commitPct = p.commitLimit ? 100.0 * (double)p.commitUsed / (double)p.commitLimit : 0.0;
        avail_.add(p.t, availMb);
        if (p.pagesInputOk) faults_.add(p.t, p.pagesInputPerSec);

        auto add = [&](double pts, const char* code, std::string text) {
            a.score += pts;
            a.reasonCodes.push_back(code);
            a.reasons.push_back(std::move(text));
        };
        char b[160];
        auto below = [&](double pct, double mb) { return (pct > 0 && a.availPct < pct) || (mb > 0 && availMb < mb); };
        if (below(th_.critPct, th_.critMb)) {
            snprintf(b, sizeof b, "Only %.1f GB of memory is available (%.0f%% of RAM).", availMb / 1024.0, a.availPct);
            add(40, "avail_critical", b);
        } else if (below(th_.lowPct, th_.lowMb)) {
            snprintf(b, sizeof b, "Available memory is low: %.1f GB (%.0f%% of RAM).", availMb / 1024.0, a.availPct);
            add(28, "avail_low", b);
        } else if (below(th_.limitedPct, th_.limitedMb)) {
            snprintf(b, sizeof b, "Available memory is getting limited: %.1f GB (%.0f%%).", availMb / 1024.0, a.availPct);
            add(12, "avail_limited", b);
        }
        if (a.commitPct >= 90.0) { snprintf(b, sizeof b, "Commit charge is at %.0f%% of its limit - allocations may start failing.", a.commitPct); add(30, "commit_critical", b); }
        else if (a.commitPct >= 80.0) { snprintf(b, sizeof b, "Commit charge is high (%.0f%% of limit).", a.commitPct); add(18, "commit_high", b); }
        else if (a.commitPct >= 70.0) { snprintf(b, sizeof b, "Commit charge is %.0f%% of limit.", a.commitPct); add(8, "commit_elevated", b); }
        if (p.pagefileOk) {
            if (p.pagefilePct >= 80.0) { snprintf(b, sizeof b, "The pagefile is %.0f%% full.", p.pagefilePct); add(15, "pagefile_high", b); }
            else if (p.pagefilePct >= 50.0) { snprintf(b, sizeof b, "The pagefile is %.0f%% used.", p.pagefilePct); add(8, "pagefile_elevated", b); }
        }
        if (p.pagesInputOk && faults_.size() >= 5) {
            double f = faults_.meanLast(5);
            if (f >= 500.0) { snprintf(b, sizeof b, "Heavy paging: %.0f pages/s are being read back from disk.", f); add(20, "hard_faults_heavy", b); }
            else if (f >= 100.0) { snprintf(b, sizeof b, "Some paging: %.0f pages/s read back from disk.", f); add(10, "hard_faults", b); }
        }
        Fit f = avail_.fit();
        if (f.ok && f.n >= 8 && f.spanSec >= 30.0) {
            a.trendOk = true;
            a.availTrendMbPerMin = f.slopePerSec * 60.0;
            if (a.availTrendMbPerMin <= -200.0 && f.r2 >= 0.6) {
                snprintf(b, sizeof b, "Available memory is shrinking by about %.0f MB/min.", -a.availTrendMbPerMin);
                add(10, "avail_shrinking", b);
            }
        }
        a.score = std::min(100.0, a.score);
        a.level = a.score >= 70 ? PressureLevel::Critical : a.score >= 45 ? PressureLevel::High : a.score >= 20 ? PressureLevel::Moderate : PressureLevel::Low;
        if (a.reasons.empty()) { a.reasonCodes.push_back("none"); a.reasons.push_back("Plenty of memory is available; high \"used\" percentages here are mostly Windows cache."); }
        return a;
    }

private:
    TimeSeries avail_, faults_;
    MemoryThresholds th_;
};

} // namespace quadrest::intel
