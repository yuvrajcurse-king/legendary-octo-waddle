// QUADREST Phase 4 - tests for the hardware-adaptive layer (OS independent):
//   g++ -std=c++20 -Iengine tests/unit/test_adaptive.cpp -o test_adaptive && ./test_adaptive
#include "adaptive/policy.h"
#include "adaptive/session_report.h"
#include "intelligence/engine.h"
#include "scheduler/containment_planner.h"
#include "test_support.h"
#include <cmath>

using namespace quadrest;
using adapt::StorageKind;
using adapt::Tier;

static void testTiers() {
    CHECK(adapt::classifyTier(fake::pc(2, 2, 4, StorageKind::Hdd)).tier == Tier::Entry);                 // old netbook / office PC
    CHECK(adapt::classifyTier(fake::pc(2, 1, 8, StorageKind::SataSsd)).tier == Tier::Entry);             // 2 logical processors
    CHECK(adapt::classifyTier(fake::pc(8, 2, 5, StorageKind::Nvme)).tier == Tier::Entry);                // lots of CPU but 5 GB: memory is the weakest link
    CHECK(adapt::classifyTier(fake::pc(4, 2, 8, StorageKind::Hdd)).tier == Tier::Entry);                 // 8 GB on a hard disk
    CHECK(adapt::classifyTier(fake::pc(4, 2, 8, StorageKind::SataSsd)).tier == Tier::Mainstream);
    CHECK(adapt::classifyTier(fake::pc(8, 2, 16, StorageKind::Nvme)).tier == Tier::Performance);
    CHECK(adapt::classifyTier(fake::pc(24, 2, 64, StorageKind::Nvme)).tier == Tier::Workstation);
    CHECK(adapt::classifyTier(fake::pc(32, 2, 16, StorageKind::Nvme)).tier == Tier::Performance);       // 64 threads but 16 GB: not a workstation
    adapt::HardwareProfile unknown;                                                                      // detection failed completely
    CHECK(adapt::classifyTier(unknown).tier == Tier::Mainstream);
}

static void testPolicyScalesWithHardware() {
    adapt::PowerContext ac, bat; bat.onBattery = true;
    auto entry = adapt::deriveAdaptivePolicy(fake::pc(2, 2, 4, StorageKind::Hdd), ac);
    auto big = adapt::deriveAdaptivePolicy(fake::pc(24, 2, 128, StorageKind::Nvme), ac);
    CHECK(entry.pollIntervalMs == 2000 && big.pollIntervalMs == 1000);                                   // weak PC -> QUADREST is cheaper
    CHECK(entry.mem.critMb < big.mem.critMb);                                                            // thresholds scale with RAM
    CHECK(big.mem.critMb <= 2048.0 && big.mem.critMb >= 256.0 && entry.mem.critMb >= 256.0);             // ... but stay clamped
    CHECK(big.mem.critPct == 0.0);                                                                       // no "5 % of 128 GB"
    CHECK(entry.diskLatencyMinMs >= 40.0 && big.diskLatencyMinMs < 15.0);                                // HDD vs NVMe
    CHECK(entry.bgCpuScale > big.bgCpuScale);                                                            // busy background app matters more on 4 cores
    CHECK(!entry.allowAffinity && entry.backgroundLogicalBudget == 0);                                   // 4 logical processors: no affinity
    CHECK(big.allowAffinity && big.backgroundLogicalBudget >= 2 && big.backgroundLogicalBudget <= 24);
    CHECK(big.maxActions > entry.maxActions);
    auto lap = adapt::deriveAdaptivePolicy(fake::pc(8, 2, 16, StorageKind::Nvme, true), ac);
    auto lapBat = adapt::deriveAdaptivePolicy(fake::pc(8, 2, 16, StorageKind::Nvme, true), bat);
    CHECK(lap.cpuLimits.warnC > big.cpuLimits.warnC);                                                    // laptops get higher warning levels
    CHECK(lap.allowAffinity && !lapBat.allowAffinity);                                                   // battery -> no affinity
    CHECK(lapBat.pollIntervalMs >= 2000);
    adapt::PowerContext low; low.onBattery = true; low.batteryPct = 12;
    CHECK(adapt::deriveAdaptivePolicy(fake::pc(8, 2, 16, StorageKind::Nvme, true), low).pollIntervalMs == 5000);
    CHECK(!lap.rationale.empty());                                                                        // every policy explains itself
}

