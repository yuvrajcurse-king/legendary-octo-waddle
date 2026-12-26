#pragma once
// QUADREST 0.7.0 - PC Health Score (0-100): one number + four sub-scores from the live readings. Pure functions, no OS calls.
// Philosophy: a busy PC is not an unhealthy PC. Load only starts to cost points above ~50 % (CPU) / ~60 % (RAM); heat above 70 C; disk above 70 % activity.
// Unknown sensors (no temperature, no disk counters) never lower the score.
#include <algorithm>
#include <cmath>

namespace quadrest::intel {

struct HealthInput {
    double cpuPct = 0, ramPct = 0;
    bool tempOk = false;  double tempC = 0;
    bool diskOk = false;  double diskActivePct = 0, diskLatencyMs = 0;
    double memPressureScore = -1;      // 0-100 from the Phase 3 memory-pressure model (high = bad); -1 = unknown
};
struct HealthScore {
    int overall = 100, cpu = 100, memory = 100, thermal = 100, storage = 100;
    const char* verdict = "Excellent";
};

namespace health_detail {
inline double clamp100(double v) { return std::clamp(v, 0.0, 100.0); }
// Piecewise-linear: 100 until `a`, 60 at `b`, 0 at `c`.
inline double curve(double x, double a, double b, double c) {
    if (x <= a) return 100.0;
    if (x <= b) return 100.0 - (x - a) * 40.0 / (b - a);
    if (x <= c) return 60.0 - (x - b) * 60.0 / (c - b);
    return 0.0;
}
}

inline HealthScore computeHealth(const HealthInput& in) {
    using namespace health_detail;
    HealthScore h;
    h.cpu = (int)std::lround(clamp100(curve(in.cpuPct, 50, 85, 100)));
    double mem = curve(in.ramPct, 60, 85, 100);
    if (in.memPressureScore >= 0) mem = std::min(mem, 100.0 - 0.9 * clamp100(in.memPressureScore));
    h.memory = (int)std::lround(clamp100(mem));
    h.thermal = in.tempOk ? (int)std::lround(clamp100(curve(in.tempC, 70, 85, 100))) : 100;
    double st = 100.0;
    if (in.diskOk) st = std::min(curve(in.diskActivePct, 70, 95, 100) , curve(in.diskLatencyMs, 20, 80, 300));
    h.storage = (int)std::lround(clamp100(st));
    const double w = 0.30 * h.cpu + 0.30 * h.memory + 0.20 * h.thermal + 0.20 * h.storage;
    const int worst = std::min(std::min(h.cpu, h.memory), std::min(h.thermal, h.storage));
    h.overall = std::clamp((int)std::lround(std::min(w, worst + 30.0)), 0, 100);   // one bad area cannot hide behind three good ones
    h.verdict = h.overall >= 85 ? "Excellent" : h.overall >= 70 ? "Good" : h.overall >= 50 ? "Busy" : "Under stress";
    return h;
}

} // namespace quadrest::intel
