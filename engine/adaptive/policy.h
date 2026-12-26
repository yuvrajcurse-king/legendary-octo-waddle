#pragma once
// QUADREST Phase 4 - hardware-adaptive policy. One function (deriveAdaptivePolicy) turns "what PC is this and how is it being
// used right now" into every tunable of the engine: polling cost, memory / thermal / disk thresholds and how far active
// optimization may go. Every value comes with a plain-language reason (policy.rationale) so the user can see WHY.
//
// Design rules (the product principles, in code):
//  * Weaker PC  -> QUADREST itself gets cheaper (slower polling) and memory advice gets earlier.
//  * Bigger PC  -> percentages are replaced by absolute floors (5 % of 128 GB is not "critical").
//  * Unknown    -> the conservative default; unsupported things are switched off, never guessed.
//  * Nothing here ever loosens a safety rule; the fleet policy can only restrict further (saas/fleet_policy.h).
#include "adaptive/hardware_profile.h"
#include "intelligence/memory_pressure.h"
#include "intelligence/thermal.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace quadrest::adapt {

enum class Tier { Entry, Mainstream, Performance, Workstation };
inline const char* tierName(Tier t) { switch (t) { case Tier::Entry: return "Entry"; case Tier::Mainstream: return "Mainstream"; case Tier::Performance: return "Performance"; default: return "Workstation"; } }

struct TierResult { Tier tier = Tier::Mainstream; std::vector<std::string> reasons; };

// The tier is decided by the WEAKEST important resource (a 32-core CPU with 4 GB RAM is still an entry-level experience).
inline TierResult classifyTier(const HardwareProfile& h) {
    TierResult r;
    const unsigned n = h.logicalCores;
    const int cpuB = n == 0 ? 1 : n <= 4 ? 0 : n <= 8 ? 1 : n <= 16 ? 2 : 3;
    const double g = h.ramGb();
    const int ramB = g <= 0 ? 1 : g < 6 ? 0 : g < 12 ? 1 : g < 24 ? 2 : g < 48 ? 3 : 4;
    char b[160];
    snprintf(b, sizeof b, "%u logical processors, %.0f GB RAM, system drive: %s.", n, g, storageKindName(h.systemStorage));
    r.reasons.push_back(b);
    if (cpuB == 0 || ramB == 0 || (ramB == 1 && h.systemStorage == StorageKind::Hdd)) {
        r.tier = Tier::Entry;
        r.reasons.push_back(cpuB == 0 ? "4 or fewer logical processors: every background cycle counts." : ramB == 0 ? "Under 6 GB of RAM: memory is the bottleneck." : "8 GB RAM on a hard disk: paging is expensive here.");
    } else if (cpuB == 3 && ramB >= 3) {
        r.tier = Tier::Workstation;
        r.reasons.push_back("More than 16 logical processors and 24+ GB RAM.");
    } else if (cpuB >= 2 && ramB >= 2) {
        r.tier = Tier::Performance;
        r.reasons.push_back("9+ logical processors and 12+ GB RAM.");
    } else {
        r.tier = Tier::Mainstream;
        r.reasons.push_back("Typical everyday configuration.");
    }
    return r;
}

// ---- hardware quirks: known situations where the generic approach needs a different rule ----
enum class QuirkSeverity { Info, Caution };
struct Quirk { std::string id; QuirkSeverity severity = QuirkSeverity::Info; std::string note; };