static void testHardwareSpecialCases() {
    adapt::PowerContext ac;
    // hybrid: 8 P-cores (2 threads) + 8 E-cores = 24 logical
    auto hy = fake::pc(16, 2, 32, StorageKind::Nvme, false, 8);
    CHECK(hy.hybrid() && hy.performanceLogical == 16 && hy.efficiencyLogical == 8 && hy.logicalCores == 24);
    auto hp = adapt::deriveAdaptivePolicy(hy, ac);
    CHECK(hp.preferEfficiencyCores);
    // multi-CCD AMD: 16 cores / 32 threads / 2 L3 domains
    auto amd = fake::pc(16, 2, 32, StorageKind::Nvme, false, 0, 2); amd.cpuVendor = adapt::CpuVendor::Amd;
    CHECK(amd.l3Domains == 2);
    auto ap = adapt::deriveAdaptivePolicy(amd, ac);
    CHECK(ap.respectCacheDomains && ap.cpuLimits.warnC >= 80);
    // > 64 logical processors: processor groups -> affinity off
    adapt::HardwareProfile big; adapt::applyTopology(big, fake::topo(48, 2)); big.ramBytes = 256ull << 30; big.windowsBuild = 22631;
    CHECK(big.logicalCores == 96 && big.processorGroups == 2);
    auto bp = adapt::deriveAdaptivePolicy(big, ac);
    CHECK(!bp.allowAffinity && bp.allowPriority);
    // VM: monitoring only
    auto vm = fake::pc(4, 2, 16, StorageKind::SataSsd); vm.virtualMachine = true;
    auto vp = adapt::deriveAdaptivePolicy(vm, ac);
    CHECK(vp.monitorOnly && !vp.allowPriority && !vp.allowEcoQos && !vp.allowAffinity && vp.maxActions == 0);
    // old Windows 10: no EcoQoS
    auto old = fake::pc(4, 2, 8, StorageKind::SataSsd); old.windowsBuild = 14393;
    CHECK(!adapt::deriveAdaptivePolicy(old, ac).allowEcoQos);
    // topology unknown (API failed): nothing guessed
    adapt::HardwareProfile none; none.logicalCores = 8; none.ramBytes = 16ull << 30; none.windowsBuild = 19045;
    CHECK(!adapt::deriveAdaptivePolicy(none, ac).allowAffinity);
}

static bool hasQuirk(const std::vector<adapt::Quirk>& q, const char* id) { for (auto& x : q) if (x.id == id) return true; return false; }
static void testQuirksAndCapabilities() {
    adapt::PowerContext ac, bat; bat.onBattery = true;
    auto hy = fake::pc(16, 2, 32, StorageKind::Nvme, true, 8);
    CHECK(hasQuirk(adapt::evaluateQuirks(hy, ac), "hybrid.win11"));
    hy.windowsBuild = 19045;
    CHECK(hasQuirk(adapt::evaluateQuirks(hy, ac), "hybrid.win10"));
    CHECK(hasQuirk(adapt::evaluateQuirks(hy, bat), "battery") && !hasQuirk(adapt::evaluateQuirks(hy, ac), "battery"));
    CHECK(hasQuirk(adapt::evaluateQuirks(fake::pc(2, 2, 4, StorageKind::Hdd), ac), "low_ram"));
    CHECK(hasQuirk(adapt::evaluateQuirks(fake::pc(2, 2, 4, StorageKind::Hdd), ac), "hdd_system"));
    CHECK(hasQuirk(adapt::evaluateQuirks(fake::pc(8, 2, 16, StorageKind::Nvme), ac), "ssd_system"));
    auto h = fake::pc(8, 2, 16, StorageKind::Nvme);
    h.tel.cpuTemp = false;
    auto caps = adapt::evaluateCapabilities(h, adapt::deriveAdaptivePolicy(h, ac));
    auto find = [&](const char* id) -> const adapt::Capability* { for (auto& c : caps) if (c.id == id) return &c; return nullptr; };
    CHECK(find("cpu.temp") && find("cpu.temp")->status == adapt::CapStatus::Unavailable && !find("cpu.temp")->reason.empty());
    CHECK(find("opt.rollback") && find("opt.rollback")->status == adapt::CapStatus::Full);
    CHECK(find("opt.affinity") && find("opt.affinity")->status == adapt::CapStatus::Limited);     // plain core subset: nothing hybrid / cache to exploit
    auto cw = adapt::evaluateCapabilities(fake::pc(16, 2, 32, StorageKind::Nvme, false, 8), adapt::deriveAdaptivePolicy(fake::pc(16, 2, 32, StorageKind::Nvme, false, 8), ac));
    for (auto& c : cw) if (c.id == "opt.affinity") CHECK(c.status == adapt::CapStatus::Full);
    // every unavailable/limited capability explains why
    for (auto& c : caps) if (c.status != adapt::CapStatus::Full) CHECK(!c.reason.empty());
}

