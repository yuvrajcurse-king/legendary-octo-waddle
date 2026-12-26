// QUADREST Phase 4 - tests for the Safety Manager, the undo journal and the optimization controller (OS independent, fake backend):
//   g++ -std=c++20 -Iengine tests/unit/test_optimizer.cpp -o test_optimizer && ./test_optimizer
#include "optimizer/controller.h"
#include "test_support.h"
#include <map>
#include <set>

using namespace quadrest;
using namespace quadrest::opt;

struct FakeBackend : IProcessBackend {
    std::map<uint32_t, ProcState> procs;
    std::set<uint32_t> deny, failSet, ignoreSet;     // deny -> AccessDenied; failSet -> Failed; ignoreSet -> pretends success but changes nothing
    std::set<uint32_t> failRevert;
    int calls = 0;
    void add(uint32_t pid, uint64_t created = 0) {
        ProcState s; s.alive = true; s.created = created ? created : 1000 + pid; s.priorityClass = kPrioNormal; s.affinityMask = s.systemMask = 0xFFFF; procs[pid] = s;
    }
    BackendStatus query(uint32_t pid, ProcState& out) override { auto it = procs.find(pid); if (it == procs.end()) { out = {}; return BackendStatus::Gone; } out = it->second; return BackendStatus::Ok; }
    BackendStatus pre(uint32_t pid, uint64_t created, bool revert) {
        ++calls;
        auto it = procs.find(pid);
        if (it == procs.end() || it->second.created != created) return BackendStatus::Gone;
        if (revert) { if (failRevert.count(pid)) return BackendStatus::Failed; }
        else { if (deny.count(pid)) return BackendStatus::AccessDenied; if (failSet.count(pid)) return BackendStatus::Failed; }
        return BackendStatus::Ok;
    }
    BackendStatus setPriority(uint32_t pid, uint64_t c, uint32_t cls) override { bool rev = cls == kPrioNormal; auto s = pre(pid, c, rev); if (s != BackendStatus::Ok) return s; if (!ignoreSet.count(pid) || rev) procs[pid].priorityClass = cls; return s; }
    BackendStatus setAffinity(uint32_t pid, uint64_t c, uint64_t m) override { bool rev = m == procs.count(pid) ? procs[pid].systemMask : false; auto s = pre(pid, c, rev); if (s != BackendStatus::Ok) return s; if (!ignoreSet.count(pid) || rev) procs[pid].affinityMask = m; return s; }
    BackendStatus setEcoQos(uint32_t pid, uint64_t c, bool on) override { auto s = pre(pid, c, false); if (s != BackendStatus::Ok) return s; if (!ignoreSet.count(pid)) { procs[pid].ecoQosControlled = true; procs[pid].ecoQosOn = on; } return s; }
    std::set<uint32_t> failTrim;
    BackendStatus trimSystemCache(uint64_t& b, uint64_t& a) override { b = 1000; a = 400; return BackendStatus::Ok; }
    BackendStatus trimWorkingSet(uint32_t pid, uint64_t c) override { auto s = pre(pid, c, false); if (s != BackendStatus::Ok) return s; if (failTrim.count(pid)) return BackendStatus::Failed; procs[pid].workingSet /= 10; return s; }
    BackendStatus resetEcoQos(uint32_t pid, uint64_t c) override { auto s = pre(pid, c, true); if (s != BackendStatus::Ok) return s; procs[pid].ecoQosControlled = false; procs[pid].ecoQosOn = false; return s; }
};

static PlannedAction act(const FakeBackend& be, uint32_t pid, const char* exe, ActionKind k, uint64_t value = 0) {
    PlannedAction a; a.pid = pid; a.exe = exe; a.kind = k; a.value = value; a.created = be.procs.count(pid) ? be.procs.at(pid).created : 1;
    a.description = "d"; a.expectedEffect = "e"; return a;
}
static SafetyContext okCtx() { SafetyContext c; c.consentGiven = true; c.maxActions = 16; c.selfPid = 4242; return c; }