inline std::vector<Quirk> evaluateQuirks(const HardwareProfile& h, const PowerContext& p) {
    std::vector<Quirk> q;
    auto add = [&](const char* id, QuirkSeverity s, const char* note) { q.push_back({id, s, note}); };
    if (h.virtualMachine) add("vm", QuirkSeverity::Caution, "Running inside a virtual machine: the host decides where threads run, so QUADREST stays monitoring-only.");
    if (h.hybrid() && h.isWindows11()) add("hybrid.win11", QuirkSeverity::Info, "Hybrid CPU on Windows 11: Windows' own Thread Director places threads on P/E cores. QUADREST never pins your foreground app; it only keeps optional background apps on efficiency cores.");
    if (h.hybrid() && !h.isWindows11()) add("hybrid.win10", QuirkSeverity::Caution, "Hybrid CPU on Windows 10: its scheduler is not hybrid-aware. QUADREST can keep optional background apps on the efficiency cores; Windows 11 handles this better natively.");
    if (h.l3Domains > 1 && !h.hybrid()) add("multi_cache", QuirkSeverity::Info, "Several L3 cache domains (e.g. multi-CCD Ryzen): threads of one app run best inside one domain, so background work is confined to the last domain and the first stays free.");
    if (h.processorGroups > 1) add("multi_group", QuirkSeverity::Caution, "More than 64 logical processors (several processor groups): CPU affinity control is not offered because the classic Windows API only reaches group 0.");
    if (h.logicalCores > 0 && h.logicalCores <= 2) add("tiny_cpu", QuirkSeverity::Caution, "Only 1-2 logical processors: there is no spare core to move work to, so CPU affinity control is off; priority hints and memory advice still apply.");
    if (h.ramBytes > 0 && h.ramGb() < 6) add("low_ram", QuirkSeverity::Caution, "Under 6 GB RAM: memory advice triggers earlier and QUADREST polls less often to stay light. Keep the Windows pagefile on 'system managed'.");
    if (h.systemStorage == StorageKind::Hdd) add("hdd_system", QuirkSeverity::Info, "Windows is on a hard disk: high disk latency is normal under load, so the latency warning threshold is raised. QUADREST never defragments or touches storage settings.");
    if (h.systemStorage == StorageKind::Nvme || h.systemStorage == StorageKind::SataSsd) add("ssd_system", QuirkSeverity::Info, "Windows is on an SSD: QUADREST never defragments it and leaves TRIM and Windows storage maintenance alone.");
    if (h.form == FormFactor::Laptop || h.batteryPresent) {
        if (p.onBattery) add("battery", QuirkSeverity::Info, "Running on battery: polling is slower and CPU affinity control is off; efficiency-mode hints for background apps stay available.");
        if (h.hybridGraphics()) add("hybrid_graphics", QuirkSeverity::Info, "Integrated + dedicated GPU: each is monitored separately, and temperature limits are set per GPU type.");
    }
    if (h.cpuVendor == CpuVendor::Arm || h.arm64) add("arm", QuirkSeverity::Caution, "Arm processor: vendor temperature sources are limited; emulated x64 apps may report odd CPU figures.");
    if (!h.supportsEcoQos() && h.windowsBuild != 0) add("no_ecoqos", QuirkSeverity::Info, "This Windows version is older than 10 1709: efficiency mode (EcoQoS) is not available; priority hints still are.");
    for (auto& g : h.gpus)
        if (g.vendor == GpuVendor::Intel && !g.tempTelemetry) { add("intel_gpu_temp", QuirkSeverity::Info, "Intel graphics: temperature and power need the optional LibreHardwareMonitor source; load and memory come from Windows counters."); break; }
    if (!h.tel.cpuTemp) add("no_cpu_temp", QuirkSeverity::Info, "No CPU temperature source: thermal analysis is skipped instead of guessed. Start LibreHardwareMonitor (as administrator) to enable it.");
    return q;
}

// ---- the adaptive policy itself ----
struct AdaptivePolicy {
    Tier tier = Tier::Mainstream;
    bool monitorOnly = false;                 // active optimization disabled completely (VM, fleet policy, safe mode)
    std::string monitorOnlyReason;
    // polling
    unsigned pollIntervalMs = 1000;
    unsigned processIntervalMs = 2000;
    // thresholds fed into the Phase 3 analyzers
    intel::MemoryThresholds mem;
    intel::ThermalLimits cpuLimits{40, 75, 85}, gpuLimits{40, 78, 88};
    double diskLatencyScale = 1.0, diskLatencyMinMs = 0.0;
    double bgCpuScale = 1.0;
    // what active optimization may do
    bool allowPriority = true, allowEcoQos = true, allowAffinity = true;
    bool allowCacheTrim = false;              // free the Windows file cache (needs administrator rights)
    bool allowMemoryTrim = true;              // free the idle memory of optional background apps (one-shot, nothing to undo)
    unsigned trimMinMb = 64;                  // a background process must hold at least this much RAM to be worth trimming
    unsigned backgroundLogicalBudget = 0;     // logical processors optional background apps may be confined to (0 = affinity not used)
    bool preferEfficiencyCores = false, respectCacheDomains = false;
    unsigned maxActions = 16;
    unsigned sessionMaxMinutes = 240;         // an optimization session always ends and restores itself
    bool managedByFleet = false;
    std::vector<std::string> rationale;       // "why these values" (shown in the UI)
    std::vector<Quirk> quirks;
};

