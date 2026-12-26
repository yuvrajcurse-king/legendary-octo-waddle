#pragma once
// QUADREST Phase 4 - Background Containment Planner (pure logic, no OS calls).
//
// Philosophy: Windows' scheduler stays in charge. QUADREST never pins or boosts the foreground app. When the user picks a
// task mode and approves it, QUADREST only asks OPTIONAL BACKGROUND apps (browser tabs, chat, launchers, cloud sync...) to
// stay out of the way: a lower priority class, Windows' own efficiency mode (EcoQoS) and, only when the CPU is actually
// contended, a core subset chosen from the real topology (efficiency cores on hybrid CPUs, the last cache domain on
// multi-CCD CPUs, otherwise whole physical cores at the end of the list).
#include "adaptive/policy.h"
#include "intelligence/load_distribution.h"
#include "intelligence/memory_pressure.h"
#include "intelligence/modes.h"
#include "intelligence/process_catalog.h"
#include "safety/action.h"
#include "safety/safety_manager.h"
#include <algorithm>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace quadrest::opt {

struct BackgroundMask {
    bool ok = false;
    uint64_t mask = 0;                  // affinity mask in processor group 0
    unsigned logicalCount = 0;
    std::string how;                    // plain-language description of the choice
};

// Chooses which logical processors optional background apps may use. Never returns more than half of the logical processors
// and never an empty mask, so the foreground app always keeps the majority of the CPU.
inline BackgroundMask computeBackgroundMask(const intel::CpuTopology& t, const adapt::AdaptivePolicy& p) {
    BackgroundMask r;
    const size_t n = t.logical.size();
    if (!p.allowAffinity || !t.detected || n < 6 || n > 64 || t.processorGroups() != 1 || p.backgroundLogicalBudget == 0) return r;
    const size_t cap = std::min<size_t>(p.backgroundLogicalBudget, n / 2);
    std::vector<size_t> pick;

    unsigned minClass = ~0u, maxClass = 0;
    for (auto& l : t.logical) { minClass = std::min(minClass, l.efficiencyClass); maxClass = std::max(maxClass, l.efficiencyClass); }
    if (p.preferEfficiencyCores && minClass != maxClass) {
        for (size_t i = 0; i < n; ++i) if (t.logical[i].efficiencyClass == minClass) pick.push_back(i);
        if (pick.size() >= 2) {
            if (pick.size() > cap) pick.resize(cap);
            r.how = "efficiency cores (hybrid CPU)";
        } else pick.clear();
    }
    if (pick.empty() && p.respectCacheDomains && t.l3Domains() > 1) {
        const unsigned last = t.l3Domains() - 1;
        for (size_t i = 0; i < n; ++i) if (t.logical[i].l3 == last) pick.push_back(i);
        if (pick.size() > cap) pick.resize(cap);
        if (pick.size() >= 2) r.how = "the last L3 cache domain (keeps the first domain free for the foreground app)"; else pick.clear();
    }
    if (pick.empty()) {
        // whole physical cores from the end of the list, so SMT siblings are never split between background and foreground
        std::map<unsigned, std::vector<size_t>> byPhys;
        for (size_t i = 0; i < n; ++i) byPhys[t.logical[i].physical].push_back(i);
        for (auto it = byPhys.rbegin(); it != byPhys.rend(); ++it) {
            if (pick.size() + it->second.size() > cap) break;
            pick.insert(pick.end(), it->second.begin(), it->second.end());
        }
        r.how = "the last physical cores in the list (whole cores, SMT siblings kept together)";
    }
    if (pick.empty()) return r;
    for (size_t i : pick) r.mask |= (1ull << i);
    r.logicalCount = (unsigned)pick.size();
    r.ok = r.mask != 0 && r.logicalCount <= n / 2;
    return r;
}

struct PlanInput {
    intel::TaskMode mode = intel::TaskMode::Balanced;
    const std::vector<intel::ProcessInfo>* procs = nullptr;
    const intel::UserLists* lists = nullptr;
    const intel::CpuTopology* topo = nullptr;
    const adapt::AdaptivePolicy* policy = nullptr;
    const intel::LoadAssessment* load = nullptr;
    const intel::MemoryAssessment* mem = nullptr;   // when set, idle background apps may be trimmed if memory pressure is Moderate or worse
    bool trimOnly = false;                          // plan nothing but memory trims (used by Auto RAM relief)
    uint32_t selfPid = 0;
};

