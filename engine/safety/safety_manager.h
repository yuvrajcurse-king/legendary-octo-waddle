#pragma once
// QUADREST Phase 4 - Safety Manager: the single gate every action passes before it touches a process.
// It is deliberately independent of the planner (defence in depth): even if a planner bug proposed something dangerous,
// this class re-classifies the process by name and refuses.
#include "intelligence/process_catalog.h"
#include "safety/action.h"
#include <cstdio>
#include <deque>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace quadrest::opt {

struct SafetyContext {
    bool consentGiven = false;          // the user pressed "Apply" after seeing the list
    bool monitorOnly = false;           // policy / fleet / VM: no active optimization at all
    bool safeMode = false;              // governor tripped: normal Windows behaviour only
    bool antiCheatActive = false;       // an anti-cheat component is running
    bool allowPriority = true, allowEcoQos = true, allowAffinity = true, allowMemoryTrim = true, allowCacheTrim = true;
    std::set<uint32_t> foregroundPids;  // programs the user is working in right now: never touched
    uint32_t selfPid = 0;
    unsigned maxActions = 16;
    unsigned alreadyApplied = 0;
    intel::UserLists lists;             // user exclusions
};

class SafetyManager {
public:
    // The system file cache is not tied to a process, so it has its own (smaller) gate.
    static Validation validateCache(const SafetyContext& c) {
        Validation v;
        auto no = [&](const char* code, const char* text) { v.codes.push_back(code); v.reasons.push_back(text); };
        if (!c.consentGiven) no("no_consent", "The user has not approved this change.");
        if (c.monitorOnly) no("monitor_only", "Active optimization is disabled on this PC or by policy.");
        if (c.safeMode) no("safe_mode", "Safe fallback mode is active after a failed change; only normal Windows behaviour is used.");
        if (!c.allowCacheTrim) no("cache_off", "Freeing the file cache needs administrator rights or is not allowed on this PC.");
        v.ok = v.reasons.empty();
        return v;
    }

    // Static checks that need no live process state. Live-state checks (identity, current priority/affinity) are done by the
    // controller immediately before the change.
    static Validation validate(const PlannedAction& a, const SafetyContext& c) {
        Validation v;
        auto no = [&](const char* code, const char* text) { v.codes.push_back(code); v.reasons.push_back(text); };
        if (!c.consentGiven) no("no_consent", "The user has not approved this change.");
        if (c.monitorOnly) no("monitor_only", "Active optimization is disabled on this PC or by policy.");
        if (c.safeMode) no("safe_mode", "Safe fallback mode is active after a failed change; only normal Windows behaviour is used.");
        if (a.pid <= 4) no("system_pid", "System processes are never touched.");
        if (c.selfPid && a.pid == c.selfPid) no("self", "QUADREST never changes itself.");
        if (a.exe.empty()) no("no_name", "The process could not be identified.");
        const intel::AppInfo info = intel::classifyProcess(intel::lowerAscii(a.exe), c.lists);
        if (info.excluded) no("excluded", "You excluded this program.");
        if (info.isProtected) no("protected", "System, security and anti-cheat programs are never touched.");
        if (info.category == intel::AppCategory::Game || info.category == intel::AppCategory::AntiCheat) no("game_or_anticheat", "Games and anti-cheat components are never touched.");
        if (c.antiCheatActive && a.kind == ActionKind::RestrictAffinity) no("anticheat_active", "An anti-cheat is running; CPU affinity is not changed while it is.");
        if (a.kind == ActionKind::LowerPriority && !c.allowPriority) no("priority_off", "Priority changes are not allowed on this PC.");
        if (a.kind == ActionKind::EcoQos && !c.allowEcoQos) no("ecoqos_off", "Efficiency mode is not available on this PC.");
        if (a.kind == ActionKind::TrimMemory && !c.allowMemoryTrim) no("memtrim_off", "Freeing memory of background programs is not allowed on this PC.");
        if (c.foregroundPids.count(a.pid)) no("foreground", "This program is in front of you right now; it is never touched.");
        if (a.kind == ActionKind::RestrictAffinity && !c.allowAffinity) no("affinity_off", "CPU affinity control is not available on this PC.");
        if (a.kind == ActionKind::RestrictAffinity && a.value == 0) no("empty_mask", "An empty CPU mask would stop the program.");
        if (!a.reversible) no("irreversible", "Only reversible changes are allowed.");
        if (a.kind != ActionKind::TrimMemory && c.alreadyApplied >= c.maxActions) no("limit", "The maximum number of simultaneous changes for this PC is reached.");
        v.ok = v.reasons.empty();
        return v;
    }
};

// ---- audit log: every decision, applied or refused, in order ----
struct AuditEntry { double t = 0; std::string event, detail; };

class AuditLog {
public:
    explicit AuditLog(size_t cap = 600) : cap_(cap) {}
    void add(double t, std::string event, std::string detail) {
        if (log_.size() >= cap_) log_.pop_front();
        log_.push_back({t, std::move(event), std::move(detail)});
        if (sink_) sink_(log_.back());
    }
    template <class F> void setSink(F f) { sink_ = std::move(f); }
    const std::deque<AuditEntry>& entries() const { return log_; }
    std::string text() const {
        std::string s;
        char b[64];
        for (auto& e : log_) { snprintf(b, sizeof b, "[%8.1f] ", e.t); s += b + e.event + ": " + e.detail + "\n"; }
        return s;
    }
private:
    size_t cap_;
    std::deque<AuditEntry> log_;
    std::function<void(const AuditEntry&)> sink_;
};

// ---- safe fallback mode ----
// Trips after repeated unexpected failures (or one failed restore). Once tripped QUADREST makes no more changes until the user
// explicitly resets it: normal Windows behaviour always wins over optimization.
class SafeModeGovernor {
public:
    explicit SafeModeGovernor(unsigned tripAfter = 3) : tripAfter_(tripAfter) {}
    void failure(const std::string& why) { ++fails_; last_ = why; if (fails_ >= tripAfter_) tripped_ = true; }
    void restoreFailure(const std::string& why) { last_ = why; tripped_ = true; }
    bool tripped() const { return tripped_; }
    const std::string& lastReason() const { return last_; }
    void reset() { fails_ = 0; tripped_ = false; last_.clear(); }
private:
    unsigned tripAfter_, fails_ = 0;
    bool tripped_ = false;
    std::string last_;
};

} // namespace quadrest::opt