static void testCohortAnonymous() {
    auto h = fake::pc(8, 2, 16, StorageKind::Nvme);
    h.cpuName = "Intel(R) Core(TM) i7-12700H"; h.gpus.push_back({adapt::GpuVendor::Nvidia, "NVIDIA GeForce RTX 3060", false, 6ull << 30, true});
    const std::string k = adapt::cohortKey(h);
    CHECK(k.find("i7") == std::string::npos && k.find("RTX") == std::string::npos && k.find("12700") == std::string::npos);
    CHECK(k.find("NVIDIA-dgpu") != std::string::npos && k.find("9-16") != std::string::npos);
}

// ---- adaptive thresholds really reach the Phase 3 analyzers ----
static intel::TelemetryPoint memPoint(double t, double totalGb, double availGb) {
    intel::TelemetryPoint p; p.t = t; p.ramTotal = (uint64_t)(totalGb * 1073741824.0); p.ramAvail = (uint64_t)(availGb * 1073741824.0);
    p.commitUsed = 1ull << 30; p.commitLimit = 64ull << 30; p.perCore.assign(8, 5); return p;
}
static void testAdaptiveMemoryThresholds() {
    adapt::PowerContext ac;
    // 128 GB machine with 7 GB free: the old "5 % = critical" rule (6.4 GB) says moderate/limited; adaptive says fine-ish (>= 6 % absolute floor clamp 2 GB)
    intel::MemoryPressureAnalyzer legacy, adaptive;
    auto pol = adapt::deriveAdaptivePolicy(fake::pc(24, 2, 128, StorageKind::Nvme), ac);
    adaptive.setThresholds(pol.mem);
    auto L = legacy.update(memPoint(1, 128, 7)), A = adaptive.update(memPoint(1, 128, 7));
    CHECK(L.level == intel::PressureLevel::Moderate);          // legacy percent rule: 5.5 % free counts as "low"
    CHECK(A.level == intel::PressureLevel::Low && A.score < L.score);   // adaptive: 7 GB free of 128 GB is merely "limited" (<8 GB), not a problem
    // 4 GB machine with 0.6 GB free: critical under both, but adaptive does not wait for 512 MB
    intel::MemoryPressureAnalyzer small;
    small.setThresholds(adapt::deriveAdaptivePolicy(fake::pc(2, 2, 4, StorageKind::Hdd), ac).mem);
    auto S = small.update(memPoint(1, 4, 0.6));
    CHECK(S.score >= 28);
    // defaults reproduce Phase 3
    intel::MemoryThresholds d;
    CHECK(d.critPct == 5.0 && d.critMb == 512.0 && d.lowPct == 10.0 && d.lowMb == 1024.0 && d.limitedPct == 20.0);
}

