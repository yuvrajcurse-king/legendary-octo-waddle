// C ABI over the existing engine, for the WPF app (P/Invoke).
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <set>
#include <string>
#include <vector>
#include "platform/os_info.h"
#include "telemetry/monitor.h"

struct QrSnapshot { double cpu, ramPct; unsigned long long ramAvail, ramTotal; };
static quadrest::SystemMonitor* g_mon = nullptr;

extern "C" __declspec(dllexport) int qr_init() {
    try { if (!g_mon) { g_mon = new quadrest::SystemMonitor(); g_mon->init(); g_mon->prime(); } return 1; }
    catch (...) { delete g_mon; g_mon = nullptr; return 0; }
}
extern "C" __declspec(dllexport) int qr_sample(QrSnapshot* out) {
    if (!g_mon || !out) return 0;
    try { const auto s = g_mon->sample(); *out = {s.cpuTotal, s.ramLoadPct, s.ramAvail, s.ramTotal}; return 1; }
    catch (...) { return 0; }
}
extern "C" __declspec(dllexport) void qr_os(char* out, int size) {
    if (!out || size <= 0) return;
    try { std::snprintf(out, (size_t)size, "%s", quadrest::platform::detectOsInfo().shortLine().c_str()); }
    catch (...) { out[0] = 0; }
}
extern "C" __declspec(dllexport) void qr_shutdown() { delete g_mon; g_mon = nullptr; }

// ---- Storage: read-only scan. Output lines are "kind<TAB>bytes<TAB>text" (F folder, L file, D duplicate, T type, S summary).
#include "storage/analyzer.h"
static std::atomic<bool> g_stop{false};
static std::atomic<uint64_t> g_seen{0};

extern "C" __declspec(dllexport) void qr_scan_reset() { g_stop = false; g_seen = 0; }
extern "C" __declspec(dllexport) void qr_scan_cancel() { g_stop = true; }
extern "C" __declspec(dllexport) unsigned long long qr_scan_seen() { return g_seen; }
extern "C" __declspec(dllexport) int qr_scan(const wchar_t* path, wchar_t* out, int size) {
    if (!path || !out || size <= 0) return 0;
    out[0] = 0;
    try {
        const auto r = quadrest::storage::scan(path, g_stop, g_seen);
        std::wstring s;
        auto line = [&](wchar_t kind, uint64_t n, const std::wstring& t) {
            const std::wstring l = std::wstring(1, kind) + L"\t" + std::to_wstring(n) + L"\t" + t + L"\n";
            if (s.size() + l.size() < (size_t)size) s += l;   // whole lines only
        };
        line(L'S', r.bytes, std::to_wstring(r.files) + L" files, " + std::to_wstring(r.errors) + L" unreadable" + (r.cancelled ? L" (cancelled, partial)" : L""));
        for (size_t i = 0; i < r.folders.size() && i < 30; ++i) line(L'F', r.folders[i].size, r.folders[i].path.wstring());
        for (size_t i = 0; i < r.large.size() && i < 30; ++i) line(L'L', r.large[i].size, r.large[i].path.wstring());
        for (size_t i = 0; i < r.dups.size() && i < 30; ++i)
            for (const auto& f : r.dups[i]) line(L'D', f.size, L"Group " + std::to_wstring(i + 1) + L": " + f.path.wstring());
        for (size_t i = 0; i < r.types.size() && i < 20; ++i) line(L'T', r.types[i].second, std::filesystem::u8path(r.types[i].first).wstring());
        s.copy(out, s.size()); out[s.size()] = 0;
        return 1;
    } catch (...) { return 0; }
}

#include <mutex>
#include "scheduler/containment_planner.h"
#include "optimizer/controller.h"
#include "optimizer/journal.h"
#include "optimizer/win_backend.h"
static std::mutex g_optLock;
static unsigned g_sessionMinutes = 0;
static quadrest::opt::PlanResult* g_plan = nullptr;
static quadrest::opt::SafetyContext g_check;

// ---- Optimizer preview: builds a plan with the same engine planner and safety rules. It NEVER applies anything.
#include "adaptive/hardware_detect.h"
#include "core/config.h"
#include "intelligence/engine.h"
#include "cpu/topology.h"
#include "intelligence/adapter.h"
#include "intelligence/process_sampler.h"
#include "optimizer/safety_context.h"
#include "scheduler/containment_planner.h"