struct Rig {
    FakeBackend be; MemoryJournalStore js; AuditLog audit; double now = 100;
    std::unique_ptr<OptimizationController> c;
    Rig() { rebuild(); }
    void rebuild() { c = std::make_unique<OptimizationController>(be, js, audit, [this] { return now; }); }
};

static void testSafetyManager() {
    FakeBackend be; be.add(200);
    auto ctx = okCtx();
    CHECK(SafetyManager::validate(act(be, 200, "chrome.exe", ActionKind::LowerPriority), ctx).ok);
    auto noConsent = ctx; noConsent.consentGiven = false;
    CHECK(!SafetyManager::validate(act(be, 200, "chrome.exe", ActionKind::LowerPriority), noConsent).ok);
    for (const char* bad : {"svchost.exe", "explorer.exe", "msmpeng.exe", "easyanticheat.exe", "vgc.exe", "lsass.exe", "dwm.exe", "quadrest.exe", "cs2.exe", "csrss.exe"})
        CHECK(!SafetyManager::validate(act(be, 200, bad, ActionKind::LowerPriority), ctx).ok);                  // defence in depth: the planner is not trusted
    CHECK(!SafetyManager::validate(act(be, 4, "chrome.exe", ActionKind::LowerPriority), ctx).ok);              // pid 0..4
    CHECK(!SafetyManager::validate(act(be, 4242, "chrome.exe", ActionKind::LowerPriority), ctx).ok);           // itself
    CHECK(!SafetyManager::validate(act(be, 200, "chrome.exe", ActionKind::RestrictAffinity, 0), ctx).ok);      // empty mask
    auto ex = ctx; ex.lists.excluded.insert("chrome.exe");
    CHECK(!SafetyManager::validate(act(be, 200, "chrome.exe", ActionKind::LowerPriority), ex).ok);
    auto ac = ctx; ac.antiCheatActive = true;
    CHECK(!SafetyManager::validate(act(be, 200, "chrome.exe", ActionKind::RestrictAffinity, 0xF0), ac).ok);
    CHECK(SafetyManager::validate(act(be, 200, "chrome.exe", ActionKind::LowerPriority), ac).ok);
    auto mo = ctx; mo.monitorOnly = true; CHECK(!SafetyManager::validate(act(be, 200, "chrome.exe", ActionKind::LowerPriority), mo).ok);
    auto full = ctx; full.alreadyApplied = full.maxActions; CHECK(!SafetyManager::validate(act(be, 200, "chrome.exe", ActionKind::LowerPriority), full).ok);
    auto nr = act(be, 200, "chrome.exe", ActionKind::LowerPriority); nr.reversible = false; CHECK(!SafetyManager::validate(nr, ctx).ok);
    auto off = ctx; off.allowEcoQos = false; CHECK(!SafetyManager::validate(act(be, 200, "chrome.exe", ActionKind::EcoQos), off).ok);
}

static void testJournalFormat() {
    std::vector<UndoRecord> v(2);
    v[0].pid = 200; v[0].created = 123456789012345ull; v[0].kind = ActionKind::RestrictAffinity; v[0].original = 0xFFFF; v[0].applied = 0xF000; v[0].t = 12.5; v[0].exe = "chrome.exe";
    v[1].pid = 300; v[1].created = 5; v[1].kind = ActionKind::EcoQos; v[1].original = 0; v[1].applied = 1; v[1].exe = "evil\tname\n.exe";
    auto p = parseJournal(serializeJournal(v));
    CHECK(p.headerOk && p.records.size() == 2 && p.malformed == 0);
    CHECK(p.records[0].created == 123456789012345ull && p.records[0].original == 0xFFFF && p.records[0].kind == ActionKind::RestrictAffinity && p.records[0].exe == "chrome.exe");
    CHECK(p.records[1].exe.find('\t') == std::string::npos && p.records[1].exe.find('\n') == std::string::npos);
    // garbage is survived, never trusted
    auto g = parseJournal("QUADREST-UNDO 1\n200\t1\t0\t1\t2\t0.0\tok.exe\nnot a record\n2\t1\t0\t1\t2\t0.0\tpid2.exe\n77\t1\t9\t1\t2\t0.0\tbadkind.exe\n");
    CHECK(g.records.size() == 1 && g.malformed == 3);
    CHECK(parseJournal("random file").records.empty() && parseJournal("").records.empty());
    CHECK(serializeJournal({}).empty());
    // file-backed store: save / load / atomic replace / clear
    { auto path = std::filesystem::temp_directory_path() / "quadrest_test_undo.journal"; std::filesystem::remove(path);
      FileJournalStore fs(path); std::string out;
      CHECK(!fs.load(out));
      CHECK(fs.save(serializeJournal(v)) && fs.load(out) && parseJournal(out).records.size() == 2);
      v.pop_back(); CHECK(fs.save(serializeJournal(v)) && fs.load(out) && parseJournal(out).records.size() == 1);
      CHECK(fs.save("") && !fs.load(out) && !std::filesystem::exists(path)); }
}

