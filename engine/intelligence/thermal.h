#pragma once
// QUADREST Phase 3 - thermal trend estimator.
// HONESTY NOTE: this is a trend estimate over the last ~90 s of readings, not a temperature forecast. The thresholds are
// generic defaults (the real throttle point differs per CPU/GPU model and QUADREST does not know it), and the
// projection is only a straight-line extrapolation that is shown only when the recent data is clearly linear.
#include "intelligence/stats.h"
#include <algorithm>
#include <string>

namespace quadrest::intel {

enum class ThermalState { Unknown, Normal, Warming, Cooling, Elevated, High };

inline const char* thermalStateName(ThermalState s) {
    switch (s) {
        case ThermalState::Normal: return "Normal";
        case ThermalState::Warming: return "Warming";
        case ThermalState::Cooling: return "Cooling";
        case ThermalState::Elevated: return "Elevated";
        case ThermalState::High: return "High";
        default: return "Collecting data";
    }
}

struct ThermalLimits { double floorC = 40, warnC = 75, highC = 85; };

struct ThermalAssessment {
    bool valid = false;              // at least one reading
    double tempC = 0;
    double slopeCPerMin = 0;
    double r2 = 0;
    double pressure = 0;             // 0..100, heuristic "thermal pressure" score
    double confidence = 0;           // 0..1, how much to trust slope/state
    ThermalState state = ThermalState::Unknown;
    bool projectionValid = false;
    double minutesToHigh = 0;        // only meaningful when projectionValid
    std::string note;
};

class ThermalTrendEstimator {
public:
    explicit ThermalTrendEstimator(ThermalLimits lim = {}) : lim_(lim), series_(90.0) {}
    void setLimits(ThermalLimits l) { lim_ = l; }
    void reset() { series_.clear(); }

    ThermalAssessment update(double t, bool ok, double tempC) {
        if (ok) series_.add(t, tempC);
        else series_.clear();
        return assess();
    }

    ThermalAssessment assess() const {
        ThermalAssessment a;
        if (series_.empty()) return a;
        a.valid = true;
        a.tempC = series_.last();
        Fit f = series_.fit();
        const bool enough = f.ok && f.n >= 6 && f.spanSec >= 15.0;
        if (enough) {
            a.slopeCPerMin = f.slopePerSec * 60.0;
            a.r2 = f.r2;
            a.confidence = std::clamp(f.r2 * std::min(1.0, f.spanSec / 60.0), 0.0, 1.0);
        }
        // level part: floor..high maps to 0..70, above "high" climbs to 100
        double level = std::clamp((a.tempC - lim_.floorC) / (lim_.highC - lim_.floorC), 0.0, 1.0) * 70.0;
        if (a.tempC >= lim_.highC) level = 70.0 + std::min(30.0, (a.tempC - lim_.highC) * 3.0);
        double trend = (enough && a.slopeCPerMin > 0 && a.r2 >= 0.5) ? std::min(25.0, a.slopeCPerMin * 5.0) : 0.0;
        a.pressure = std::min(100.0, level + trend);

        if (!enough) { a.state = ThermalState::Unknown; a.note = "Collecting at least 15 s of readings before judging the trend."; }
        else if (a.tempC >= lim_.highC) { a.state = ThermalState::High; a.note = "Above the generic high-temperature mark; the hardware's own thermal protection stays in charge."; }
        else if (a.tempC >= lim_.warnC) { a.state = ThermalState::Elevated; a.note = "Warm. Normal under sustained load; check airflow if it keeps rising."; }
        else if (a.slopeCPerMin >= 2.0 && a.r2 >= 0.5) { a.state = ThermalState::Warming; a.note = "Temperature is climbing."; }
        else if (a.slopeCPerMin <= -2.0 && a.r2 >= 0.5) { a.state = ThermalState::Cooling; a.note = "Temperature is falling."; }
        else { a.state = ThermalState::Normal; a.note = "No significant trend."; }

        if (enough && a.state != ThermalState::High && a.slopeCPerMin >= 0.5 && a.r2 >= 0.6 && f.spanSec >= 30.0) {
            double m = (lim_.highC - a.tempC) / a.slopeCPerMin;
            if (m > 0 && m <= 15.0) {
                a.projectionValid = true;
                a.minutesToHigh = m;
                a.note += " If this exact trend continued it would reach the high mark in ~" + std::to_string((int)(m + 0.5)) +
                          " min (straight-line estimate, not a forecast).";
            }
        }
        return a;
    }

private:
    ThermalLimits lim_;
    TimeSeries series_;
};

} // namespace quadrest::intel
