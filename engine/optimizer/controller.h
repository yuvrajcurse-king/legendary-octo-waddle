#pragma once
// QUADREST Phase 4 - Optimization Controller: apply, track and ROLL BACK reversible process changes.
//
// Guarantees (each one is covered by tests/unit/test_optimizer.cpp):
//  1. Nothing is applied without consent and a passing Safety Manager validation.
//  2. Write-ahead: the undo record is on disk BEFORE the change is made, so a crash can never leave an un-journaled change.
//  3. Process identity = pid + creation time; a recycled pid is never touched.
//  4. Only default-valued settings are changed (normal priority, full affinity, system-managed EcoQoS): QUADREST never
//     overrides something the user or the app set on purpose.
//  5. Every change is read back; a mismatch is reverted at once and counts toward the safe-mode governor.
//  6. A process that comes to the foreground is released immediately; a finished process is forgotten; a session ends and
//     restores everything by itself; after a crash the next start restores from the journal.
#include "optimizer/backend.h"
#include "optimizer/journal.h"
#include "safety/safety_manager.h"
#include <algorithm>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace quadrest::opt {

struct ItemOutcome { uint32_t pid = 0; ActionKind kind = ActionKind::LowerPriority; bool applied = false; std::string code, text; };

struct ApplyReport {
    unsigned applied = 0, skipped = 0, failed = 0;
    uint64_t freedBytes = 0;               // RAM released by TrimMemory actions (measured working-set drop)
    std::vector<ItemOutcome> items;
    std::vector<std::string> skipCodes;    // exportable (no names)
};
struct CacheReport { bool ok = false; std::string code, text; uint64_t before = 0, after = 0; uint64_t freed() const { return before > after ? before - after : 0; } };
struct RestoreReport { unsigned restored = 0, gone = 0, failed = 0; };

class OptimizationController {
public:
    using Clock = std::function<double()>;   // monotonic seconds
    OptimizationController(IProcessBackend& be, IJournalStore& js, AuditLog& audit, Clock clock) : be_(be), js_(js), audit_(audit), clock_(std::move(clock)) {}

    void setMaxSessionMinutes(unsigned m) { maxSessionSec_ = (double)m * 60.0; }
    bool safeMode() const { return gov_.tripped(); }
    const std::string& safeModeReason() const { return gov_.lastReason(); }
    void resetSafeMode() { gov_.reset(); audit_.add(clock_(), "safe_mode_reset", "user reset"); }
    const std::vector<UndoRecord>& active() const { return undo_; }
    size_t activeCount() const { return undo_.size(); }
    bool sessionActive() const { return sessionActive_; }
    double sessionStart() const { return sessionStart_; }

    // Call once at program start: undoes whatever a previous run left behind (crash, power loss, kill from Task Manager).
    RestoreReport recoverFromJournal() {
        RestoreReport rr;
        std::string text;
        if (!js_.load(text)) return rr;
        ParsedJournal pj = parseJournal(text);
        audit_.add(clock_(), "recovery_start", std::to_string(pj.records.size()) + " record(s), " + std::to_string(pj.malformed) + " unreadable");
        undo_ = pj.records;
        rr = revertAll("crash recovery");
        return rr;
    }