static void testApplyAndRestore() {
    Rig r; r.be.add(200); r.be.add(201);
    std::vector<PlannedAction> a = {act(r.be, 200, "chrome.exe", ActionKind::LowerPriority), act(r.be, 200, "chrome.exe", ActionKind::EcoQos), act(r.be, 201, "chrome.exe", ActionKind::RestrictAffinity, 0xF000)};
    auto rep = r.c->apply(a, okCtx());
    CHECK(rep.applied == 3 && rep.skipped == 0 && rep.failed == 0);
    CHECK(r.be.procs[200].priorityClass == kPrioBelowNormal && r.be.procs[200].ecoQosOn && r.be.procs[201].affinityMask == 0xF000);
    CHECK(r.c->activeCount() == 3 && r.c->sessionActive());
    CHECK(!r.js.data_.empty() && parseJournal(r.js.data_).records.size() == 3);                              // persisted
    auto rr = r.c->restoreAll("user");
    CHECK(rr.restored == 3 && rr.failed == 0);
    CHECK(r.be.procs[200].priorityClass == kPrioNormal && !r.be.procs[200].ecoQosControlled && r.be.procs[201].affinityMask == 0xFFFF);
    CHECK(r.c->activeCount() == 0 && !r.js.has_);                                                           // journal removed after a clean restore
}

static void testNoConsentAndUnselected() {
    Rig r; r.be.add(200);
    auto c = okCtx(); c.consentGiven = false;
    auto rep = r.c->apply({act(r.be, 200, "chrome.exe", ActionKind::LowerPriority)}, c);
    CHECK(rep.applied == 0 && rep.skipped == 1 && r.be.calls == 0 && r.be.procs[200].priorityClass == kPrioNormal && !r.js.has_);
    auto a = act(r.be, 200, "chrome.exe", ActionKind::LowerPriority); a.selected = false;
    rep = r.c->apply({a}, okCtx());
    CHECK(rep.applied == 0 && rep.skipped == 0 && r.be.calls == 0);                                         // unticked rows are simply not part of the session
}

static void testRespectsUserSettings() {
    Rig r; r.be.add(200); r.be.add(201); r.be.add(202);
    r.be.procs[200].priorityClass = kPrioHigh;              // the app/user chose high priority on purpose
    r.be.procs[201].affinityMask = 0x00FF;                  // affinity set on purpose
    r.be.procs[202].ecoQosControlled = true;                // efficiency setting set on purpose
    auto rep = r.c->apply({act(r.be, 200, "chrome.exe", ActionKind::LowerPriority), act(r.be, 201, "chrome.exe", ActionKind::RestrictAffinity, 0xF000), act(r.be, 202, "chrome.exe", ActionKind::EcoQos)}, okCtx());
    CHECK(rep.applied == 0 && rep.skipped == 3);
    CHECK(r.be.procs[200].priorityClass == kPrioHigh && r.be.procs[201].affinityMask == 0x00FF);
    CHECK(rep.skipCodes.size() == 1 && rep.skipCodes[0] == "not_default");
}