inline AdaptivePolicy deriveAdaptivePolicy(const HardwareProfile& h, const PowerContext& pw) {
    AdaptivePolicy p;
    const TierResult tr = classifyTier(h);
    p.tier = tr.tier;
    p.quirks = evaluateQuirks(h, pw);
    char b[240];
    auto why = [&](const char* s) { p.rationale.push_back(s); };
    snprintf(b, sizeof b, "Tier: %s - %s", tierName(p.tier), tr.reasons.front().c_str());
    p.rationale.push_back(b);

    // ---- polling: QUADREST must be lightest where the PC is weakest or the battery is low ----
    switch (p.tier) {
        case Tier::Entry: p.pollIntervalMs = 2000; p.processIntervalMs = 4000; why("Polling every 2 s (process scan every 4 s): the PC is entry-level, so QUADREST keeps its own cost minimal."); break;
        case Tier::Mainstream: p.pollIntervalMs = 1000; p.processIntervalMs = 2000; why("Polling every 1 s (process scan every 2 s)."); break;
        default: p.pollIntervalMs = 1000; p.processIntervalMs = 2000; why("Polling every 1 s (process scan every 2 s): plenty of headroom."); break;
    }
    if (pw.onBattery) {
        p.pollIntervalMs = std::max(p.pollIntervalMs, 2000u);
        p.processIntervalMs = std::max(p.processIntervalMs, 4000u);
        why("On battery: polling slowed to save power.");
    }
    if (pw.onBattery && ((pw.batteryPct >= 0 && pw.batteryPct <= 20) || pw.batterySaver)) {
        p.pollIntervalMs = 5000; p.processIntervalMs = 8000;
        why("Battery saver / battery at or below 20 %: polling every 5 s.");
    }

    // ---- memory thresholds scale with the installed RAM ----
    if (h.ramBytes > 0) {
        const double totalMb = (double)h.ramBytes / 1048576.0;
        const bool smallRam = h.ramGb() <= 8.0;      // small machines: react earlier, every hundred MB matters
        const double crit = std::clamp((smallRam ? 0.08 : 0.06) * totalMb, 256.0, 2048.0);
        const double low = std::clamp((smallRam ? 0.16 : 0.12) * totalMb, 512.0, 4096.0);
        const double lim = std::clamp((smallRam ? 0.25 : 0.20) * totalMb, 1024.0, 8192.0);
        p.mem = {0.0, std::floor(crit), 0.0, std::floor(low), 0.0, std::floor(lim)};
        snprintf(b, sizeof b, "Memory thresholds from %.0f GB RAM: limited below %.1f GB free, low below %.1f GB, critical below %.1f GB (absolute values, not percentages).",
                 h.ramGb(), lim / 1024.0, low / 1024.0, crit / 1024.0);
        p.rationale.push_back(b);
    } else {
        why("RAM size unknown: default memory thresholds.");
    }

    // ---- thermal limits: generic by form factor / vendor (NOT the chip's real throttle point) ----
    p.cpuLimits = {40, 75, 85};
    p.gpuLimits = {40, 78, 88};
    if (h.form == FormFactor::Laptop || h.batteryPresent) {
        p.cpuLimits = {45, 82, 92}; p.gpuLimits = {45, 82, 90};
        why("Laptop: thermal warning levels raised (thin chassis run hot by design). Generic defaults, not your chip's real limit.");
    } else if (h.cpuVendor == CpuVendor::Amd) {
        p.cpuLimits = {40, 80, 90};
        why("AMD desktop CPU: boost behaviour tolerates higher temperatures, so warning levels are raised. Generic default.");
    } else {
        why("Desktop: standard thermal warning levels (75 / 85 C CPU, 78 / 88 C GPU). Generic defaults, not your chip's real limit.");
    }

    // ---- disk latency by system storage ----
    switch (h.systemStorage) {
        case StorageKind::Hdd: p.diskLatencyScale = 2.0; p.diskLatencyMinMs = 40.0; why("Hard disk: latency warning raised (>= 40 ms) because seeks are slow by nature."); break;
        case StorageKind::Nvme: p.diskLatencyScale = 0.6; p.diskLatencyMinMs = 8.0; why("NVMe SSD: latency warning lowered (>= 8 ms) because delays are noticeable on fast storage."); break;
        case StorageKind::SataSsd: p.diskLatencyScale = 1.0; p.diskLatencyMinMs = 15.0; why("SATA SSD: standard latency warning (>= 15 ms)."); break;
        default: p.diskLatencyScale = 1.0; p.diskLatencyMinMs = 20.0; why("System drive type unknown: standard latency warning (>= 20 ms)."); break;
    }
    // weaker PCs flag busy background apps earlier, stronger ones later (a browser using 6 % of 2 cores hurts; of 24 cores it does not)
    p.bgCpuScale = h.logicalCores == 0 ? 1.0 : std::clamp(8.0 / (double)h.logicalCores, 0.5, 2.0);
    snprintf(b, sizeof b, "Background-app CPU threshold x%.2f (a busy background app matters more on fewer cores).", p.bgCpuScale);
    p.rationale.push_back(b);

    // ---- what active optimization may do on THIS pc ----
    if (h.virtualMachine) { p.monitorOnly = true; p.monitorOnlyReason = "Virtual machine: the host schedules threads."; }
    if (p.monitorOnly) {
        p.allowPriority = p.allowEcoQos = p.allowAffinity = p.allowMemoryTrim = p.allowCacheTrim = false;
        p.maxActions = 0;
        p.rationale.push_back("Active optimization OFF: " + p.monitorOnlyReason);
    } else {
        p.allowPriority = true;
        p.allowMemoryTrim = true;
        p.allowCacheTrim = h.elevated;
        p.trimMinMb = p.tier == Tier::Entry ? 32u : p.tier == Tier::Mainstream ? 64u : p.tier == Tier::Performance ? 96u : 150u;
        snprintf(b, sizeof b, "RAM relief: only background apps holding at least %u MB are trimmed, and only when memory pressure is really Moderate or worse.", p.trimMinMb);
        p.rationale.push_back(b);
        p.allowEcoQos = h.supportsEcoQos();
        p.allowAffinity = h.topologyKnown && h.logicalCores >= 6 && h.processorGroups == 1 && !pw.onBattery;
        p.maxActions = p.tier == Tier::Entry ? 8u : p.tier == Tier::Mainstream ? 16u : p.tier == Tier::Performance ? 24u : 32u;
        if (!p.allowEcoQos) why("Efficiency mode (EcoQoS) unavailable on this Windows version.");
        if (!p.allowAffinity) {
            const char* r = !h.topologyKnown ? "CPU topology unknown" : h.logicalCores < 6 ? "fewer than 6 logical processors" : h.processorGroups > 1 ? "more than 64 logical processors" : "running on battery";
            p.rationale.push_back(std::string("CPU affinity control OFF: ") + r + ".");
        } else {
            const unsigned n = h.logicalCores;
            unsigned budget = std::max(2u, n / 4);
            const unsigned tpc = h.physicalCores ? std::max(1u, n / h.physicalCores) : 1u;   // threads per core: keep whole physical cores
            budget = ((budget + tpc - 1) / tpc) * tpc;
            if (h.hybrid()) { p.preferEfficiencyCores = true; budget = std::max(budget, std::min(h.efficiencyLogical, n / 2)); }
            if (h.l3Domains > 1) p.respectCacheDomains = true;
            p.backgroundLogicalBudget = std::min(budget, n / 2);
            snprintf(b, sizeof b, "Optional background apps may be confined to at most %u of %u logical processors; your foreground app is never restricted.",
                     p.backgroundLogicalBudget, n);
            std::string s = b;
            if (p.preferEfficiencyCores) s += " Efficiency cores are preferred (hybrid CPU).";
            if (p.respectCacheDomains) s += " The first L3 cache domain stays free for the foreground app.";
            p.rationale.push_back(s);
        }
        snprintf(b, sizeof b, "At most %u simultaneous changes; the session restores everything by itself after %u minutes.", p.maxActions, p.sessionMaxMinutes);
        p.rationale.push_back(b);
    }
    return p;
}

