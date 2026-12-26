// QUADREST 0.5.1 - tests for "RAM relief + idle background reduction" (OS independent, fake backend):
//   g++ -std=c++20 -Iengine -Itests/unit tests/unit/test_relief.cpp -o test_relief && ./test_relief
#include "adaptive/policy.h"
#include "adaptive/session_report.h"
#include "optimizer/controller.h"
#include "saas/fleet_policy.h"
#include "scheduler/containment_planner.h"
#include "test_support.h"
#include <map>
#include <set>

using namespace quadrest;
using adapt::StorageKind;
using opt::ActionKind;

static constexpr uint64_t MB = 1ull << 20;

static intel::ProcessInfo pr(uint32_t pid, const char* n, double cpu, uint64_t ws, bool fg = false) {
    intel::ProcessInfo p; p.pid = pid; p.name = n; p.cpuPct = cpu; p.workingSet = ws; p.foreground = fg; p.created = 5000 + pid; return p;
}
static intel::MemoryAssessment mem(intel::PressureLevel l) { intel::MemoryAssessment m; m.valid = true; m.level = l; return m; }

struct Rig {
    adapt::HardwareProfile hw = fake::pc(8, 2, 16, StorageKind::Nvme);          // Performance tier -> trimMinMb = 96
    intel::CpuTopology tp = fake::topo(8, 2);
    adapt::AdaptivePolicy pol;
    intel::UserLists lists;
    intel::MemoryAssessment m;
    std::vector<intel::ProcessInfo> procs;
    Rig() { pol = adapt::deriveAdaptivePolicy(hw, {}); }
    opt::PlanResult plan(intel::TaskMode mode, bool useMem = true, bool trimOnly = false) {
        opt::PlanInput in; in.mode = mode; in.procs = &procs; in.topo = &tp; in.policy = &pol; in.lists = &lists; in.selfPid = 4242;
        in.mem = useMem ? &m : nullptr; in.trimOnly = trimOnly;
        return opt::planContainment(in);
    }
};
static unsigned count(const opt::PlanResult& r, ActionKind k) { unsigned n = 0; for (auto& a : r.actions) if (a.kind == k) ++n; return n; }

static void testPolicy() {
    Rig r;
    CHECK(r.pol.allowMemoryTrim && r.pol.trimMinMb == 96);
    CHECK(adapt::deriveAdaptivePolicy(fake::pc(2, 2, 4, StorageKind::Hdd), {}).trimMinMb == 32);        // weak PC trims smaller programs too
    CHECK(adapt::deriveAdaptivePolicy(fake::pc(24, 2, 128, StorageKind::Nvme), {}).trimMinMb == 150);
    auto vm = r.hw; vm.virtualMachine = true;
    CHECK(!adapt::deriveAdaptivePolicy(vm, {}).allowMemoryTrim);                                       // monitor-only PC
    saas::FleetPolicy f; f.present = true; f.allowMemoryTrim = false;
    auto p = r.pol; saas::applyFleetPolicy(p, f); CHECK(!p.allowMemoryTrim);                           // a fleet can only restrict
    saas::FleetPolicy f2; f2.present = true; f2.monitorOnly = true;
    p = r.pol; saas::applyFleetPolicy(p, f2); CHECK(!p.allowMemoryTrim);
    bool cap = false; for (auto& c : adapt::evaluateCapabilities(r.hw, r.pol)) if (c.id == "opt.memtrim") cap = c.status == adapt::CapStatus::Full;
    CHECK(cap);
}