    ApplyReport apply(std::vector<PlannedAction> actions, SafetyContext ctx) {
        ApplyReport rep;
        if (!sessionActive_) { sessionActive_ = true; sessionStart_ = clock_(); }
        for (auto& a : actions) {
            if (!a.selected) continue;
            ctx.safeMode = ctx.safeMode || gov_.tripped();     // re-checked for every item: once tripped, the rest of the batch is refused
            ctx.alreadyApplied = (unsigned)undo_.size();
            ItemOutcome o; o.pid = a.pid; o.kind = a.kind;
            auto skip = [&](const char* code, const std::string& text) {
                o.code = code; o.text = text; ++rep.skipped;
                if (std::find(rep.skipCodes.begin(), rep.skipCodes.end(), code) == rep.skipCodes.end()) rep.skipCodes.push_back(code);
                audit_.add(clock_(), "skip", a.exe + " " + actionKindName(a.kind) + ": " + text);
                rep.items.push_back(o);
            };
            a.validation = SafetyManager::validate(a, ctx);
            if (!a.validation.ok) { skip(a.validation.codes.front().c_str(), a.validation.reasons.front()); continue; }

            ProcState st;
            BackendStatus bs = be_.query(a.pid, st);
            if (bs != BackendStatus::Ok || !st.alive) { skip("gone", "The program has already closed."); continue; }
            if (st.created != a.created) { skip("identity", "The process id now belongs to a different program."); continue; }

            if (a.kind == ActionKind::TrimMemory) {
                // One-shot: nothing to journal or undo (Windows pages the memory back in on demand), so a failure here is never
                // counted toward safe mode.
                bs = be_.trimWorkingSet(a.pid, a.created);
                if (bs != BackendStatus::Ok) {
                    skip(bs == BackendStatus::AccessDenied ? "access_denied" : bs == BackendStatus::Gone ? "gone" : bs == BackendStatus::Unsupported ? "unsupported" : "trim_failed",
                         bs == BackendStatus::AccessDenied ? "Windows does not allow changing this program (it belongs to another user or is protected)." : bs == BackendStatus::Gone ? "The program has already closed." : "Windows did not free this program's memory.");
                    continue;
                }
                ProcState after;
                uint64_t freed = 0;
                if (be_.query(a.pid, after) == BackendStatus::Ok && after.alive && st.workingSet > after.workingSet) freed = st.workingSet - after.workingSet;
                rep.freedBytes += freed;
                ++rep.applied; o.applied = true; o.code = "ok"; o.text = "Memory freed.";
                audit_.add(clock_(), "memory_trim", a.exe + " " + std::to_string(freed >> 20) + " MB");
                rep.items.push_back(o);
                continue;
            }

            uint64_t original = 0, target = 0;
            switch (a.kind) {
                case ActionKind::LowerPriority:
                    if (st.priorityClass != kPrioNormal) { skip("not_default", "Its priority was set on purpose; left alone."); continue; }
                    original = st.priorityClass; target = kPrioBelowNormal; break;
                case ActionKind::RestrictAffinity: {
                    if (st.affinityMask != st.systemMask) { skip("not_default", "Its CPU affinity was set on purpose; left alone."); continue; }
                    target = a.value & st.systemMask;
                    if (target == 0 || target == st.systemMask) { skip("bad_mask", "The core subset does not fit this PC."); continue; }
                    original = st.affinityMask; break;
                }
                case ActionKind::TrimMemory: break;      // handled above
                case ActionKind::EcoQos:
                    if (st.ecoQosControlled) { skip("not_default", "Its efficiency setting was set on purpose; left alone."); continue; }
                    original = 0; target = 1; break;
            }

            UndoRecord ur; ur.pid = a.pid; ur.created = a.created; ur.exe = a.exe; ur.kind = a.kind; ur.original = original; ur.applied = target; ur.t = clock_();
            undo_.push_back(ur);
            if (!persist()) {                                   // cannot guarantee rollback -> do not change anything
                undo_.pop_back();
                gov_.failure("journal write failed");
                skip("journal", "Could not write the undo journal, so nothing was changed.");
                continue;
            }
            switch (a.kind) {
                case ActionKind::LowerPriority: bs = be_.setPriority(a.pid, a.created, (uint32_t)target); break;
                case ActionKind::RestrictAffinity: bs = be_.setAffinity(a.pid, a.created, target); break;
                case ActionKind::EcoQos: bs = be_.setEcoQos(a.pid, a.created, true); break;
                case ActionKind::TrimMemory: break;
            }
            if (bs != BackendStatus::Ok) {
                undo_.pop_back(); persist();
                if (bs == BackendStatus::Failed) { gov_.failure("backend failure"); ++rep.failed; o.code = "failed"; o.text = "Windows refused the change."; audit_.add(clock_(), "fail", a.exe + " " + actionKindName(a.kind)); rep.items.push_back(o); }
                else skip(bs == BackendStatus::AccessDenied ? "access_denied" : bs == BackendStatus::Gone ? "gone" : "unsupported",
                          bs == BackendStatus::AccessDenied ? "Windows does not allow changing this program (it belongs to another user or is protected)." : bs == BackendStatus::Gone ? "The program has already closed." : "Not supported on this Windows version.");
                continue;
            }
            // read back
            ProcState after;
            bool verified = be_.query(a.pid, after) == BackendStatus::Ok && after.alive;
            if (verified) {
                if (a.kind == ActionKind::LowerPriority) verified = after.priorityClass == target;
                else if (a.kind == ActionKind::RestrictAffinity) verified = after.affinityMask == target;
                else if (a.kind == ActionKind::EcoQos) verified = after.ecoQosOn;
            }
            if (!verified) {
                if (revertOne(undo_.back(), true)) { undo_.pop_back(); persist(); }   // if even the undo fails the record stays journaled
                gov_.failure("read-back mismatch");
                ++rep.failed; o.code = "verify"; o.text = "The change did not take effect and was undone."; audit_.add(clock_(), "verify_failed", a.exe + " " + actionKindName(a.kind));
                rep.items.push_back(o);
                continue;
            }
            ++rep.applied; o.applied = true; o.code = "ok"; o.text = "Applied.";
            audit_.add(clock_(), "apply", a.exe + " " + actionKindName(a.kind));
            rep.items.push_back(o);
        }
        if (undo_.empty()) sessionActive_ = false;
        return rep;
    }