struct PlanResult {
    std::vector<PlannedAction> actions;
    std::vector<std::string> notes;       // why nothing / fewer actions were planned
    bool antiCheatActive = false;
    BackgroundMask mask;
    uint64_t trimBytes = 0;               // working-set size of the programs proposed for trimming (an upper bound of what can be freed)
};

inline PlanResult planContainment(const PlanInput& in) {
    PlanResult out;
    if (!in.procs || !in.policy) { out.notes.push_back("No process data."); return out; }
    const adapt::AdaptivePolicy& pol = *in.policy;
    intel::UserLists none;
    const intel::UserLists& lists = in.lists ? *in.lists : none;
    if (pol.monitorOnly) { out.notes.push_back("Active optimization is off: " + pol.monitorOnlyReason); return out; }
    if (in.mode == intel::TaskMode::Balanced) { out.notes.push_back("Balanced mode keeps normal Windows behaviour: nothing is changed. Pick Gaming, Coding, Video Editing or Heavy Task."); return out; }

    const intel::ModePolicy& mp = intel::policyFor(in.mode);
    const std::vector<intel::AppGroup> groups = intel::groupProcesses(*in.procs, lists);
    for (auto& g : groups) if (g.info.category == intel::AppCategory::AntiCheat) out.antiCheatActive = true;

    // CPU is "contended" when it is genuinely short of cores: only then can confining background apps help the foreground
    const bool contended = in.load && in.load->valid && (in.load->meanPct >= 55.0 || in.load->highLoad > 0 || in.load->pattern == intel::LoadPattern::Saturated);
    if (pol.allowAffinity && in.topo) out.mask = computeBackgroundMask(*in.topo, pol);
    const bool useAffinity = out.mask.ok && contended && !out.antiCheatActive;
    if (pol.allowAffinity && !contended) out.notes.push_back("CPU is not contended, so no core restriction is proposed (it could only slow things down).");
    if (out.antiCheatActive) out.notes.push_back("An anti-cheat is running: CPU affinity is not proposed.");

    const double cpuMin = mp.bgCpuFlagPct * pol.bgCpuScale;
    // Optional background apps of this mode (browser tabs, chat, launchers, media, office...). Never the task itself, never the foreground.
    std::vector<const intel::AppGroup*> busy, idle;
    for (auto& g : groups) {
        if (g.info.isProtected || g.info.excluded || g.foreground) continue;
        if (!intel::isBackgroundCandidate(in.mode, g.info.category)) continue;
        if (g.info.modeHint == in.mode) continue;                          // part of the task itself (e.g. an IDE in Coding mode)
        const bool isBusy = g.cpuPct >= cpuMin || (g.gpuOk && g.gpuPct >= mp.bgGpuFlagPct);
        (isBusy ? busy : idle).push_back(&g);
    }
    std::sort(busy.begin(), busy.end(), [](const intel::AppGroup* a, const intel::AppGroup* b) { return a->cpuPct > b->cpuPct; });
    std::sort(idle.begin(), idle.end(), [](const intel::AppGroup* a, const intel::AppGroup* b) { return a->workingSet > b->workingSet; });

    // "If needed" for memory: only when Windows is really short of RAM. High RAM use alone is just cache, and trimming it would
    // only make programs slower when you come back to them.
    const bool memValid = in.mem && in.mem->valid;
    const bool memNeeded = memValid && (in.mem->level == intel::PressureLevel::Moderate || in.mem->level == intel::PressureLevel::High || in.mem->level == intel::PressureLevel::Critical);
    if (!in.trimOnly && pol.allowMemoryTrim && memValid && !memNeeded)
        out.notes.push_back(std::string("Memory pressure is ") + intel::pressureName(in.mem->level) + ", so no RAM trim is proposed (Windows keeps spare RAM as cache; trimming it would only slow programs down).");

    constexpr uint64_t kIdleMinBytes = 20ull << 20;     // an idle process smaller than this costs nothing worth reducing
    constexpr double kIdleCpuPct = 1.5;                 // "doing nothing": under this share of total CPU
    constexpr size_t kMaxTrims = 40;
    std::vector<PlannedAction> undoable, trims;
    char b[256];

    auto mk = [&](const intel::ProcessInfo& pr, const intel::AppInfo& info, ActionKind k) {
        PlannedAction a;
        a.pid = pr.pid; a.created = pr.created; a.exe = pr.name; a.category = info.category; a.kind = k;
        return a;
    };
    auto usable = [&](const intel::ProcessInfo& pr) { return !pr.foreground && pr.pid > 4 && !(in.selfPid && pr.pid == in.selfPid); };

    // ---- 1. reduce background apps (busy ones first, then idle ones that still hold memory) ----
    if (!in.trimOnly) {
        auto reduce = [&](const intel::AppGroup& g, bool onlyIfHoldsMemory) {
            for (const auto& pr : *in.procs) {
                if (pr.name != g.name || !usable(pr)) continue;
                if (onlyIfHoldsMemory && (pr.workingSet < kIdleMinBytes || pr.cpuPct >= kIdleCpuPct)) continue;
                const intel::AppInfo info = intel::classifyProcess(pr.name, lists);
                if (pol.allowPriority) {
                    PlannedAction a = mk(pr, info, ActionKind::LowerPriority);
                    a.description = "Run at 'below normal' priority instead of 'normal'.";
                    a.expectedEffect = onlyIfHoldsMemory ? "It is idle right now; if it wakes up it will not compete with your foreground app. Nothing is closed or paused."
                                                         : "Windows gives your foreground app CPU time first when both compete. The app keeps running; nothing is closed or paused.";
                    a.risk = intel::Risk::Low;
                    undoable.push_back(std::move(a));
                }
                if (pol.allowEcoQos) {
                    PlannedAction a = mk(pr, info, ActionKind::EcoQos);
                    a.description = "Ask Windows to treat it as efficiency-mode (EcoQoS) background work.";
                    a.expectedEffect = "Windows may run it at lower clock speed / on efficient cores, using less power and heat. Its work simply takes a bit longer.";
                    a.risk = intel::Risk::Low;
                    undoable.push_back(std::move(a));
                }
                if (!onlyIfHoldsMemory && useAffinity) {
                    PlannedAction a = mk(pr, info, ActionKind::RestrictAffinity);
                    a.value = out.mask.mask;
                    snprintf(b, sizeof b, "Confine it to %u of %u logical processors: %s.", out.mask.logicalCount, (unsigned)in.topo->logical.size(), out.mask.how.c_str());
                    a.description = b;
                    a.expectedEffect = "Leaves the other cores free for your foreground app while the CPU is busy. The background app may be slower. Undone automatically.";
                    a.risk = intel::Risk::Medium;
                    undoable.push_back(std::move(a));
                }
            }
        };
        for (auto* g : busy) reduce(*g, false);
        for (auto* g : idle) reduce(*g, true);
    }

    // ---- 2. free RAM held by idle background processes (only when memory pressure says it is needed) ----
    if (pol.allowMemoryTrim && memNeeded) {
        const uint64_t minBytes = (uint64_t)pol.trimMinMb << 20;
        std::vector<const intel::ProcessInfo*> pick;
        auto consider = [&](const intel::AppGroup& g) {
            if (g.cpuPct >= kIdleCpuPct * 2) return;                       // an app that is working right now would only fault the pages straight back in
            for (const auto& pr : *in.procs)
                if (pr.name == g.name && usable(pr) && pr.workingSet >= minBytes && pr.cpuPct < kIdleCpuPct) pick.push_back(&pr);
        };
        for (auto* g : idle) consider(*g);
        for (auto* g : busy) consider(*g);
        std::sort(pick.begin(), pick.end(), [](const intel::ProcessInfo* a, const intel::ProcessInfo* b2) { return a->workingSet > b2->workingSet; });
        if (pick.size() > kMaxTrims) { pick.resize(kMaxTrims); out.notes.push_back("Only the biggest idle background programs are listed for memory trimming."); }
        for (auto* pr : pick) {
            const intel::AppInfo info = intel::classifyProcess(pr->name, lists);
            PlannedAction a = mk(*pr, info, ActionKind::TrimMemory);
            a.sizeBytes = pr->workingSet;
            a.description = "Move its idle memory out of RAM now.";
            snprintf(b, sizeof b, "Holds %.0f MB and is idle. Frees RAM right away; the program keeps running, Windows loads pages back only when it needs them (it may feel a moment slower when you return to it). Nothing to undo.", (double)pr->workingSet / 1048576.0);
            a.expectedEffect = b;
            a.risk = intel::Risk::Low;
            out.trimBytes += pr->workingSet;
            trims.push_back(std::move(a));
        }
    }

    if (undoable.empty() && trims.empty()) { out.notes.push_back("No optional background app is using enough CPU, GPU or memory to be worth changing."); return out; }
    if (undoable.size() > pol.maxActions) {
        undoable.resize(pol.maxActions);
        out.notes.push_back("The list was shortened to the maximum for this PC.");
    }
    out.actions = std::move(undoable);
    for (auto& t : trims) out.actions.push_back(std::move(t));
    return out;
}

} // namespace quadrest::opt