static void testPlannerTrim() {
    Rig r;
    r.m = mem(intel::PressureLevel::Moderate);
    r.procs = {pr(100, "cs2.exe", 30, 4096 * MB), pr(200, "chrome.exe", 0.2, 800 * MB), pr(201, "chrome.exe", 0.1, 300 * MB), pr(202, "chrome.exe", 0.1, 50 * MB),
               pr(300, "discord.exe", 0.3, 400 * MB), pr(400, "msmpeng.exe", 0.2, 900 * MB), pr(500, "easyanticheat.exe", 0.1, 500 * MB), pr(600, "svchost.exe", 0.2, 500 * MB),
               pr(4242, "quadrest.exe", 0.5, 300 * MB), pr(700, "mystery.exe", 0.2, 700 * MB), pr(800, "spotify.exe", 0.4, 600 * MB, true), pr(900, "msedge.exe", 12, 900 * MB)};
    auto res = r.plan(intel::TaskMode::Gaming);
    std::set<uint32_t> trimmed;
    uint64_t sum = 0;
    for (auto& a : res.actions) if (a.kind == ActionKind::TrimMemory) {
        trimmed.insert(a.pid); sum += a.sizeBytes;
        CHECK(a.reversible && !a.description.empty() && !a.expectedEffect.empty() && a.risk == intel::Risk::Low);
    }
    CHECK(trimmed == (std::set<uint32_t>{200, 201, 300}));          // idle, optional, >= 96 MB. chrome 202 (50 MB) is too small
    CHECK(sum == 1500 * MB && res.trimBytes == sum);
    // never: game, anti-cheat, system / security, QUADREST itself, unknown programs, the foreground app, busy apps
    for (uint32_t bad : {100u, 400u, 500u, 600u, 4242u, 700u, 800u, 202u, 900u}) CHECK(!trimmed.count(bad));
    // biggest first
    uint64_t prev = ~0ull; bool sorted = true;
    for (auto& a : res.actions) if (a.kind == ActionKind::TrimMemory) { if (a.sizeBytes > prev) sorted = false; prev = a.sizeBytes; }
    CHECK(sorted);
    // the busy msedge is still reduced (priority / efficiency mode), just not trimmed
    CHECK(count(res, ActionKind::LowerPriority) >= 1);

    // "if needed": no pressure -> no trim, with an explanation
    r.m = mem(intel::PressureLevel::Low);
    auto low = r.plan(intel::TaskMode::Gaming);
    CHECK(count(low, ActionKind::TrimMemory) == 0);
    bool noted = false; for (auto& n : low.notes) if (n.find("Memory pressure is Low") != std::string::npos) noted = true;
    CHECK(noted);
    for (auto lvl : {intel::PressureLevel::Moderate, intel::PressureLevel::High, intel::PressureLevel::Critical}) { r.m = mem(lvl); CHECK(count(r.plan(intel::TaskMode::Gaming), ActionKind::TrimMemory) == 3); }
    r.m = mem(intel::PressureLevel::Unknown); r.m.valid = false;
    CHECK(count(r.plan(intel::TaskMode::Gaming), ActionKind::TrimMemory) == 0);          // no data -> no guess
    r.m = mem(intel::PressureLevel::High);
    CHECK(count(r.plan(intel::TaskMode::Gaming, false), ActionKind::TrimMemory) == 0);   // callers that pass no memory data behave as before

    // Balanced never changes anything; policy / fleet switch it off
    CHECK(r.plan(intel::TaskMode::Balanced).actions.empty());
    r.pol.allowMemoryTrim = false;
    CHECK(count(r.plan(intel::TaskMode::Gaming), ActionKind::TrimMemory) == 0);
    r.pol.allowMemoryTrim = true;

    // trim-only plan (Auto RAM relief) contains nothing else
    auto only = r.plan(intel::TaskMode::Gaming, true, true);
    CHECK(!only.actions.empty());
    for (auto& a : only.actions) CHECK(a.kind == ActionKind::TrimMemory);

    // an IDE in Coding mode is the task itself: never reduced or trimmed; the browser is
    Rig c; c.m = mem(intel::PressureLevel::High);
    c.procs = {pr(10, "studio64.exe", 0.5, 2000 * MB), pr(11, "chrome.exe", 0.2, 500 * MB), pr(12, "devenv.exe", 0.4, 1500 * MB)};
    auto rc = c.plan(intel::TaskMode::Coding);
    for (auto& a : rc.actions) CHECK(a.exe == "chrome.exe");
    CHECK(count(rc, ActionKind::TrimMemory) == 1);

    // user exclusion
    Rig e; e.m = mem(intel::PressureLevel::High); e.lists.excluded = intel::parseExeList("chrome.exe");
    e.procs = {pr(11, "chrome.exe", 0.2, 500 * MB)};
    CHECK(e.plan(intel::TaskMode::Gaming).actions.empty());
}