extern "C" __declspec(dllexport) int qr_plan(wchar_t* out, int size) {
    using namespace quadrest;
    if (!out || size <= 0) return 0;
    out[0] = 0;
    try {
        Config cfg;
        cfg.load(Config::appDataDir() / L"config.ini");
        SystemMonitor mon; mon.init(); mon.prime();   // own instance: the UI thread keeps using g_mon
        const auto topo = detectCpuTopology();
        const auto policy = adapt::deriveAdaptivePolicy(detectHardwareProfile(mon.hardware(), topo), adapt::PowerContext{});
        const auto lists = userListsFrom(cfg.s);
        intel::IntelligenceEngine ai;
        ai.setTopology(topo);
        intel::EngineSettings es;
        es.mode = (intel::TaskMode)(cfg.s.taskMode < 0 || cfg.s.taskMode > 4 ? 0 : cfg.s.taskMode);
        es.detection = true; es.lists = lists;
        ai.setSettings(es);
        ai.setAdaptive(policy);
        TelemetryAdapter adapter(mon.hardware());
        ProcessSampler sampler(mon.hardware().logicalCores);
        sampler.init();
        intel::AnalysisResult res;
        std::vector<intel::ProcessInfo> procs;
        for (int i = 0; i < 4; ++i) {   // a few samples so CPU usage and load are measured, not guessed
            if (i) Sleep(2000);
            const Snapshot s = mon.sample();
            bool fresh = false;
            const auto& p = sampler.sample(fresh, 1500);
            if (fresh) procs = p;
            res = ai.update(adapter.convert(s), &p, fresh, s.timestamp);
        }
        opt::PlanInput in;
        in.mode = es.mode; in.procs = &procs; in.lists = &lists; in.topo = &topo; in.policy = &policy;
        in.load = &res.cpu; in.mem = &res.mem; in.selfPid = GetCurrentProcessId();
        auto plan = opt::planContainment(in);
        // Only reversible changes: memory trims cannot be undone, so this app does not offer them.
        plan.actions.erase(std::remove_if(plan.actions.begin(), plan.actions.end(), [](const opt::PlannedAction& a) { return a.kind == opt::ActionKind::TrimMemory; }), plan.actions.end());
        const auto check = opt::makeSafetyContext(policy, lists, plan.antiCheatActive, in.selfPid);
        for (auto& a : plan.actions) a.validation = opt::SafetyManager::validate(a, check);
        {
            std::lock_guard<std::mutex> l(g_optLock);
            delete g_plan; g_plan = new opt::PlanResult(plan); g_check = check; g_sessionMinutes = policy.sessionMaxMinutes;
        }
        std::string text;
        for (auto& a : plan.actions) {
            const auto v = opt::SafetyManager::validate(a, check);
            if (v.ok) text += a.exe + ": " + opt::actionKindName(a.kind) + "\n";
        }
        if (text.empty()) text = "No changes proposed right now.\n";
        for (const auto& n : plan.notes) text += "Note: " + n + "\n";
        const int need = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
        if (need > size) text.resize((size_t)size / 4);
        MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, out, size);
        return 1;
    } catch (...) { return 0; }
}

// ---- Apply / Restore, through the same controller as the Win32 app (journal, crash recovery, auto-restore).
static quadrest::opt::OptimizationController* controller() {
    using namespace quadrest;
    static opt::WinProcessBackend backend;
    static opt::FileJournalStore journal(Config::appDataDir() / L"undo_wpf.journal");
    static opt::AuditLog audit;
    static opt::OptimizationController ctl(backend, journal, audit, [] { return (double)GetTickCount64() / 1000.0; });
    static bool recovered = false;
    if (!recovered) { recovered = true; std::filesystem::create_directories(Config::appDataDir()); ctl.recoverFromJournal(); }
    return &ctl;
}
static std::set<uint32_t> foreground() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return {pid};
}
extern "C" __declspec(dllexport) int qr_active() {
    try { std::lock_guard<std::mutex> l(g_optLock); return (int)controller()->activeCount(); } catch (...) { return -1; }
}
// Returns the number of changes applied; -1 = no plan or error, -2 = organization policy present.
extern "C" __declspec(dllexport) int qr_apply() {
    using namespace quadrest;
    try {
        std::lock_guard<std::mutex> l(g_optLock);
        if (std::filesystem::exists(Config::appDataDir() / L"fleet.policy")) return -2;
        auto* c = controller();
        if (!g_plan || c->activeCount() > 0) return -1;
        auto check = g_check;
        check.foregroundPids = foreground();
        c->setMaxSessionMinutes(g_sessionMinutes);   // same session time limit as the Win32 app
        c->apply(g_plan->actions, check);
        delete g_plan; g_plan = nullptr;   // a plan is applied once
        return (int)c->activeCount();
    } catch (...) { return -1; }
}
extern "C" __declspec(dllexport) int qr_restore() {
    try {
        std::lock_guard<std::mutex> l(g_optLock);
        controller()->restoreAll("user or app close");
        return (int)controller()->activeCount();
    } catch (...) { return -1; }
}
// Call every few seconds: restores programs that come to the foreground, and ends old sessions.
extern "C" __declspec(dllexport) void qr_tick() {
    try { std::lock_guard<std::mutex> l(g_optLock); controller()->tick(foreground()); } catch (...) {}
}

// ---- Settings shared with the Win32 app (config.ini).
extern "C" __declspec(dllexport) int qr_get_mode() {
    try { quadrest::Config c; c.load(quadrest::Config::appDataDir() / L"config.ini"); return c.s.taskMode; }
    catch (...) { return 0; }
}
extern "C" __declspec(dllexport) int qr_set_mode(int mode) {
    if (mode < 0 || mode > 4) return 0;
    try {
        quadrest::Config c;
        std::filesystem::create_directories(quadrest::Config::appDataDir());
        c.load(quadrest::Config::appDataDir() / L"config.ini");
        c.s.taskMode = mode;
        c.save();
        return 1;
    } catch (...) { return 0; }
}