static void testPidReuse() {
    Rig r; r.be.add(200);
    auto a = act(r.be, 200, "chrome.exe", ActionKind::LowerPriority);
    r.be.procs[200].created = 9999;                         // chrome exited, an unrelated program got pid 200
    auto rep = r.c->apply({a}, okCtx());
    CHECK(rep.applied == 0 && rep.skipCodes.size() == 1 && rep.skipCodes[0] == "identity" && r.be.procs[200].priorityClass == kPrioNormal);
    // pid reused AFTER we changed something: restore must not touch the new program
    Rig q; q.be.add(300);
    q.c->apply({act(q.be, 300, "chrome.exe", ActionKind::LowerPriority)}, okCtx());
    q.be.procs[300].created = 424242; q.be.procs[300].priorityClass = kPrioNormal;
    int before = q.be.calls;
    auto rr = q.c->restoreAll("user");
    CHECK(rr.gone == 1 && rr.restored == 0 && q.be.calls == before);                                          // no write call at all
}

static void testBackendRefusals() {
    Rig r; r.be.add(200); r.be.add(201); r.be.add(202);
    r.be.deny.insert(200); r.be.failSet.insert(201);
    auto rep = r.c->apply({act(r.be, 200, "chrome.exe", ActionKind::LowerPriority), act(r.be, 201, "chrome.exe", ActionKind::LowerPriority)}, okCtx());
    CHECK(rep.applied == 0 && rep.skipped == 1 && rep.failed == 1);
    CHECK(r.c->activeCount() == 0 && !r.js.has_);                                                           // journal records of failed changes are removed
    CHECK(!r.c->safeMode());                                                                                // one failure is not yet safe mode
    (void)r.be.procs[202];
}

static void testReadBackAndSafeMode() {
    Rig r; for (uint32_t p = 200; p < 206; ++p) r.be.add(p);
    for (uint32_t p = 200; p < 203; ++p) r.be.ignoreSet.insert(p);        // backend claims success but nothing changes
    std::vector<PlannedAction> a;
    for (uint32_t p = 200; p < 206; ++p) a.push_back(act(r.be, p, "chrome.exe", ActionKind::LowerPriority));
    auto rep = r.c->apply(a, okCtx());
    CHECK(rep.failed == 3 && r.c->safeMode());
    CHECK(rep.applied == 0);                                              // after the third failure safe mode stops everything, including the healthy ones
    CHECK(rep.skipped == 3);
    for (uint32_t p = 200; p < 206; ++p) CHECK(r.be.procs[p].priorityClass == kPrioNormal);
    // safe mode blocks new work until the user resets it
    auto rep2 = r.c->apply({act(r.be, 203, "chrome.exe", ActionKind::LowerPriority)}, okCtx());
    CHECK(rep2.applied == 0 && rep2.skipCodes.size() == 1 && rep2.skipCodes[0] == "safe_mode");
    r.be.ignoreSet.clear(); r.c->resetSafeMode();
    CHECK(r.c->apply({act(r.be, 203, "chrome.exe", ActionKind::LowerPriority)}, okCtx()).applied == 1);
}

static void testJournalFailureBlocksChange() {
    Rig r; r.be.add(200);
    r.js.failSave = true;
    auto rep = r.c->apply({act(r.be, 200, "chrome.exe", ActionKind::LowerPriority)}, okCtx());
    CHECK(rep.applied == 0 && rep.skipCodes.size() == 1 && rep.skipCodes[0] == "journal" && r.be.procs[200].priorityClass == kPrioNormal);   // no rollback guarantee -> no change
}