static void testIdleReduction() {
    Rig r;
    r.m = mem(intel::PressureLevel::Low);
    // idle optional apps that still hold memory are reduced; tiny or lively ones are left alone; idle apps are never core-confined
    r.procs = {pr(51, "discord.exe", 0.3, 300 * MB), pr(52, "slack.exe", 0.2, 10 * MB), pr(53, "onedrive.exe", 1.2, 200 * MB), pr(54, "spotify.exe", 2.0, 200 * MB)};
    auto res = r.plan(intel::TaskMode::Gaming);
    std::set<uint32_t> reduced;
    for (auto& a : res.actions) { reduced.insert(a.pid); CHECK(a.kind != ActionKind::RestrictAffinity && a.kind != ActionKind::TrimMemory); }
    CHECK(reduced.count(51) && reduced.count(53));
    CHECK(!reduced.count(52));                                        // 10 MB: nothing worth reducing
    CHECK(!reduced.count(54));                                        // 2.0 % CPU: not idle, but below the busy threshold (2.5 %): left alone
}

// ---- fake backend with working sets ----
struct FakeBackend : opt::IProcessBackend {
    std::map<uint32_t, opt::ProcState> procs;
    std::set<uint32_t> deny, failTrim;
    int trims = 0;
    opt::BackendStatus cacheStatus = opt::BackendStatus::Ok;
    opt::BackendStatus trimSystemCache(uint64_t& b, uint64_t& a) override { b = 3000 * MB; a = cacheStatus == opt::BackendStatus::Ok ? 500 * MB : 3000 * MB; return cacheStatus; }
    void add(uint32_t pid, uint64_t ws) { opt::ProcState s; s.alive = true; s.created = 5000 + pid; s.priorityClass = opt::kPrioNormal; s.affinityMask = s.systemMask = 0xFFFF; s.workingSet = ws; procs[pid] = s; }
    opt::BackendStatus query(uint32_t pid, opt::ProcState& out) override { auto it = procs.find(pid); if (it == procs.end()) { out = {}; return opt::BackendStatus::Gone; } out = it->second; return opt::BackendStatus::Ok; }
    opt::BackendStatus setPriority(uint32_t pid, uint64_t c, uint32_t cls) override { auto it = procs.find(pid); if (it == procs.end() || it->second.created != c) return opt::BackendStatus::Gone; it->second.priorityClass = cls; return opt::BackendStatus::Ok; }
    opt::BackendStatus setAffinity(uint32_t, uint64_t, uint64_t) override { return opt::BackendStatus::Ok; }
    opt::BackendStatus setEcoQos(uint32_t, uint64_t, bool) override { return opt::BackendStatus::Ok; }
    opt::BackendStatus resetEcoQos(uint32_t, uint64_t) override { return opt::BackendStatus::Ok; }
    opt::BackendStatus trimWorkingSet(uint32_t pid, uint64_t c) override {
        auto it = procs.find(pid);
        if (it == procs.end() || it->second.created != c) return opt::BackendStatus::Gone;
        if (deny.count(pid)) return opt::BackendStatus::AccessDenied;
        if (failTrim.count(pid)) return opt::BackendStatus::Failed;
        ++trims; it->second.workingSet = it->second.workingSet / 5;      // keeps 20 %
        return opt::BackendStatus::Ok;
    }
};
static opt::PlannedAction trimAct(const FakeBackend& be, uint32_t pid, const char* exe) {
    opt::PlannedAction a; a.pid = pid; a.exe = exe; a.kind = ActionKind::TrimMemory; a.description = "d"; a.expectedEffect = "e";
    a.created = be.procs.count(pid) ? be.procs.at(pid).created : 1; return a;
}
static opt::SafetyContext ctx() { opt::SafetyContext c; c.consentGiven = true; c.maxActions = 2; c.selfPid = 4242; return c; }