// ---- containment planner ----
static intel::ProcessInfo pr(uint32_t pid, const char* n, double cpu, uint64_t ws = 200ull << 20, bool fg = false, uint64_t created = 1000) {
    intel::ProcessInfo p; p.pid = pid; p.name = n; p.cpuPct = cpu; p.workingSet = ws; p.foreground = fg; p.created = created + pid; return p;
}
static opt::PlanResult plan(const intel::CpuTopology& tp, const adapt::HardwareProfile& hw, std::vector<intel::ProcessInfo> procs, intel::TaskMode m, double meanLoad, bool battery = false) {
    adapt::PowerContext pw; pw.onBattery = battery;
    static adapt::AdaptivePolicy pol; pol = adapt::deriveAdaptivePolicy(hw, pw);
    static intel::LoadAssessment la; la = {}; la.valid = true; la.meanPct = meanLoad; la.pattern = meanLoad >= 85 ? intel::LoadPattern::Saturated : intel::LoadPattern::Balanced;
    static std::vector<intel::ProcessInfo> keep; keep = std::move(procs);
    static intel::CpuTopology tcopy; tcopy = tp;
    static intel::UserLists lists; lists = {};
    opt::PlanInput in; in.mode = m; in.procs = &keep; in.topo = &tcopy; in.policy = &pol; in.load = &la; in.lists = &lists; in.selfPid = 4242;
    return opt::planContainment(in);
}
static unsigned count(const opt::PlanResult& r, opt::ActionKind k) { unsigned n = 0; for (auto& a : r.actions) if (a.kind == k) ++n; return n; }

static void testPlanner() {
    const auto hw = fake::pc(8, 2, 16, StorageKind::Nvme);
    const auto tp = fake::topo(8, 2);
    std::vector<intel::ProcessInfo> procs = {pr(100, "cs2.exe", 30, 4ull << 30, true), pr(200, "chrome.exe", 9), pr(201, "chrome.exe", 4), pr(300, "discord.exe", 1),
                                              pr(400, "msmpeng.exe", 25), pr(500, "easyanticheat.exe", 6), pr(600, "svchost.exe", 20), pr(4242, "quadrest.exe", 3), pr(700, "mystery.exe", 20)};
    // Balanced mode: nothing is ever changed
    CHECK(plan(tp, hw, procs, intel::TaskMode::Balanced, 90).actions.empty());
    auto r = plan(tp, hw, procs, intel::TaskMode::Gaming, 90);
    CHECK(!r.actions.empty());
    for (auto& a : r.actions) {
        CHECK(a.exe == "chrome.exe" || a.exe == "discord.exe");   // busy optional background app + the idle one that still holds memory (v0.5.1)
        CHECK(a.pid != 100 && a.pid != 400 && a.pid != 500 && a.pid != 600 && a.pid != 4242 && a.pid != 700);
        CHECK(a.reversible && !a.description.empty() && !a.expectedEffect.empty());
    }
    CHECK(count(r, opt::ActionKind::LowerPriority) == 3 && count(r, opt::ActionKind::EcoQos) == 3);     // both chrome processes + idle discord
    for (auto& a : r.actions) if (a.exe == "discord.exe") CHECK(a.kind != opt::ActionKind::RestrictAffinity);   // idle apps are never confined to cores
    CHECK(r.antiCheatActive);
    CHECK(count(r, opt::ActionKind::RestrictAffinity) == 0);                                            // anti-cheat running: no affinity at all
    // no anti-cheat, contended CPU -> affinity with a valid mask
    procs.erase(std::remove_if(procs.begin(), procs.end(), [](auto& p) { return p.name == "easyanticheat.exe"; }), procs.end());
    r = plan(tp, hw, procs, intel::TaskMode::Gaming, 90);
    CHECK(count(r, opt::ActionKind::RestrictAffinity) == 2);
    for (auto& a : r.actions) if (a.kind == opt::ActionKind::RestrictAffinity) {
        CHECK(a.value != 0 && __builtin_popcountll(a.value) <= 8);                                       // at most half of 16 logical processors
        CHECK(a.risk == intel::Risk::Medium);
    }
    // not contended -> no affinity (could only slow things down)
    CHECK(count(plan(tp, hw, procs, intel::TaskMode::Gaming, 30), opt::ActionKind::RestrictAffinity) == 0);
    // battery -> no affinity
    CHECK(count(plan(tp, hw, procs, intel::TaskMode::Gaming, 90, true), opt::ActionKind::RestrictAffinity) == 0);
    // a foreground browser is never touched; an IDE in Coding mode is part of the task
    std::vector<intel::ProcessInfo> p2 = {pr(10, "chrome.exe", 20, 1ull << 30, true), pr(11, "studio64.exe", 30), pr(12, "onedrive.exe", 12)};
    r = plan(tp, hw, p2, intel::TaskMode::Coding, 70);
    for (auto& a : r.actions) CHECK(a.exe == "onedrive.exe");
    // monitor-only PC (VM) -> nothing
    auto vm = hw; vm.virtualMachine = true;
    auto rv = plan(tp, hw.virtualMachine ? hw : vm, procs, intel::TaskMode::Gaming, 90);
    CHECK(rv.actions.empty() && !rv.notes.empty());
    // entry PC (4 logical): priority + EcoQoS only
    auto small = fake::pc(2, 2, 8, StorageKind::SataSsd);
    r = plan(fake::topo(2, 2), small, procs, intel::TaskMode::Gaming, 95);
    CHECK(count(r, opt::ActionKind::RestrictAffinity) == 0 && count(r, opt::ActionKind::LowerPriority) > 0);
    // action cap
    std::vector<intel::ProcessInfo> many;
    for (uint32_t i = 0; i < 60; ++i) many.push_back(pr(1000 + i, "chrome.exe", 1));
    r = plan(tp, hw, many, intel::TaskMode::Gaming, 90);
    CHECK(r.actions.size() <= adapt::deriveAdaptivePolicy(hw, {}).maxActions);
}