static void testCrashRecovery() {
    Rig r; r.be.add(200); r.be.add(201);
    r.c->apply({act(r.be, 200, "chrome.exe", ActionKind::LowerPriority), act(r.be, 201, "chrome.exe", ActionKind::RestrictAffinity, 0xF000)}, okCtx());
    CHECK(r.be.procs[200].priorityClass == kPrioBelowNormal);
    // "crash": the controller object is destroyed without restoring; the journal survives, a new controller starts
    r.rebuild();
    CHECK(r.c->activeCount() == 0);
    auto rr = r.c->recoverFromJournal();
    CHECK(rr.restored == 2 && r.be.procs[200].priorityClass == kPrioNormal && r.be.procs[201].affinityMask == 0xFFFF && !r.js.has_);
    // recovery with a program that exited and a corrupt line
    Rig q; q.be.add(300);
    q.js.save("QUADREST-UNDO 1\n300\t1300\t0\t32\t16384\t1.0\tchrome.exe\n999\t1\t0\t32\t16384\t1.0\tgone.exe\ngarbage\n");
    auto r2 = q.c->recoverFromJournal();
    CHECK(r2.restored == 1 && r2.gone == 1 && !q.js.has_);
    // nothing to recover
    Rig n; CHECK(n.c->recoverFromJournal().restored == 0);
}

static void testRestoreFailureKeepsJournalAndTripsSafeMode() {
    Rig r; r.be.add(200);
    r.c->apply({act(r.be, 200, "chrome.exe", ActionKind::LowerPriority)}, okCtx());
    r.be.failRevert.insert(200);
    auto rr = r.c->restoreAll("user");
    CHECK(rr.failed == 1 && r.c->safeMode() && r.js.has_ && r.c->activeCount() == 1);                       // stays journaled: the next start retries
    r.be.failRevert.clear();
    rr = r.c->restoreAll("retry");
    CHECK(rr.restored == 1 && r.be.procs[200].priorityClass == kPrioNormal && !r.js.has_);
}

static void testTickForegroundHandoffExitAndExpiry() {
    Rig r; r.be.add(200); r.be.add(201); r.be.add(202);
    r.c->setMaxSessionMinutes(60);
    r.c->apply({act(r.be, 200, "chrome.exe", ActionKind::LowerPriority), act(r.be, 201, "discord.exe", ActionKind::LowerPriority), act(r.be, 202, "onedrive.exe", ActionKind::LowerPriority)}, okCtx());
    CHECK(r.c->activeCount() == 3);
    // the user alt-tabs to chrome -> released immediately, others untouched
    r.now += 10;
    CHECK(r.c->tick({200}) == 1);
    CHECK(r.be.procs[200].priorityClass == kPrioNormal && r.be.procs[201].priorityClass == kPrioBelowNormal && r.c->activeCount() == 2);
    // discord exits -> forgotten without any write
    r.be.procs.erase(201);
    int calls = r.be.calls;
    r.now += 10;
    CHECK(r.c->tick({}) == 1 && r.be.calls == calls && r.c->activeCount() == 1);
    // session time limit -> everything restored by itself
    r.now += 3600;
    CHECK(r.c->tick({}) == 1);
    CHECK(r.be.procs[202].priorityClass == kPrioNormal && r.c->activeCount() == 0 && !r.c->sessionActive() && !r.js.has_);
}

static void testLimitPerPolicy() {
    Rig r; std::vector<PlannedAction> a;
    for (uint32_t p = 200; p < 210; ++p) { r.be.add(p); a.push_back(act(r.be, p, "chrome.exe", ActionKind::LowerPriority)); }
    auto c = okCtx(); c.maxActions = 4;
    auto rep = r.c->apply(a, c);
    CHECK(rep.applied == 4 && rep.skipped == 6 && r.c->activeCount() == 4);
}

int main() {
    testSafetyManager();
    testJournalFormat();
    testApplyAndRestore();
    testNoConsentAndUnselected();
    testRespectsUserSettings();
    testPidReuse();
    testBackendRefusals();
    testReadBackAndSafeMode();
    testJournalFailureBlocksChange();
    testCrashRecovery();
    testRestoreFailureKeepsJournalAndTripsSafeMode();
    testTickForegroundHandoffExitAndExpiry();
    testLimitPerPolicy();
    std::printf("%s: %d checks, %d failed\n", g_fail ? "FAILED" : "OK", g_run, g_fail);
    return g_fail ? 1 : 0;
}