    // Called every telemetry tick with the pids that are in the foreground right now. Returns how many changes were released.
    unsigned tick(const std::set<uint32_t>& foregroundPids) {
        if (undo_.empty()) return 0;
        unsigned released = 0;
        const double now = clock_();
        if (sessionActive_ && maxSessionSec_ > 0 && now - sessionStart_ >= maxSessionSec_) {
            released = (unsigned)undo_.size();
            revertAll("session time limit");
            return released;
        }
        std::vector<UndoRecord> keep;
        for (auto& r : undo_) {
            ProcState st;
            BackendStatus bs = be_.query(r.pid, st);
            const bool gone = bs == BackendStatus::Gone || (bs == BackendStatus::Ok && (!st.alive || st.created != r.created));
            if (gone) { audit_.add(now, "forget", r.exe + " has closed"); ++released; continue; }
            if (foregroundPids.count(r.pid)) {
                if (revertOne(r, true)) { audit_.add(now, "release", r.exe + " came to the foreground"); ++released; }
                else keep.push_back(r);
                continue;
            }
            keep.push_back(r);
        }
        undo_ = std::move(keep);
        persist();
        if (undo_.empty()) sessionActive_ = false;
        return released;
    }

    RestoreReport restoreAll(const char* reason) { return revertAll(reason); }

    // One-shot, nothing to undo; a failure never counts toward safe mode.
    CacheReport trimCache(SafetyContext ctx) {
        CacheReport r;
        ctx.safeMode = ctx.safeMode || gov_.tripped();
        Validation v = SafetyManager::validateCache(ctx);
        if (!v.ok) { r.code = v.codes.front(); r.text = v.reasons.front(); audit_.add(clock_(), "skip", "file cache: " + r.text); return r; }
        BackendStatus bs = be_.trimSystemCache(r.before, r.after);
        if (bs != BackendStatus::Ok) {
            r.code = bs == BackendStatus::AccessDenied ? "access_denied" : bs == BackendStatus::Unsupported ? "unsupported" : "failed";
            r.text = bs == BackendStatus::AccessDenied ? "Windows needs administrator rights to free the file cache." : bs == BackendStatus::Unsupported ? "Not supported on this Windows version." : "Windows did not free the file cache.";
            audit_.add(clock_(), "skip", "file cache: " + r.text);
            return r;
        }
        r.ok = true; r.code = "ok"; r.text = "File cache released.";
        audit_.add(clock_(), "cache_trim", std::to_string(r.freed() >> 20) + " MB");
        return r;
    }

private:
    bool persist() { return undo_.empty() ? js_.clear() : js_.save(serializeJournal(undo_)); }

    // true = restored or nothing to restore (process gone / replaced)
    bool revertOne(const UndoRecord& r, bool countFailure) {
        ProcState st;
        BackendStatus bs = be_.query(r.pid, st);
        if (bs == BackendStatus::Gone || (bs == BackendStatus::Ok && (!st.alive || st.created != r.created))) return true;
        BackendStatus rs = BackendStatus::Failed;
        switch (r.kind) {
            case ActionKind::LowerPriority: rs = be_.setPriority(r.pid, r.created, (uint32_t)r.original); break;
            case ActionKind::RestrictAffinity: rs = be_.setAffinity(r.pid, r.created, r.original); break;
            case ActionKind::EcoQos: rs = be_.resetEcoQos(r.pid, r.created); break;
            case ActionKind::TrimMemory: return true;     // never journaled; nothing to restore
        }
        if (rs == BackendStatus::Gone) return true;
        if (rs != BackendStatus::Ok) {
            audit_.add(clock_(), "restore_failed", r.exe + " " + actionKindName(r.kind));
            if (countFailure) gov_.restoreFailure("could not restore a change");
            return false;
        }
        return true;
    }

    RestoreReport revertAll(const char* reason) {
        RestoreReport rr;
        std::vector<UndoRecord> left;
        for (auto& r : undo_) {
            ProcState st;
            BackendStatus bs = be_.query(r.pid, st);
            const bool gone = bs == BackendStatus::Gone || (bs == BackendStatus::Ok && (!st.alive || st.created != r.created));
            if (gone) { ++rr.gone; continue; }
            if (revertOne(r, true)) ++rr.restored; else { ++rr.failed; left.push_back(r); }
        }
        undo_ = std::move(left);                              // records that could not be restored stay in the journal for the next attempt
        persist();
        if (undo_.empty()) sessionActive_ = false;
        audit_.add(clock_(), "restore_all", std::string(reason) + ": restored " + std::to_string(rr.restored) + ", closed " + std::to_string(rr.gone) + ", failed " + std::to_string(rr.failed));
        return rr;
    }

    IProcessBackend& be_;
    IJournalStore& js_;
    AuditLog& audit_;
    Clock clock_;
    SafeModeGovernor gov_;
    std::vector<UndoRecord> undo_;
    bool sessionActive_ = false;
    double sessionStart_ = 0, maxSessionSec_ = 240 * 60.0;
};

} // namespace quadrest::opt