static void testBackgroundMask() {
    adapt::PowerContext ac;
    auto count = [](uint64_t m) { return __builtin_popcountll(m); };
    // plain 8C/16T: whole physical cores from the end, <= 1/4 budget rounded to whole cores
    { auto hw = fake::pc(8, 2, 16, StorageKind::Nvme); auto p = adapt::deriveAdaptivePolicy(hw, ac); auto m = opt::computeBackgroundMask(fake::topo(8, 2), p);
      CHECK(m.ok && m.logicalCount == 4 && (m.mask & 0xFF) == 0 && (m.mask >> 12) == 0xF);               // logical 12..15 = physical 6,7 (both threads)
      CHECK(count(m.mask) <= 8); }
    // hybrid 8P(2T)+8E: efficiency cores
    { auto hw = fake::pc(16, 2, 32, StorageKind::Nvme, false, 8); auto p = adapt::deriveAdaptivePolicy(hw, ac); auto t = fake::topo(16, 2, 8);
      auto m = opt::computeBackgroundMask(t, p);
      CHECK(m.ok && m.how.find("efficiency") != std::string::npos);
      for (size_t i = 0; i < t.logical.size(); ++i) if ((m.mask >> i) & 1) CHECK(t.logical[i].efficiencyClass == 0); }
    // dual CCD: last cache domain
    { auto hw = fake::pc(16, 2, 32, StorageKind::Nvme, false, 0, 2); auto p = adapt::deriveAdaptivePolicy(hw, ac); auto t = fake::topo(16, 2, 0, 2);
      auto m = opt::computeBackgroundMask(t, p);
      CHECK(m.ok && m.how.find("cache") != std::string::npos);
      for (size_t i = 0; i < t.logical.size(); ++i) if ((m.mask >> i) & 1) CHECK(t.logical[i].l3 == 1); }
    // too few cores / multi-group / unknown topology -> not ok
    { auto hw = fake::pc(2, 2, 16, StorageKind::Nvme); auto p = adapt::deriveAdaptivePolicy(hw, ac); CHECK(!opt::computeBackgroundMask(fake::topo(2, 2), p).ok); }
    { adapt::AdaptivePolicy p; p.allowAffinity = true; p.backgroundLogicalBudget = 8; CHECK(!opt::computeBackgroundMask(fake::topo(48, 2), p).ok); CHECK(!opt::computeBackgroundMask(intel::CpuTopology{}, p).ok); }
}

