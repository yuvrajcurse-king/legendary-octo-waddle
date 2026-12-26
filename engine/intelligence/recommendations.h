#pragma once
// QUADREST Phase 3 - recommendation engine. ADVICE ONLY: nothing here changes the system.
// Every recommendation already carries the metadata Phase 4 needs for the Safety Manager (expected effect, risk,
// permission, reversibility) so that a future "apply" button can reuse it without redesign.
#include "intelligence/load_distribution.h"
#include "intelligence/memory_pressure.h"
#include "intelligence/modes.h"
#include "intelligence/task_detector.h"
#include "intelligence/thermal.h"
#include "intelligence/types.h"
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace quadrest::intel {

enum class Severity { Info = 0, Advice, Warning, Critical };
enum class Risk { None = 0, Low, Medium };

inline const char* severityName(Severity s) {
    switch (s) { case Severity::Info: return "info"; case Severity::Advice: return "advice"; case Severity::Warning: return "warning"; default: return "critical"; }
}
inline const char* riskName(Risk r) { return r == Risk::None ? "none" : r == Risk::Low ? "low" : "medium"; }

struct Recommendation {
    std::string id;                 // stable machine id, safe to export (e.g. "mem.pressure.high")
    Severity severity = Severity::Info;
    std::string title, detail;      // local display text; may contain program names (never exported)
    std::string expectedEffect;
    Risk risk = Risk::None;
    std::string permission = "None - advice only";
    bool reversible = true;
    bool actionable = false;        // Phase 3: always false (no automatic action exists yet)
};

struct GpuThermalView { std::string name; bool integrated = false; ThermalAssessment a; };

struct RecInput {
    TaskMode mode = TaskMode::Balanced;
    const TelemetryPoint* tp = nullptr;
    const LoadAssessment* cpu = nullptr;
    const ThermalAssessment* cpuThermal = nullptr;
    const std::vector<GpuThermalView>* gpuThermal = nullptr;
    const MemoryAssessment* mem = nullptr;
    const std::vector<AppGroup>* groups = nullptr;     // null when detection is off
    const DetectionResult* detection = nullptr;        // null when detection is off
    TaskMode stableSuggestion = TaskMode::Balanced;
    bool detectionEnabled = false;
    // Phase 4: hardware-adapted thresholds (defaults = Phase 3 behaviour)
    double bgCpuScale = 1.0;            // multiplies the mode's "background app is busy" CPU threshold
    double diskLatencyScale = 1.0;      // multiplies the mode's disk latency warning threshold ...
    double diskLatencyMinMs = 0.0;      // ... but never below this (e.g. a hard disk is slow by nature)
};

namespace detail {
inline std::string gbStr(uint64_t b) {
    char s[32];
    double g = (double)b / 1073741824.0;
    if (g >= 1.0) snprintf(s, sizeof s, "%.1f GB", g);
    else snprintf(s, sizeof s, "%.0f MB", (double)b / 1048576.0);
    return s;
}
inline std::string display(const std::string& exe) {   // "chrome.exe" -> "chrome"
    return exe.size() > 4 && exe.compare(exe.size() - 4, 4, ".exe") == 0 ? exe.substr(0, exe.size() - 4) : exe;
}
inline bool isPrimaryForMode(TaskMode mode, const AppGroup& g) { return g.info.modeHint == mode && mode != TaskMode::Balanced; }
}

inline std::vector<Recommendation> buildRecommendations(const RecInput& in) {
    std::vector<Recommendation> out;
    const ModePolicy& pol = policyFor(in.mode);
    char b[320];
    auto push = [&](Recommendation r) { out.push_back(std::move(r)); };

    // ---- optional background apps that are using memory (only categories the mode allows, never protected/unknown) ----
    auto backgroundApps = [&](auto keyFn, double minKey) {
        std::vector<const AppGroup*> v;
        if (!in.groups) return v;
        for (const auto& g : *in.groups) {
            if (g.info.isProtected || g.info.excluded || g.foreground) continue;
            if (!isBackgroundCandidate(in.mode, g.info.category)) continue;
            if (detail::isPrimaryForMode(in.mode, g)) continue;
            if (keyFn(g) >= minKey) v.push_back(&g);
        }
        return v;
    };

    // ---- memory ----
    if (in.mem && in.mem->valid && (in.mem->level == PressureLevel::High || in.mem->level == PressureLevel::Critical)) {
        const bool crit = in.mem->level == PressureLevel::Critical;
        Recommendation r;
        r.id = crit ? "mem.pressure.critical" : "mem.pressure.high";
        r.severity = crit ? Severity::Critical : Severity::Warning;
        r.title = crit ? "Memory pressure is critical" : "Memory pressure is high";
        r.detail = in.mem->reasons.empty() ? "" : in.mem->reasons.front();
        auto apps = backgroundApps([](const AppGroup& g) { return (double)g.workingSet; }, 300.0 * 1048576.0);
        std::sort(apps.begin(), apps.end(), [](const AppGroup* a, const AppGroup* c) { return a->workingSet > c->workingSet; });
        if (apps.size() > 4) apps.resize(4);
        uint64_t total = 0;
        std::string names, unsaved;
        for (auto* g : apps) {
            total += g->workingSet;
            names += (names.empty() ? "" : ", ") + detail::display(g->name) + " (" + detail::gbStr(g->workingSet) + ")";
            if (g->info.mayHaveUnsavedWork) unsaved += (unsaved.empty() ? "" : ", ") + detail::display(g->name);
        }
        if (!names.empty()) {
            r.detail += " Optional background apps using the most memory: " + names + ". Closing them yourself, if you don't need them, would free up to about " +
                        detail::gbStr(total) + ".";
            if (!unsaved.empty()) r.detail += " Save your work first - " + unsaved + " may hold unsaved data.";
            r.expectedEffect = "Frees up to ~" + detail::gbStr(total) + " of RAM (their current working set).";
            r.risk = Risk::Low;
            r.permission = "You close the apps yourself (QUADREST does not close anything)";
        } else if (in.groups) {
            r.detail += " No optional background apps stand out for the " + std::string(pol.name) + " mode; the memory is mostly used by your main task or by system components.";
            r.expectedEffect = "None from QUADREST; consider closing unused windows or adding RAM if this is typical.";
        } else {
            r.detail += " Turn on Task Detection to see which optional apps use the most memory.";
            r.expectedEffect = "Depends on what you close.";
        }
        push(std::move(r));
    } else if (in.mem && in.mem->valid && in.mem->level == PressureLevel::Moderate && in.mem->trendOk && in.mem->availTrendMbPerMin <= -200.0) {
        Recommendation r;
        r.id = "mem.trend.shrinking";
        r.severity = Severity::Advice;
        r.title = "Available memory is shrinking";
        snprintf(b, sizeof b, "Available memory is dropping by about %.0f MB/min. If this continues the system will start paging.", -in.mem->availTrendMbPerMin);
        r.detail = b;
        r.expectedEffect = "Early notice only.";
        push(std::move(r));
    }
    if (in.mem && in.mem->valid && in.mem->commitPct >= 90.0) {
        Recommendation r;
        r.id = "mem.commit.high";
        r.severity = Severity::Warning;
        r.title = "Commit charge is near its limit";
        snprintf(b, sizeof b, "Commit is at %.0f%% of the limit. New allocations can fail and programs may crash. A larger pagefile or more RAM raises the limit.", in.mem->commitPct);
        r.detail = b;
        r.expectedEffect = "Avoids out-of-memory failures.";
        r.permission = "Pagefile size is a Windows setting you change yourself (QUADREST does not)";
        push(std::move(r));
    }

    // ---- CPU ----
    if (in.cpu && in.cpu->valid) {
        if (in.cpu->pattern == LoadPattern::SingleThreadBound) {
            Recommendation r;
            r.id = "cpu.single_thread";
            r.severity = Severity::Info;
            r.title = "Workload is limited by one thread";
            r.detail = "One logical processor is saturated while the rest are mostly free. Spreading other programs around will not speed this task up; a faster single core would, or an app setting that enables more worker threads.";
            r.expectedEffect = "Explains why overall CPU % looks low while the task still feels slow.";
            push(std::move(r));
        }
        if (in.cpu->pattern == LoadPattern::Saturated) {
            Recommendation r;
            r.id = "cpu.saturated";
            r.severity = Severity::Advice;
            r.title = "CPU is saturated";
            r.detail = "Nearly every logical processor is busy.";
            auto bg = backgroundApps([](const AppGroup& g) { return g.cpuPct; }, pol.bgCpuFlagPct * in.bgCpuScale);
            std::sort(bg.begin(), bg.end(), [](const AppGroup* a, const AppGroup* c) { return a->cpuPct > c->cpuPct; });
            if (bg.size() > 3) bg.resize(3);
            std::string names;
            double sum = 0;
            for (auto* g : bg) { snprintf(b, sizeof b, "%s (%.0f%%)", detail::display(g->name).c_str(), g->cpuPct); names += (names.empty() ? "" : ", ") + std::string(b); sum += g->cpuPct; }
            if (!names.empty()) {
                r.detail += " Optional background apps using CPU: " + names + ".";
                snprintf(b, sizeof b, "Up to ~%.0f%% of total CPU capacity could be freed.", sum);
                r.expectedEffect = b;
                r.risk = Risk::Low;
                r.permission = "You close the apps yourself (QUADREST does not close anything)";
            } else {
                r.expectedEffect = "None from QUADREST - the load comes from your main task.";
            }
            push(std::move(r));
        }
        if (in.cpu->smtContention >= 0.75 && in.cpu->topologyKnown && in.cpu->pattern != LoadPattern::Saturated) {
            Recommendation r;
            r.id = "cpu.smt_contention";
            r.severity = Severity::Info;
            r.title = "Hyper-threads of the same cores are all busy";
            r.detail = "Most cores have every hardware thread busy, so extra threads compete for the same execution units.";
            r.expectedEffect = "Informational.";
            push(std::move(r));
        }
    }

    // ---- thermal ----
    auto thermalRec = [&](const ThermalAssessment& a, const char* idPrefix, const std::string& label) {
        if (!a.valid) return;
        const bool high = a.state == ThermalState::High;
        const bool rising = (a.state == ThermalState::Warming || a.state == ThermalState::Elevated) && a.slopeCPerMin >= 2.0 && a.r2 >= 0.5;
        if (!high && !rising && !a.projectionValid) return;
        Recommendation r;
        r.id = std::string(idPrefix) + (high ? ".high" : ".rising");
        r.severity = high ? Severity::Warning : Severity::Advice;
        snprintf(b, sizeof b, "%s is %s (%.0f \xC2\xB0""C, %+.1f \xC2\xB0""C/min)", label.c_str(), high ? "running hot" : "heating up", a.tempC, a.slopeCPerMin);
        r.title = b;
        r.detail = a.note + " Check airflow, dust and fan curves; a lower frame cap or lighter settings reduce heat. The hardware protects itself automatically - QUADREST never overrides thermal limits.";
        r.expectedEffect = "Prevents surprise throttling; QUADREST changes nothing.";
        push(std::move(r));
    };
    if (in.cpuThermal && pol.watchCpuHeat) thermalRec(*in.cpuThermal, "thermal.cpu", "CPU");
    if (in.gpuThermal && pol.watchGpuHeat)
        for (size_t i = 0; i < in.gpuThermal->size(); ++i) thermalRec((*in.gpuThermal)[i].a, "thermal.gpu", "GPU " + std::to_string(i));
    if (in.cpuThermal && !in.cpuThermal->valid && in.cpu && in.cpu->valid && in.cpu->meanPct >= 60.0) {
        Recommendation r;
        r.id = "thermal.cpu.unavailable";
        r.severity = Severity::Info;
        r.title = "CPU temperature is not available";
        r.detail = "Windows does not expose the CPU temperature on this PC, so thermal analysis is limited. Running LibreHardwareMonitor (as administrator) lets QUADREST read it.";
        r.expectedEffect = "Enables CPU thermal trend analysis.";
        push(std::move(r));
    }

    // ---- GPU ----
    if (in.tp) {
        for (size_t i = 0; i < in.tp->gpus.size(); ++i) {
            const GpuPoint& g = in.tp->gpus[i];
            if (g.vramOk && g.vramTotal > 0 && !g.integratedLikely && g.vramUsed <= g.vramTotal && (double)g.vramUsed / (double)g.vramTotal >= 0.92) {
                Recommendation r;
                r.id = "gpu.vram.high";
                r.severity = Severity::Advice;
                r.title = "GPU memory is almost full";
                snprintf(b, sizeof b, "GPU %zu is using %s of %s of VRAM. When VRAM runs out, textures spill into system RAM and stutter appears. Lower texture quality or resolution if you notice it.", i, detail::gbStr(g.vramUsed).c_str(), detail::gbStr(g.vramTotal).c_str());
                r.detail = b;
                r.expectedEffect = "Avoids VRAM-related stutter.";
                push(std::move(r));
            }
        }
        auto bg = backgroundApps([](const AppGroup& g) { return g.gpuOk ? g.gpuPct : 0.0; }, pol.bgGpuFlagPct);
        if (!bg.empty() && in.mode != TaskMode::Balanced) {
            std::sort(bg.begin(), bg.end(), [](const AppGroup* a, const AppGroup* c) { return a->gpuPct > c->gpuPct; });
            if (bg.size() > 3) bg.resize(3);
            std::string names;
            for (auto* g : bg) { snprintf(b, sizeof b, "%s (%.0f%%)", detail::display(g->name).c_str(), g->gpuPct); names += (names.empty() ? "" : ", ") + std::string(b); }
            Recommendation r;
            r.id = "gpu.background";
            r.severity = Severity::Advice;
            r.title = "Optional apps are using the GPU in the background";
            r.detail = "GPU share used by optional apps: " + names + ". Browsers and overlays with hardware acceleration are common causes.";
            r.expectedEffect = "Frees some GPU time for your main task.";
            r.risk = Risk::Low;
            r.permission = "You close the apps yourself (QUADREST does not close anything)";
            push(std::move(r));
        }
    }

    // ---- storage ----
    if (in.tp && in.tp->diskOk) {
        const double latWarn = std::max(pol.diskLatencyWarnMs * in.diskLatencyScale, in.diskLatencyMinMs);
        const bool lat = in.tp->diskLatencyMs >= latWarn && in.tp->diskActivePct >= 60.0;
        if (lat) {
            Recommendation r;
            r.id = "disk.latency.high";
            r.severity = Severity::Advice;
            r.title = "Disk is busy and slow to respond";
            snprintf(b, sizeof b, "The disk is %.0f%% active with %.0f ms average latency.", in.tp->diskActivePct, in.tp->diskLatencyMs);
            r.detail = b;
            if (in.groups) {
                const AppGroup* top = nullptr;
                for (const auto& g : *in.groups)
                    if (!g.info.excluded && (!top || g.ioBps > top->ioBps)) top = &g;
                if (top && top->ioBps >= 5.0 * 1048576.0) {
                    snprintf(b, sizeof b, " Most I/O comes from '%s' (%.0f MB/s of read+write activity).", top->name.c_str(), top->ioBps / 1048576.0);
                    r.detail += b;
                    if (top->info.isProtected) r.detail += " It is a protected system/security component - leave it alone; it normally finishes by itself.";
                }
            }
            r.expectedEffect = "Informational.";
            push(std::move(r));
        }
    }
    if (in.tp) {
        if (in.tp->driveOk && (in.tp->minFreePct < 10.0 || in.tp->minFreeBytes < (15ull << 30))) {
            Recommendation r;
            r.id = "disk.free.low";
            r.severity = in.tp->minFreePct < 5.0 ? Severity::Warning : Severity::Advice;
            r.title = "A drive is running low on free space";
            snprintf(b, sizeof b, "The fullest drive has %.0f%% (%s) free. Windows needs free space for updates and the pagefile. QUADREST never deletes files.", in.tp->minFreePct, detail::gbStr(in.tp->minFreeBytes).c_str());
            r.detail = b;
            r.expectedEffect = "Avoids slowdowns and failed updates.";
            r.permission = "You decide what to remove; QUADREST deletes nothing";
            push(std::move(r));
        }
    }

    // ---- mode suggestion ----
    if (in.detectionEnabled && in.detection && in.stableSuggestion != in.mode && in.detection->confidence >= 0.5 && in.stableSuggestion != TaskMode::Balanced) {
        Recommendation r;
        r.id = "mode.suggest";
        r.severity = Severity::Info;
        r.title = std::string("Task Detection suggests ") + modeName(in.stableSuggestion) + " mode";
        for (auto& x : in.detection->reasons) { if (!r.detail.empty()) r.detail += " "; r.detail += x.text; }
        r.expectedEffect = "Findings and advice will be tuned to this task. Nothing changes on your system.";
        push(std::move(r));
    }

    std::stable_sort(out.begin(), out.end(), [](const Recommendation& a, const Recommendation& c) { return (int)a.severity > (int)c.severity; });
    if (out.size() > 8) out.resize(8);
    return out;
}

} // namespace quadrest::intel
