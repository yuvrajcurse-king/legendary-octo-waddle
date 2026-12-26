#pragma once
// QUADREST Phase 4 - honest before/after measurement of an optimization session.
//
// "Before" = the last ~30 s of telemetry before the changes were applied, "after" = telemetry once things have settled.
// Those are two different moments of a live PC, so a difference only counts when it is larger than the normal sample-to-sample
// noise (two standard errors) AND larger than a minimum size that a person could notice. Everything else is reported as
// "no measurable change" - QUADREST never turns noise into a success story.
#include "intelligence/memory_pressure.h"
#include "intelligence/types.h"
#include "optimizer/controller.h"
#include <cmath>
#include <cstdio>
#include <deque>
#include <string>
#include <vector>

namespace quadrest::adapt {

struct Series {
    std::vector<double> v;
    void add(double x) { v.push_back(x); }
    size_t n() const { return v.size(); }
    double mean() const { double s = 0; for (double x : v) s += x; return v.empty() ? 0 : s / (double)v.size(); }
    double sd() const {
        if (v.size() < 2) return 0;
        const double m = mean(); double s = 0;
        for (double x : v) s += (x - m) * (x - m);
        return std::sqrt(s / (double)(v.size() - 1));
    }
};

enum class Verdict { Insufficient, NoChange, Changed, Better, Worse };
inline const char* verdictName(Verdict v) { switch (v) { case Verdict::Better: return "better"; case Verdict::Worse: return "worse"; case Verdict::Changed: return "changed"; case Verdict::NoChange: return "no_measurable_change"; default: return "insufficient_data"; } }

struct MetricResult {
    std::string id, label, unit;
    bool available = false;
    double before = 0, after = 0, delta = 0, noise = 0;
    Verdict verdict = Verdict::Insufficient;
    int direction = 0;       // +1 higher is better, -1 lower is better, 0 neutral (just reported)
};

struct SessionSummary {
    double durationSec = 0;
    unsigned applied = 0, skipped = 0, failed = 0;
    unsigned prio = 0, eco = 0, aff = 0, trim = 0;
    double freedMb = 0;                // RAM released by memory trims (measured drop of the programs' working sets)
    unsigned restored = 0, closedMeanwhile = 0, restoreFailed = 0;
    std::vector<std::string> skipCodes;
    std::vector<MetricResult> metrics;
    std::string endReason;
    bool beforeEnough = false, afterEnough = false;
    std::string caveat = "Before and after are two different moments on a live PC. What you were doing may have changed in between.";
};

class SessionRecorder {
public:
    static constexpr double kBeforeWindowSec = 30.0, kSettleSec = 10.0;
    static constexpr size_t kMinSamples = 8;

    // Feed one telemetry point every tick, always (also while no session is running: it fills the "before" window).
    void feed(const intel::TelemetryPoint& tp, const intel::MemoryAssessment& mem) {
        Row r;
        r.t = tp.t; r.cpu = tp.cpuTotal;
        r.availMb = (double)tp.ramAvail / 1048576.0;
        r.memScore = mem.valid ? mem.score : -1;
        r.lat = tp.diskOk ? tp.diskLatencyMs : -1;
        r.gpu = -1;
        for (auto& g : tp.gpus) if (g.utilOk) r.gpu = std::max(r.gpu, g.utilPct);
        if (phase_ == Phase::Idle) {
            pre_.push_back(r);
            while (!pre_.empty() && r.t - pre_.front().t > kBeforeWindowSec) pre_.pop_front();
        } else if (phase_ == Phase::Running) {
            if (r.t - start_ >= kSettleSec) post_.push_back(r);
        }
    }

    void begin(double now) {
        phase_ = Phase::Running; start_ = now; post_.clear();
        before_ = pre_;                   // freeze the "before" window
    }
    bool running() const { return phase_ == Phase::Running; }
    size_t beforeSamples() const { return pre_.size(); }
    size_t afterSamples() const { return post_.size(); }

