#pragma once
// QUADREST Phase 5 - predictive thermal model.
// Model: first-order heat soak under a CONSTANT load,  T(t) = Tss + (T0 - Tss) * exp(-t / tau).
// Fitted to the last ~3 minutes of readings by a grid search over tau with a linear least-squares fit of (Tss, T0) for each tau.
// HONESTY RULES: a forecast is shown only when (a) enough data, (b) the load was steady (the model assumes constant power),
// (c) the fit explains the data, (d) the result is physically plausible. Every forecast carries an error band that widens
// with the horizon, and always says "if the load stays the same". It is a model, not a measurement and not a guarantee.
#include <algorithm>
#include <cmath>
#include <deque>
#include <string>
#include <vector>

namespace quadrest::predict {

struct ForecastPoint { double afterSec = 0, tempC = 0, bandC = 0; };

struct ThermalForecast {
    bool valid = false;
    std::string reasonCode = "collecting";   // collecting | load_changing | no_trend | implausible | stable | ok
    std::string note;
    double nowC = 0, steadyStateC = 0, tauSec = 0, r2 = 0, confidence = 0;
    std::vector<ForecastPoint> points;       // +30 s, +60 s, +120 s
    bool limitReachable = false;             // steady state is above the limit while now is below it, within the horizon
    double secondsToLimit = 0;
    double limitC = 0;
};

class ThermalForecaster {
public:
    explicit ThermalForecaster(double limitC = 85.0, double windowSec = 180.0) : limit_(limitC), win_(windowSec) {}
    void setLimit(double c) { limit_ = c; }
    void reset() { p_.clear(); }

    void add(double t, double tempC, double loadPct) {
        if (!p_.empty() && t <= p_.back().t) p_.clear();
        p_.push_back({t, tempC, loadPct});
        while (!p_.empty() && t - p_.front().t > win_) p_.pop_front();
    }

    ThermalForecast forecast() const {
        ThermalForecast f;
        f.limitC = limit_;
        if (p_.empty()) return f;
        f.nowC = p_.back().c;
        const size_t n = p_.size();
        const double span = p_.back().t - p_.front().t;
        if (n < 20 || span < 60.0) { f.note = "Collecting data (about a minute of readings is needed)."; return f; }

        double lm = 0;
        for (auto& q : p_) lm += q.load;
        lm /= (double)n;
        double lv = 0;
        for (auto& q : p_) lv += (q.load - lm) * (q.load - lm);
        const double lsd = std::sqrt(lv / (double)n);
        if (lsd > 15.0) { f.reasonCode = "load_changing"; f.note = "The load changed a lot during the last minutes, so a constant-load heat model would be misleading. No forecast."; return f; }

        double tmin = 1e9, tmax = -1e9;
        for (auto& q : p_) { tmin = std::min(tmin, q.c); tmax = std::max(tmax, q.c); }
        const double t0 = p_.front().t;
        double mean = 0;
        for (auto& q : p_) mean += q.c;
        mean /= (double)n;
        double sst = 0;
        for (auto& q : p_) sst += (q.c - mean) * (q.c - mean);

        if (tmax - tmin < 2.0) {          // flat: temperature is already settled
            f.valid = true; f.reasonCode = "stable"; f.steadyStateC = mean; f.tauSec = 0; f.r2 = 1; f.confidence = std::min(1.0, span / 120.0);
            const double band = 2.0 * std::sqrt(sst / (double)n) + 1.0;
            for (double h : {30.0, 60.0, 120.0}) f.points.push_back({h, mean, band});
            f.note = "Temperature has settled; it should stay about here while the load stays the same.";
            return f;
        }

        // grid search over tau; for each tau fit T = a + b*exp(-t/tau)
        double bestSse = 1e300, bestA = 0, bestB = 0, bestTau = 0;
        for (double tau = 15.0; tau <= 900.0; tau *= 1.12) {
            double sx = 0, sxx = 0, sy = 0, sxy = 0;
            for (auto& q : p_) { const double x = std::exp(-(q.t - t0) / tau); sx += x; sxx += x * x; sy += q.c; sxy += x * q.c; }
            const double den = (double)n * sxx - sx * sx;
            if (std::fabs(den) < 1e-12) continue;
            const double b = ((double)n * sxy - sx * sy) / den, a = (sy - b * sx) / (double)n;
            double sse = 0;
            for (auto& q : p_) { const double e = q.c - (a + b * std::exp(-(q.t - t0) / tau)); sse += e * e; }
            if (sse < bestSse) { bestSse = sse; bestA = a; bestB = b; bestTau = tau; }
        }
        const double rms = std::sqrt(bestSse / (double)n);
        f.r2 = sst > 1e-9 ? std::max(0.0, 1.0 - bestSse / sst) : 0.0;
        f.tauSec = bestTau; f.steadyStateC = bestA;
        if (f.r2 < 0.6 || bestTau <= 0) { f.reasonCode = "no_trend"; f.note = "The readings do not follow a clear heat-soak curve (noise or varying cooling), so no forecast is shown."; return f; }
        if (bestA > 115.0 || bestA < tmin - 15.0 || bestTau >= 880.0 || bestTau <= 15.5) {
            f.reasonCode = "implausible"; f.note = "The fitted curve is not physically plausible (too hot, too slow or too fast). No forecast."; return f;
        }
        f.valid = true; f.reasonCode = "ok";
        f.confidence = std::clamp(f.r2 * std::min(1.0, span / 120.0) * std::min(1.0, (double)n / 40.0), 0.0, 1.0);
        const double tNow = p_.back().t - t0;
        auto at = [&](double h) { return bestA + bestB * std::exp(-(tNow + h) / bestTau); };
        for (double h : {30.0, 60.0, 120.0}) f.points.push_back({h, at(h), 2.0 * rms * (1.0 + h / std::max(span, 30.0)) + 0.5});
        // time until the limit: only when the curve is heading above it
        if (bestA > limit_ && f.nowC < limit_) {
            // solve a + b*exp(-(tNow+x)/tau) = limit  ->  x = -tau*ln((limit-a)/b) - tNow
            const double x = -bestTau * std::log((limit_ - bestA) / bestB) - tNow;
            if (std::isfinite(x) && x > 0 && x <= 600.0) { f.limitReachable = true; f.secondsToLimit = x; }
        }
        f.note = f.limitReachable ? "If the load stays exactly the same, the limit could be reached in about that time. A model estimate with an error band, not a guarantee."
                                  : "If the load stays the same, the temperature should level off near the steady-state value. A model estimate, not a guarantee.";
        return f;
    }

private:
    struct P { double t, c, load; };
    double limit_, win_;
    std::deque<P> p_;
};

} // namespace quadrest::predict