static void testSafety() {
    FakeBackend be; be.add(200, 500 * MB);
    CHECK(opt::SafetyManager::validate(trimAct(be, 200, "chrome.exe"), ctx()).ok);
    auto off = ctx(); off.allowMemoryTrim = false;
    CHECK(!opt::SafetyManager::validate(trimAct(be, 200, "chrome.exe"), off).ok);
    auto fg = ctx(); fg.foregroundPids = {200};
    auto v = opt::SafetyManager::validate(trimAct(be, 200, "chrome.exe"), fg);
    CHECK(!v.ok && v.codes.front() == "foreground");
    auto noc = ctx(); noc.consentGiven = false;
    CHECK(!opt::SafetyManager::validate(trimAct(be, 200, "chrome.exe"), noc).ok);
    for (const char* bad : {"msmpeng.exe", "svchost.exe", "csrss.exe", "easyanticheat.exe", "cs2.exe", "quadrest.exe"}) CHECK(!opt::SafetyManager::validate(trimAct(be, 200, bad), ctx()).ok);   // defence in depth
    CHECK(!opt::SafetyManager::validate(trimAct(be, 4, "chrome.exe"), ctx()).ok);
    auto full = ctx(); full.alreadyApplied = full.maxActions;       // the limit is about undoable changes; a trim has nothing to undo
    CHECK(opt::SafetyManager::validate(trimAct(be, 200, "chrome.exe"), full).ok);
    auto prio = trimAct(be, 200, "chrome.exe"); prio.kind = ActionKind::LowerPriority;
    CHECK(!opt::SafetyManager::validate(prio, full).ok);            // the limit still holds for everything else
    auto ex = ctx(); ex.lists.excluded = intel::parseExeList("chrome.exe");
    CHECK(!opt::SafetyManager::validate(trimAct(be, 200, "chrome.exe"), ex).ok);
}

static void testController() {
    FakeBackend be; opt::MemoryJournalStore js; opt::AuditLog audit; double now = 10;
    opt::OptimizationController c(be, js, audit, [&] { return now; });
    be.add(200, 500 * MB); be.add(201, 300 * MB); be.add(202, 200 * MB); be.add(203, 100 * MB); be.add(204, 100 * MB);
    be.deny.insert(202); be.failTrim.insert(203);
    auto rep = c.apply({trimAct(be, 200, "chrome.exe"), trimAct(be, 201, "discord.exe"), trimAct(be, 202, "slack.exe"), trimAct(be, 203, "teams.exe")}, ctx());
    CHECK(rep.applied == 2 && rep.skipped == 2 && rep.failed == 0);
    CHECK(rep.freedBytes == (400 + 240) * MB);                         // 80 % of 500 and 300
    CHECK(be.procs[200].workingSet == 100 * MB);
    CHECK(c.activeCount() == 0 && !c.sessionActive());                 // nothing to undo, no session left behind
    CHECK(js.saves == 0 && !js.has_);                                  // never written to the undo journal
    CHECK(!c.safeMode());                                              // failed / refused trims never trip safe mode
    bool deniedCode = false, failedCode = false;
    for (auto& i : rep.items) { if (i.code == "access_denied") deniedCode = true; if (i.code == "trim_failed") failedCode = true; }
    CHECK(deniedCode && failedCode);
    // repeated trim failures still do not trip safe mode
    for (int i = 0; i < 6; ++i) c.apply({trimAct(be, 203, "teams.exe")}, ctx());
    CHECK(!c.safeMode());
    // a recycled pid is never trimmed
    auto stale = trimAct(be, 204, "chrome.exe"); stale.created = 1;
    auto r2 = c.apply({stale}, ctx());
    CHECK(r2.applied == 0 && r2.skipCodes.front() == "identity" && be.procs[204].workingSet == 100 * MB);
    // a program that came to the foreground meanwhile is not touched
    auto fg = ctx(); fg.foregroundPids = {204};
    auto r3 = c.apply({trimAct(be, 204, "chrome.exe")}, fg);
    CHECK(r3.applied == 0 && r3.skipCodes.front() == "foreground" && be.procs[204].workingSet == 100 * MB);
    // closed meanwhile
    be.procs.erase(204);
    CHECK(c.apply({trimAct(be, 204, "chrome.exe")}, ctx()).skipCodes.front() == "gone");
    // trims coexist with a normal undoable session without touching its journal records
    be.add(300, 100 * MB);
    opt::PlannedAction lp = trimAct(be, 300, "chrome.exe"); lp.kind = ActionKind::LowerPriority;
    auto r4 = c.apply({lp, trimAct(be, 300, "chrome.exe")}, ctx());
    CHECK(r4.applied == 2 && c.activeCount() == 1);
    auto rr = c.restoreAll("test");
    CHECK(rr.failed == 0 && c.activeCount() == 0);
    // a journal that somehow contains a TrimMemory record is treated as unreadable, never replayed
    auto pj = opt::parseJournal("QUADREST-UNDO 1\n200\t1\t3\t0\t1\t1.0\tchrome.exe\n");
    CHECK(pj.records.empty() && pj.malformed == 1);
}