// ---- honest before/after measurement ----
static intel::TelemetryPoint tpoint(double t, double cpu, double availMb, double lat) {
    intel::TelemetryPoint p; p.t = t; p.cpuTotal = cpu; p.ramTotal = 16ull << 30; p.ramAvail = (uint64_t)(availMb * 1048576.0);
    p.diskOk = true; p.diskLatencyMs = lat; p.perCore.assign(4, cpu); return p;
}
static void testSessionReport() {
    intel::MemoryAssessment mem; mem.valid = true; mem.score = 30;
    // noisy but unchanged -> "no measurable change"
    { adapt::SessionRecorder rec; double t = 0;
      for (int i = 0; i < 30; ++i) rec.feed(tpoint(t++, 40 + ((i * 7) % 11) - 5, 6000 + ((i * 13) % 9) * 40, 5 + (i % 3)), mem);
      rec.begin(t);
      for (int i = 0; i < 40; ++i) rec.feed(tpoint(t++, 40 + ((i * 5) % 11) - 5, 6000 + ((i * 11) % 9) * 40, 5 + (i % 3)), mem);
      auto s = rec.finish(t, {}, {}, "user");
      CHECK(s.beforeEnough && s.afterEnough);
      for (auto& m : s.metrics) if (m.available) CHECK(m.verdict == adapt::Verdict::NoChange); }
    // clear improvement in available memory and latency; cpu "changed" (neutral)
    { adapt::SessionRecorder rec; double t = 0;
      for (int i = 0; i < 30; ++i) rec.feed(tpoint(t++, 60 + (i % 3), 3000 + (i % 4) * 20, 20 + (i % 3)), mem);
      rec.begin(t);
      for (int i = 0; i < 40; ++i) rec.feed(tpoint(t++, 45 + (i % 3), 4500 + (i % 4) * 20, 10 + (i % 3)), mem);
      auto s = rec.finish(t, {}, {}, "user");
      for (auto& m : s.metrics) {
          if (m.id == "ram_available") CHECK(m.verdict == adapt::Verdict::Better);
          if (m.id == "disk_latency") CHECK(m.verdict == adapt::Verdict::Better);
          if (m.id == "cpu_total") CHECK(m.verdict == adapt::Verdict::Changed);
      } }
    // too little data -> insufficient, never a verdict
    { adapt::SessionRecorder rec; rec.feed(tpoint(0, 50, 5000, 5), mem); rec.begin(1); rec.feed(tpoint(20, 10, 9000, 1), mem);
      auto s = rec.finish(21, {}, {}, "user");
      CHECK(!s.beforeEnough && !s.afterEnough);
      for (auto& m : s.metrics) CHECK(m.verdict == adapt::Verdict::Insufficient || !m.available); }
    // a metric that got worse is reported as worse
    { adapt::SessionRecorder rec; double t = 0;
      for (int i = 0; i < 30; ++i) rec.feed(tpoint(t++, 40, 8000 + (i % 3) * 10, 5), mem);
      rec.begin(t);
      for (int i = 0; i < 40; ++i) rec.feed(tpoint(t++, 40, 6000 + (i % 3) * 10, 5), mem);
      auto s = rec.finish(t, {}, {}, "user");
      for (auto& m : s.metrics) if (m.id == "ram_available") CHECK(m.verdict == adapt::Verdict::Worse); }
    // export contains no program names / model names
    { adapt::SessionSummary s; s.applied = 3; s.skipCodes = {"protected", "not_default"}; s.endReason = "user";
      std::string j = adapt::sessionToJson(s, "Mainstream", "Intel|9-16|12-23|NVIDIA-dgpu|NVMe SSD|Desktop", "0.4.0");
      CHECK(j.find(".exe") == std::string::npos && j.find("quadrest.optsession/1") != std::string::npos); }
}

int main() {
    testTiers();
    testPolicyScalesWithHardware();
    testHardwareSpecialCases();
    testQuirksAndCapabilities();
    testCohortAnonymous();
    testAdaptiveMemoryThresholds();
    testPlanner();
    testBackgroundMask();
    testSessionReport();
    std::printf("%s: %d checks, %d failed\n", g_fail ? "FAILED" : "OK", g_run, g_fail);
    return g_fail ? 1 : 0;
}