// ---- capability matrix: what works on this PC and, when something does not, why ----
enum class CapStatus { Full, Limited, Unavailable };
inline const char* capStatusName(CapStatus s) { return s == CapStatus::Full ? "Full" : s == CapStatus::Limited ? "Limited" : "Unavailable"; }
struct Capability { std::string id, name; CapStatus status = CapStatus::Unavailable; std::string reason; };

inline std::vector<Capability> evaluateCapabilities(const HardwareProfile& h, const AdaptivePolicy& p) {
    std::vector<Capability> c;
    auto add = [&](const char* id, const char* name, CapStatus s, std::string why) { c.push_back({id, name, s, std::move(why)}); };
    add("cpu.load", "CPU load + per-core", CapStatus::Full, "Windows performance counters.");
    add("cpu.topology", "CPU topology (cores / SMT / hybrid / cache)", h.topologyKnown ? CapStatus::Full : CapStatus::Unavailable, h.topologyKnown ? "Windows topology API." : "Windows did not return topology data.");
    add("cpu.temp", "CPU temperature", h.tel.cpuTemp ? CapStatus::Full : CapStatus::Unavailable, h.tel.cpuTemp ? "A sensor is delivering data." : "No sensor exposed. Start LibreHardwareMonitor as administrator.");
    unsigned gt = 0;
    for (auto& g : h.gpus) gt += g.tempTelemetry ? 1 : 0;
    add("gpu.util", "GPU load + memory", h.tel.gpuUtil ? CapStatus::Full : CapStatus::Unavailable, h.tel.gpuUtil ? "Windows GPU counters (WDDM 2.x)." : "No WDDM 2.x GPU counters.");
    add("gpu.temp", "GPU temperature / power", gt == 0 ? CapStatus::Unavailable : gt < h.gpus.size() ? CapStatus::Limited : CapStatus::Full,
        gt == 0 ? "No vendor source for the installed GPU(s)." : gt < h.gpus.size() ? "Only some GPUs report temperature." : "Vendor source active for every GPU.");
    add("storage.latency", "Disk latency", h.tel.diskLatency ? CapStatus::Full : CapStatus::Unavailable, h.tel.diskLatency ? "PhysicalDisk counters." : "Disk counters not available.");
    add("mem.pressure", "Memory pressure analysis", h.ramBytes ? CapStatus::Full : CapStatus::Limited, "Available / commit / pagefile / hard-fault signals.");
    add("opt.priority", "Lower priority of optional background apps", p.allowPriority ? CapStatus::Full : CapStatus::Unavailable, p.allowPriority ? "Standard Windows priority class; reversible." : (p.monitorOnly ? p.monitorOnlyReason : "Disabled."));
    add("opt.memtrim", "Free idle memory of background apps", p.allowMemoryTrim ? CapStatus::Full : CapStatus::Unavailable, p.allowMemoryTrim ? "Windows working-set trim; nothing is closed, pages return on demand." : (p.monitorOnly ? p.monitorOnlyReason : "Disabled."));
    add("opt.cachetrim", "Free Windows file cache", p.allowCacheTrim ? CapStatus::Full : CapStatus::Unavailable, p.allowCacheTrim ? "SetSystemFileCacheSize; Windows refills the cache on demand." : (p.monitorOnly ? p.monitorOnlyReason : "Needs QUADREST to run as administrator."));
    add("opt.ecoqos", "Efficiency mode (EcoQoS) for background apps", p.allowEcoQos ? CapStatus::Full : CapStatus::Unavailable, p.allowEcoQos ? "Windows process power throttling; reversible." : (p.monitorOnly ? p.monitorOnlyReason : "Needs Windows 10 1709 or newer."));
    std::string aff;
    CapStatus as = CapStatus::Unavailable;
    if (p.allowAffinity) {
        as = (h.hybrid() || h.l3Domains > 1) ? CapStatus::Full : CapStatus::Limited;
        aff = h.hybrid() ? "Hybrid-aware: background apps go to efficiency cores." : h.l3Domains > 1 ? "Cache-domain aware." : "Plain core subset (no hybrid / cache information to exploit).";
    } else {
        aff = p.monitorOnly ? p.monitorOnlyReason : !h.topologyKnown ? "CPU topology unknown." : h.logicalCores < 6 ? "Fewer than 6 logical processors." : h.processorGroups > 1 ? "More than 64 logical processors." : "Disabled (battery).";
    }
    add("opt.affinity", "Confine background apps to a core subset", as, aff);
    add("opt.rollback", "Rollback + crash recovery", CapStatus::Full, "Every change is journaled before it is made and undone on stop, expiry, crash or next start.");
    add("report.session", "Before/after session report", CapStatus::Full, "Measured on this PC; differences inside the noise are reported as 'no measurable change'.");
    return c;
}

} // namespace quadrest::adapt