static void testCache() {
    FakeBackend be; opt::MemoryJournalStore js; opt::AuditLog audit; double now = 5;
    opt::OptimizationController c(be, js, audit, [&] { return now; });
    CHECK(opt::SafetyManager::validateCache(ctx()).ok);
    auto off = ctx(); off.allowCacheTrim = false; CHECK(opt::SafetyManager::validateCache(off).codes.front() == "cache_off");
    auto noc = ctx(); noc.consentGiven = false; CHECK(!opt::SafetyManager::validateCache(noc).ok);
    auto mo = ctx(); mo.monitorOnly = true; CHECK(!opt::SafetyManager::validateCache(mo).ok);
    auto r = c.trimCache(ctx());
    CHECK(r.ok && r.freed() == 2500 * MB && c.activeCount() == 0 && js.saves == 0);
    be.cacheStatus = opt::BackendStatus::AccessDenied;
    auto d = c.trimCache(ctx());
    CHECK(!d.ok && d.code == "access_denied" && d.freed() == 0);
    be.cacheStatus = opt::BackendStatus::Failed;
    for (int i = 0; i < 6; ++i) c.trimCache(ctx());
    CHECK(!c.safeMode());                                              // cache failures never trip safe mode
    auto nc = ctx(); nc.consentGiven = false; CHECK(c.trimCache(nc).code == "no_consent");
    // policy: only with administrator rights; never on monitor-only PCs; fleet can only restrict
    auto hw = fake::pc(8, 2, 16, StorageKind::Nvme);
    CHECK(!adapt::deriveAdaptivePolicy(hw, {}).allowCacheTrim);
    hw.elevated = true; auto pol = adapt::deriveAdaptivePolicy(hw, {}); CHECK(pol.allowCacheTrim);
    saas::FleetPolicy f; f.present = true; f.allowMemoryTrim = false; saas::applyFleetPolicy(pol, f); CHECK(!pol.allowCacheTrim);
    hw.virtualMachine = true; CHECK(!adapt::deriveAdaptivePolicy(hw, {}).allowCacheTrim);
}

static void testSessionReport() {
    adapt::SessionRecorder rec; rec.begin(0);
    opt::ApplyReport ar; ar.applied = 3; ar.freedBytes = 640 * MB;
    for (auto k : {ActionKind::TrimMemory, ActionKind::TrimMemory, ActionKind::LowerPriority}) { opt::ItemOutcome o; o.applied = true; o.kind = k; ar.items.push_back(o); }
    auto s = rec.finish(60, ar, opt::RestoreReport{}, "test");
    CHECK(s.trim == 2 && s.prio == 1 && s.aff == 0);                   // a trim is never counted as a core restriction
    CHECK(s.freedMb > 639.9 && s.freedMb < 640.1);
    const std::string t = adapt::sessionToText(s);
    CHECK(t.find("640 MB of RAM freed") != std::string::npos);
    const std::string j = adapt::sessionToJson(s, "Performance", "cohort", "0.5.1");
    CHECK(j.find("\"memory_trim\": 2") != std::string::npos && j.find("\"ram_freed_mb\": 640") != std::string::npos);
    CHECK(j.find("chrome") == std::string::npos);                      // still no program names in the export
}

int main() {
    testPolicy();
    testPlannerTrim();
    testIdleReduction();
    testSafety();
    testController();
    testCache();
    testSessionReport();
    std::printf("%s: %d checks, %d failed\n", g_fail ? "FAILED" : "OK", g_run, g_fail);
    return g_fail ? 1 : 0;
}