    SessionSummary finish(double now, const opt::ApplyReport& ar, const opt::RestoreReport& rr, const std::string& reason) {
        SessionSummary s;
        s.durationSec = std::max(0.0, now - start_);
        s.applied = ar.applied; s.skipped = ar.skipped; s.failed = ar.failed; s.skipCodes = ar.skipCodes;
        for (auto& it : ar.items) if (it.applied) { if (it.kind == opt::ActionKind::LowerPriority) ++s.prio; else if (it.kind == opt::ActionKind::EcoQos) ++s.eco; else if (it.kind == opt::ActionKind::TrimMemory) ++s.trim; else ++s.aff; }
        s.freedMb = (double)ar.freedBytes / 1048576.0;
        s.restored = rr.restored; s.closedMeanwhile = rr.gone; s.restoreFailed = rr.failed;
        s.endReason = reason;
        s.beforeEnough = before_.size() >= kMinSamples;
        s.afterEnough = post_.size() >= kMinSamples;
        auto build = [&](const char* id, const char* label, const char* unit, int dir, double minAbs, auto get, bool needValid) {
            MetricResult m; m.id = id; m.label = label; m.unit = unit; m.direction = dir;
            Series b, a;
            for (auto& r : before_) { double x = get(r); if (!needValid || x >= 0) b.add(x); }
            for (auto& r : post_) { double x = get(r); if (!needValid || x >= 0) a.add(x); }
            if (b.n() == 0 || a.n() == 0) { m.verdict = Verdict::Insufficient; return m; }
            m.available = true; m.before = b.mean(); m.after = a.mean(); m.delta = m.after - m.before;
            if (b.n() < kMinSamples || a.n() < kMinSamples) { m.verdict = Verdict::Insufficient; return m; }
            m.noise = 2.0 * std::sqrt(b.sd() * b.sd() / (double)b.n() + a.sd() * a.sd() / (double)a.n());   // ~95 % band of the difference of two means
            const bool real = std::fabs(m.delta) > m.noise && std::fabs(m.delta) >= minAbs;
            if (!real) m.verdict = Verdict::NoChange;
            else if (dir == 0) m.verdict = Verdict::Changed;
            else m.verdict = ((m.delta > 0) == (dir > 0)) ? Verdict::Better : Verdict::Worse;
            return m;
        };
        s.metrics.push_back(build("cpu_total", "CPU load (all cores)", "%", 0, 3.0, [](const Row& r) { return r.cpu; }, false));
        s.metrics.push_back(build("ram_available", "Available memory", "MB", +1, 150.0, [](const Row& r) { return r.availMb; }, false));
        s.metrics.push_back(build("mem_pressure", "Memory pressure score", "pts", -1, 5.0, [](const Row& r) { return r.memScore; }, true));
        s.metrics.push_back(build("disk_latency", "Disk latency", "ms", -1, 2.0, [](const Row& r) { return r.lat; }, true));
        s.metrics.push_back(build("gpu_util", "GPU load (busiest GPU)", "%", 0, 3.0, [](const Row& r) { return r.gpu; }, true));
        phase_ = Phase::Idle;
        post_.clear(); before_.clear();
        pre_.clear();
        return s;
    }

private:
    struct Row { double t = 0, cpu = 0, availMb = 0, memScore = 0, lat = 0, gpu = 0; };
    enum class Phase { Idle, Running } phase_ = Phase::Idle;
    std::deque<Row> pre_;
    std::vector<Row> post_;
    std::deque<Row> before_;
    double start_ = 0;
};

inline std::string jsonNum(double v) { if (!std::isfinite(v)) return "null"; char b[48]; snprintf(b, sizeof b, "%.2f", v); return b; }

// Schema quadrest.optsession/1 - exportable: counts, reason codes and hardware CLASS only (no program names, no hardware model names).
inline std::string sessionToJson(const SessionSummary& s, const std::string& tier, const std::string& cohort, const std::string& version) {
    std::string j = "{\n  \"schema\": \"quadrest.optsession/1\",\n  \"app_version\": \"" + version + "\",\n  \"tier\": \"" + tier + "\",\n  \"hardware_class\": \"" + cohort + "\",\n";
    char b[256];
    snprintf(b, sizeof b, "  \"duration_s\": %.0f,\n  \"end_reason\": \"%s\",\n  \"changes\": {\"applied\": %u, \"skipped\": %u, \"failed\": %u, \"priority\": %u, \"efficiency_mode\": %u, \"affinity\": %u, \"memory_trim\": %u, \"ram_freed_mb\": %.0f},\n",
             s.durationSec, s.endReason.c_str(), s.applied, s.skipped, s.failed, s.prio, s.eco, s.aff, s.trim, s.freedMb);
    j += b;
    snprintf(b, sizeof b, "  \"restore\": {\"restored\": %u, \"closed_meanwhile\": %u, \"failed\": %u},\n", s.restored, s.closedMeanwhile, s.restoreFailed);
    j += b;
    j += "  \"skip_codes\": [";
    for (size_t i = 0; i < s.skipCodes.size(); ++i) j += (i ? ", \"" : "\"") + s.skipCodes[i] + "\"";
    j += "],\n  \"metrics\": [";
    for (size_t i = 0; i < s.metrics.size(); ++i) {
        const auto& m = s.metrics[i];
        j += i ? ",\n    " : "\n    ";
        j += "{\"id\": \"" + m.id + "\", \"unit\": \"" + m.unit + "\", \"before\": " + (m.available ? jsonNum(m.before) : "null") + ", \"after\": " + (m.available ? jsonNum(m.after) : "null") +
             ", \"delta\": " + (m.available ? jsonNum(m.delta) : "null") + ", \"noise_band\": " + (m.available ? jsonNum(m.noise) : "null") + ", \"verdict\": \"" + verdictName(m.verdict) + "\"}";
    }
    j += "\n  ],\n  \"caveat\": \"" + s.caveat + "\"\n}\n";
    return j;
}

inline std::string sessionToText(const SessionSummary& s) {
    std::string t;
    char b[320];
    snprintf(b, sizeof b, "Session ended (%s) after %.0f s.\nChanges: %u applied (%u priority, %u efficiency mode, %u core restriction, %u memory trim), %u skipped, %u failed.\nRestore: %u restored, %u programs had already closed, %u could not be restored.\n",
             s.endReason.c_str(), s.durationSec, s.applied, s.prio, s.eco, s.aff, s.trim, s.skipped, s.failed, s.restored, s.closedMeanwhile, s.restoreFailed);
    t += b;
    if (s.trim) { snprintf(b, sizeof b, "Memory: %.0f MB of RAM freed from %u idle background program(s) (measured right after the trim; Windows may use it as cache).\n", s.freedMb, s.trim); t += b; }
    if (!s.beforeEnough || !s.afterEnough) t += "Not enough samples for a before/after comparison (need about 8 before and 8 after).\n";
    for (auto& m : s.metrics) {
        if (!m.available) continue;
        const char* v = m.verdict == Verdict::Better ? "better" : m.verdict == Verdict::Worse ? "worse" : m.verdict == Verdict::Changed ? "changed" : m.verdict == Verdict::NoChange ? "no measurable change" : "not enough data";
        snprintf(b, sizeof b, "  %-24s %8.1f -> %8.1f %s  (%+.1f, noise band +/-%.1f)  %s\n", m.label.c_str(), m.before, m.after, m.unit.c_str(), m.delta, m.noise, v);
        t += b;
    }
    t += s.caveat + "\n";
    return t;
}

} // namespace quadrest::adapt
