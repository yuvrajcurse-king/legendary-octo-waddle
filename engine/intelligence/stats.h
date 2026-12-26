#pragma once
// QUADREST Phase 3 - tiny time-series helper: rolling window + least-squares trend.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <deque>

namespace quadrest::intel {

struct Fit {
    bool ok = false;
    double slopePerSec = 0;   // units per second
    double r2 = 0;            // 0..1, how well a straight line explains the window
    double mean = 0;
    double spanSec = 0;
    size_t n = 0;
};

class TimeSeries {
public:
    explicit TimeSeries(double windowSec = 90.0, size_t maxPoints = 600) : win_(windowSec), max_(maxPoints) {}

    void add(double t, double v) {
        if (!pts_.empty() && t <= pts_.back().t) pts_.clear();   // clock went backwards / duplicate: start over, never guess
        pts_.push_back({t, v});
        while (!pts_.empty() && t - pts_.front().t > win_) pts_.pop_front();
        while (pts_.size() > max_) pts_.pop_front();
    }
    void clear() { pts_.clear(); }
    size_t size() const { return pts_.size(); }
    bool empty() const { return pts_.empty(); }
    double last() const { return pts_.empty() ? 0.0 : pts_.back().v; }
    double spanSec() const { return pts_.size() < 2 ? 0.0 : pts_.back().t - pts_.front().t; }

    double mean() const {
        if (pts_.empty()) return 0;
        double s = 0;
        for (auto& p : pts_) s += p.v;
        return s / (double)pts_.size();
    }
    double meanLast(size_t k) const {
        if (pts_.empty()) return 0;
        k = std::min(k, pts_.size());
        double s = 0;
        for (size_t i = pts_.size() - k; i < pts_.size(); ++i) s += pts_[i].v;
        return s / (double)k;
    }
    double max() const {
        double m = 0;
        bool f = true;
        for (auto& p : pts_) { if (f || p.v > m) m = p.v; f = false; }
        return m;
    }

    Fit fit() const {
        Fit f;
        f.n = pts_.size();
        if (f.n < 3) return f;
        const double t0 = pts_.front().t;
        double sx = 0, sy = 0, sxx = 0, sxy = 0, syy = 0;
        for (auto& p : pts_) {
            double x = p.t - t0;
            sx += x; sy += p.v; sxx += x * x; sxy += x * p.v; syy += p.v * p.v;
        }
        double n = (double)f.n;
        double dx = n * sxx - sx * sx;
        f.mean = sy / n;
        f.spanSec = pts_.back().t - t0;
        if (dx <= 1e-9) return f;
        f.slopePerSec = (n * sxy - sx * sy) / dx;
        double dy = n * syy - sy * sy;
        if (dy <= 1e-9) { f.r2 = 0; f.ok = true; return f; }   // perfectly flat series: slope 0, no trend
        double r = (n * sxy - sx * sy) / std::sqrt(dx * dy);
        f.r2 = std::clamp(r * r, 0.0, 1.0);
        f.ok = true;
        return f;
    }

private:
    struct P { double t, v; };
    std::deque<P> pts_;
    double win_;
    size_t max_;
};

} // namespace quadrest::intel
