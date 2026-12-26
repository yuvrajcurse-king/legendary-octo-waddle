#pragma once
// QUADREST Phase 3 - intelligence engine: owns the analyzers, feeds them one telemetry point at a time and returns one
// AnalysisResult. Pure C++ (no OS calls) - the Windows side only converts Snapshot -> TelemetryPoint and samples processes.
#include "adaptive/policy.h"
#include "intelligence/load_distribution.h"
#include "intelligence/memory_pressure.h"
#include "intelligence/modes.h"
#include "intelligence/process_catalog.h"
#include "intelligence/recommendations.h"
#include "intelligence/task_detector.h"
#include "intelligence/thermal.h"
#include "intelligence/types.h"
#include <algorithm>
#include <string>
#include <vector>

namespace quadrest::intel {

struct EngineSettings {
    TaskMode mode = TaskMode::Balanced;   // chosen by the user
    bool detection = false;               // opt-in: look at running programs to suggest a mode
    UserLists lists;
};

struct AnalysisResult {
    std::string stamp;
    double t = 0;
    TaskMode mode = TaskMode::Balanced;
    bool detectionEnabled = false;
    DetectionResult detection;
    TaskMode stableSuggestion = TaskMode::Balanced;   // detection result after hysteresis (3 consistent evaluations)
    LoadAssessment cpu;
    ThermalAssessment cpuThermal;
    std::vector<GpuThermalView> gpuThermal;
    MemoryAssessment mem;
    std::vector<Recommendation> recs;
    std::vector<AppGroup> topApps;                     // local display only; empty when detection is off
};

class IntelligenceEngine {
public:
    IntelligenceEngine() : load_(10), cpuSeries_(30.0) {}

    void setTopology(const CpuTopology& t) { load_.setTopology(t); }
    void setSettings(const EngineSettings& s) {
        const bool detectionChanged = s.detection != set_.detection;
        set_ = s;
        if (detectionChanged || !s.detection) { pending_ = stable_ = TaskMode::Balanced; pendingCount_ = 0; }
    }
    const EngineSettings& settings() const { return set_; }
    // Phase 4: hardware-adapted thresholds. Without this call the engine behaves exactly as in Phase 3.
    void setAdaptive(const adapt::AdaptivePolicy& p) {
        adaptive_ = p; haveAdaptive_ = true;
        mem_.setThresholds(p.mem);
        cpuThermal_.setLimits(p.cpuLimits);
        gpuTherm_.clear();                         // rebuilt with the new limits on the next update
    }

    // procs: null when detection is off (QUADREST then never looks at running programs for this analysis).
    // procsFresh: true only when `procs` was re-sampled since the last call (hysteresis counts fresh evaluations only).
    AnalysisResult update(const TelemetryPoint& tp, const std::vector<ProcessInfo>* procs, bool procsFresh, const std::string& stamp) {
        AnalysisResult r;
        r.stamp = stamp;
        r.t = tp.t;
        r.mode = set_.mode;
        r.detectionEnabled = set_.detection && procs != nullptr;

        r.cpuThermal = cpuThermal_.update(tp.t, tp.cpuTempOk, tp.cpuTempC);
        r.cpu = load_.update(tp.perCore, r.cpuThermal.valid ? r.cpuThermal.pressure : 0.0);
        cpuSeries_.add(tp.t, tp.cpuTotal);
        r.mem = mem_.update(tp);

        if (gpuTherm_.size() != tp.gpus.size()) {
            gpuTherm_.clear();
            for (const auto& g : tp.gpus)   // integrated GPUs share the CPU package: use the CPU limits; dedicated ones their own
                gpuTherm_.emplace_back(haveAdaptive_ ? (g.integratedLikely ? adaptive_.cpuLimits : adaptive_.gpuLimits) : ThermalLimits{40, 78, 88});
        }
        for (size_t i = 0; i < tp.gpus.size(); ++i) {
            GpuThermalView v;
            v.name = tp.gpus[i].name;
            v.integrated = tp.gpus[i].integratedLikely;
            v.a = gpuTherm_[i].update(tp.t, tp.gpus[i].tempOk, tp.gpus[i].tempC);
            r.gpuThermal.push_back(std::move(v));
        }

        std::vector<AppGroup> groups;
        if (r.detectionEnabled) {
            groups = groupProcesses(*procs, set_.lists);
            r.detection = detectTask(groups, cpuSeries_.mean());
            if (procsFresh) {
                if (r.detection.suggested == pending_) ++pendingCount_;
                else { pending_ = r.detection.suggested; pendingCount_ = 1; }
                if (pendingCount_ >= 3) stable_ = pending_;
            }
            r.stableSuggestion = stable_;
            r.topApps = pickTop(groups);
        }

        RecInput in;
        in.mode = set_.mode;
        in.tp = &tp;
        in.cpu = &r.cpu;
        in.cpuThermal = &r.cpuThermal;
        in.gpuThermal = &r.gpuThermal;
        in.mem = &r.mem;
        in.groups = r.detectionEnabled ? &groups : nullptr;
        in.detection = r.detectionEnabled ? &r.detection : nullptr;
        in.stableSuggestion = r.stableSuggestion;
        in.detectionEnabled = r.detectionEnabled;
        if (haveAdaptive_) { in.bgCpuScale = adaptive_.bgCpuScale; in.diskLatencyScale = adaptive_.diskLatencyScale; in.diskLatencyMinMs = adaptive_.diskLatencyMinMs; }
        r.recs = buildRecommendations(in);
        return r;
    }

private:
    static std::vector<AppGroup> pickTop(const std::vector<AppGroup>& g) {
        std::vector<const AppGroup*> sel;
        auto take = [&](auto key, size_t n) {
            std::vector<const AppGroup*> v;
            for (auto& x : g) v.push_back(&x);
            std::sort(v.begin(), v.end(), [&](const AppGroup* a, const AppGroup* b) { return key(*a) > key(*b); });
            for (size_t i = 0; i < v.size() && i < n; ++i)
                if (key(*v[i]) > 0 && std::find(sel.begin(), sel.end(), v[i]) == sel.end()) sel.push_back(v[i]);
        };
        take([](const AppGroup& a) { return a.cpuPct; }, 3);
        take([](const AppGroup& a) { return (double)a.workingSet; }, 3);
        take([](const AppGroup& a) { return a.gpuOk ? a.gpuPct : 0.0; }, 2);
        std::sort(sel.begin(), sel.end(), [](const AppGroup* a, const AppGroup* b) { return a->cpuPct > b->cpuPct; });
        std::vector<AppGroup> out;
        for (auto* p : sel) out.push_back(*p);
        return out;
    }

    EngineSettings set_;
    LoadDistributionAnalyzer load_;
    ThermalTrendEstimator cpuThermal_;
    std::vector<ThermalTrendEstimator> gpuTherm_;
    MemoryPressureAnalyzer mem_;
    TimeSeries cpuSeries_;
    TaskMode pending_ = TaskMode::Balanced, stable_ = TaskMode::Balanced;
    int pendingCount_ = 0;
    adapt::AdaptivePolicy adaptive_;
    bool haveAdaptive_ = false;
};

} // namespace quadrest::intel
