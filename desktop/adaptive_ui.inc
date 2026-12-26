// QUADREST Phase 4 - "Adaptive" page + optimization session logic. Included INSIDE the anonymous namespace of main.cpp
// (it uses the palette, fonts and drawing helpers defined there).

// ---------------------------------------------------------------- state ----
adapt::HardwareProfile g_hp;
adapt::PowerContext g_pw;
adapt::AdaptivePolicy g_pol;
intel::CpuTopology g_topo;
saas::FleetPolicy g_fleet;
saas::FleetStatus g_fleetStatus = saas::FleetStatus::None;
saas::Outbox g_outbox;
opt::WinProcessBackend g_backend;
std::unique_ptr<opt::FileJournalStore> g_journal;
opt::AuditLog g_audit;
std::unique_ptr<opt::OptimizationController> g_ctl;
adapt::SessionRecorder g_sessRec;
opt::PlanResult g_plan;
std::vector<intel::ProcessInfo> g_lastProcs;      // latest process list (only filled while Task Detection is ON)
bool g_sessionRunning = false, g_havePlan = false, g_haveSummary = false;
opt::ApplyReport g_applyRep;
adapt::SessionSummary g_summary;
std::wstring g_sessionNote;                        // last message about recovery / session end
std::wstring g_recoveryNote;
constexpr const char* kAppVersion = "0.8.0";
std::filesystem::path g_base;                       // %LOCALAPPDATA%\QUADREST

// ---- Phase 5 state ----
predict::ThermalForecaster g_fc, g_fcGpu;
predict::UsageProfile g_usage;
tuning::AdaptiveTuner g_tuner;
reports::History g_hist;
std::mutex g_benchMx;
std::thread g_benchThread;
std::atomic<bool> g_benchRunning{false}, g_benchCancel{false};
bool g_benchHaveBase = false, g_benchLastOk = false;
bench::BenchResult g_benchBase, g_benchLast, g_benchLastResult;
bench::BenchCompare g_benchCmp;
double g_benchCmpAt = 0, g_sessionStartedAt = 0;
std::wstring g_benchProgress;
void recordSessionResult(const adapt::SessionSummary& s);   // insights_ui.inc

// ---- Auto RAM relief state (0.5.1) ----
constexpr double kAutoReliefCooldownSec = 120.0;           // at most one automatic trim every 2 minutes
constexpr uint64_t kAutoReliefMinBytes = 256ull << 20;     // not worth doing for less than 256 MB
double g_autoReliefAt = -1e9, g_autoReliefFreedMb = 0;
unsigned g_autoReliefRuns = 0;
std::wstring g_autoReliefNote;
std::wstring g_optNote;                                   // result of the last manual plan (shown on the Optimizer page)

double nowSec() { return (double)GetTickCount64() / 1000.0; }
int curInterval() { return g_cfg.s.adaptiveInterval ? (int)g_pol.pollIntervalMs : g_cfg.s.intervalMs; }
bool forcedMode() { return g_fleet.present && g_fleet.forceMode >= 0; }

void rederivePolicy() {
    g_pol = adapt::deriveAdaptivePolicy(g_hp, g_pw);
    saas::applyFleetPolicy(g_pol, g_fleet);
    tuning::applyTuning(g_pol, g_tuner.decide());   // results measured on THIS PC may only make the policy more careful
    g_ai.setAdaptive(g_pol);
    if (g_ctl) g_ctl->setMaxSessionMinutes(g_pol.sessionMaxMinutes);
}

// ---------------------------------------------------------------- session ----
void finishSession(const char* reason, const opt::RestoreReport& rr) {
    if (!g_sessionRunning) return;
    g_summary = g_sessRec.finish(nowSec(), g_applyRep, rr, reason);
    g_haveSummary = true;
    g_sessionRunning = false;
    g_sessionNote = fromUtf8(adapt::sessionToText(g_summary));
    const std::string json = adapt::sessionToJson(g_summary, adapt::tierName(g_pol.tier), adapt::cohortKey(g_hp), kAppVersion);
    recordSessionResult(g_summary);
    g_outbox.enqueue("quadrest.optsession/1", json);   // queued only if the user granted sync consent (default: OFF, nothing is queued)
    logInfo(L"Optimization session finished: " + fromUtf8(reason));
}

void restoreDefaults(HWND hwnd, const char* reason, bool quiet) {
    if (!g_ctl) return;
    opt::RestoreReport rr = g_ctl->restoreAll(reason);
    finishSession(reason, rr);
    g_plan.actions.clear(); g_havePlan = false;
    if (!quiet) {
        if (rr.failed) MessageBoxW(hwnd, L"Some changes could not be undone right now. QUADREST switched to safe mode and keeps them in its undo journal; it will retry on the next start. Nothing else will be changed.", L"QUADREST", MB_OK | MB_ICONWARNING);
        else if (rr.restored + rr.gone == 0 && !g_haveSummary) MessageBoxW(hwnd, L"Nothing to restore - QUADREST has not changed anything.", L"QUADREST", MB_OK | MB_ICONINFORMATION);
    }
    InvalidateRect(hwnd, nullptr, FALSE);
}

void buildPlan(HWND hwnd) {
    if (!g_cfg.s.autoDetect || g_lastProcs.empty()) {
        MessageBoxW(hwnd, L"To plan changes QUADREST has to know which programs are running.\n\nTurn Task Detection ON (it reads program names locally only), wait a few seconds, then press Build Plan again.", L"QUADREST", MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (g_sessionRunning) { MessageBoxW(hwnd, L"A session is already active. Press Restore Defaults first.", L"QUADREST", MB_OK | MB_ICONINFORMATION); return; }
    opt::PlanInput in;
    in.mode = (intel::TaskMode)g_cfg.s.taskMode;
    in.procs = &g_lastProcs;
    const intel::UserLists lists = userListsFrom(g_cfg.s);
    in.lists = &lists;
    in.topo = &g_topo;
    in.policy = &g_pol;
    in.load = &g_res.cpu;
    in.mem = &g_res.mem;
    in.selfPid = GetCurrentProcessId();
    g_plan = opt::planContainment(in);
    g_havePlan = true;
    const opt::SafetyContext check = opt::makeSafetyContext(g_pol, lists, g_plan.antiCheatActive, in.selfPid);
    for (auto& a : g_plan.actions) a.validation = opt::SafetyManager::validate(a, check);
    g_haveSummary = false;
    logInfo(wfmt(L"Plan built: %u proposed change(s) for mode %ls (nothing applied yet)", (unsigned)g_plan.actions.size(), wmode(in.mode)));
    InvalidateRect(hwnd, nullptr, FALSE);
}

unsigned selectedCount() { unsigned n = 0; for (auto& a : g_plan.actions) if (a.selected && a.validation.ok) ++n; return n; }

void applyPlan(HWND hwnd) {
    if (!g_havePlan || selectedCount() == 0) { MessageBoxW(hwnd, L"There is nothing selected to apply. Press Build Plan first.", L"QUADREST", MB_OK | MB_ICONINFORMATION); return; }
    if (g_ctl->safeMode()) { MessageBoxW(hwnd, L"QUADREST is in safe mode after a failed change. Use Reset Safe Mode first.", L"QUADREST", MB_OK | MB_ICONWARNING); return; }
    std::set<std::string> progs;
    unsigned prio = 0, eco = 0, aff = 0, trim = 0;
    uint64_t trimBytes = 0;
    for (auto& a : g_plan.actions) if (a.selected && a.validation.ok) {
        progs.insert(a.exe);
        (a.kind == opt::ActionKind::LowerPriority ? prio : a.kind == opt::ActionKind::EcoQos ? eco : a.kind == opt::ActionKind::TrimMemory ? trim : aff)++;
        if (a.kind == opt::ActionKind::TrimMemory) trimBytes += a.sizeBytes;
    }
    std::wstring list;
    int shown = 0;
    for (auto& p : progs) { if (shown++ >= 8) { list += L"  ...\n"; break; } list += L"  • " + appName(p) + L"\n"; }
    std::wstring msg = wfmt(L"QUADREST will change %u setting(s) of %u program(s):\n\n%ls\nLower priority: %u    Efficiency mode: %u    Core restriction: %u    Free memory: %u\n\n"
                            L"Nothing is closed, paused or deleted. Priority, efficiency and core changes are undone when you press Restore Defaults, when a program comes to the foreground, "
                            L"after %u minutes, when QUADREST closes - and automatically on the next start if QUADREST ever crashes.%ls\n\nApply these changes?",
                            prio + eco + aff + trim, (unsigned)progs.size(), list.c_str(), prio, eco, aff, trim, g_pol.sessionMaxMinutes,
                            trim ? wfmt(L"\n\nFree memory: up to %.0f MB of idle background RAM is moved out of memory. There is nothing to undo - Windows loads the pages back by itself when a program needs them (it may feel a moment slower when you return to it).",
                                        (double)trimBytes / 1048576.0).c_str() : L"");
    if (MessageBoxW(hwnd, msg.c_str(), L"QUADREST - approve changes", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;

    opt::SafetyContext c = opt::makeSafetyContext(g_pol, userListsFrom(g_cfg.s), g_plan.antiCheatActive, GetCurrentProcessId());
    for (auto& p : g_lastProcs) if (p.foreground) c.foregroundPids.insert(p.pid);
    g_sessRec.begin(nowSec());
    g_sessionStartedAt = nowSec();
    g_sessionRunning = true;
    g_haveSummary = false;
    g_applyRep = g_ctl->apply(g_plan.actions, c);
    logInfo(wfmt(L"Optimization applied by the user: %u applied, %u skipped, %u failed, %.0f MB of RAM freed", g_applyRep.applied, g_applyRep.skipped, g_applyRep.failed, (double)g_applyRep.freedBytes / 1048576.0));
    g_optNote = wfmt(L"Last optimization: %u change(s) applied, %u skipped, %u failed, %.0f MB of RAM freed.", g_applyRep.applied, g_applyRep.skipped, g_applyRep.failed, (double)g_applyRep.freedBytes / 1048576.0);
    if (g_ctl->activeCount() == 0) finishSession(g_applyRep.applied ? "only memory was freed (nothing to undo)" : "nothing could be applied", opt::RestoreReport{});
    g_plan.actions.clear(); g_havePlan = false;
    InvalidateRect(hwnd, nullptr, FALSE);
}

void exportSession(HWND hwnd) {
    if (!g_haveSummary) { MessageBoxW(hwnd, L"No finished session yet. Apply a plan, then press Restore Defaults to end it and get the before/after report.", L"QUADREST", MB_OK | MB_ICONINFORMATION); return; }
    SYSTEMTIME t; GetLocalTime(&t);
    wchar_t file[MAX_PATH];
    wcsncpy(file, wfmt(L"quadrest_session_%04d%02d%02d_%02d%02d%02d.json", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond).c_str(), MAX_PATH - 1);
    file[MAX_PATH - 1] = 0;
    OPENFILENAMEW o{};
    o.lStructSize = sizeof o; o.hwndOwner = hwnd; o.lpstrFilter = L"JSON files (*.json)\0*.json\0All files\0*.*\0"; o.lpstrFile = file; o.nMaxFile = MAX_PATH;
    o.lpstrDefExt = L"json"; o.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&o)) return;
    std::ofstream f(std::filesystem::path(file), std::ios::binary);
    if (!f) { MessageBoxW(hwnd, L"Could not write the file.", L"QUADREST", MB_OK | MB_ICONERROR); return; }
    f << adapt::sessionToJson(g_summary, adapt::tierName(g_pol.tier), adapt::cohortKey(g_hp), kAppVersion);
    logInfo(L"Exported optimization session (schema quadrest.optsession/1, no program names)");
}

// Auto RAM relief: the user switched it on once (that is the consent), so this applies ONLY memory trims - the one-shot,
// nothing-to-undo action - and only "if needed": task mode is not Balanced, Windows reports Moderate+ memory pressure, and at
// least 256 MB could be released from idle optional background apps. Never the foreground app, games, anti-cheat, system or
// security programs, QUADREST itself or anything the user excluded (the Safety Manager re-checks every item).
void autoReliefTick() {
    if (!g_cfg.s.autoRelief || !g_cfg.s.autoDetect || !g_ctl || g_lastProcs.empty() || !g_res.mem.valid) return;
    const intel::TaskMode mode = (intel::TaskMode)g_cfg.s.taskMode;
    if (mode == intel::TaskMode::Balanced || g_pol.monitorOnly || !g_pol.allowMemoryTrim || g_ctl->safeMode()) return;
    const intel::PressureLevel lvl = g_res.mem.level;
    if (lvl != intel::PressureLevel::Moderate && lvl != intel::PressureLevel::High && lvl != intel::PressureLevel::Critical) return;
    const double now = nowSec();
    if (now - g_autoReliefAt < kAutoReliefCooldownSec) return;
    g_autoReliefAt = now;                                   // set first: a run that finds nothing is not retried every second

    const intel::UserLists lists = userListsFrom(g_cfg.s);
    opt::PlanInput in;
    in.mode = mode; in.procs = &g_lastProcs; in.lists = &lists; in.policy = &g_pol; in.mem = &g_res.mem; in.trimOnly = true; in.selfPid = GetCurrentProcessId();
    const opt::PlanResult pl = opt::planContainment(in);
    if (pl.trimBytes < kAutoReliefMinBytes) return;

    opt::SafetyContext c;
    c.consentGiven = true;                                   // standing consent: the user switched Auto RAM relief on
    c.monitorOnly = g_pol.monitorOnly; c.allowMemoryTrim = g_pol.allowMemoryTrim; c.antiCheatActive = pl.antiCheatActive;
    c.selfPid = in.selfPid; c.maxActions = g_pol.maxActions; c.lists = lists;
    for (auto& p : g_lastProcs) if (p.foreground) c.foregroundPids.insert(p.pid);
    const opt::ApplyReport rep = g_ctl->apply(pl.actions, c);
    const double mb = (double)rep.freedBytes / 1048576.0;
    ++g_autoReliefRuns; g_autoReliefFreedMb += mb;
    g_autoReliefNote = wfmt(L"Last run: %.0f MB freed from %u idle background program(s) (memory pressure %ls).", mb, rep.applied, W8(intel::pressureName(lvl)).c_str());
    logInfo(wfmt(L"Auto RAM relief: %u trimmed, %u skipped, %.0f MB freed (mode %ls, memory pressure %ls)", rep.applied, rep.skipped, mb, wmode(mode), W8(intel::pressureName(lvl)).c_str()));
}

// called every telemetry tick
void insightsTick(const intel::TelemetryPoint& tp);   // insights_ui.inc
void adaptiveTick(HWND hwnd, const intel::TelemetryPoint& tp) {
    g_sessRec.feed(tp, g_res.mem);
    insightsTick(tp);
    static unsigned n = 0;
    if (++n % 15 == 0) {                                   // cheap refresh of power source + which telemetry is live
        adapt::PowerContext p = readPowerContext();
        const bool powerChanged = p.onBattery != g_pw.onBattery || p.batterySaver != g_pw.batterySaver || (p.batteryPct <= 20) != (g_pw.batteryPct <= 20);
        g_pw = p;
        updateTelemetryCaps(g_hp, g_cur);
        if (powerChanged) {
            rederivePolicy();
            if (g_running && g_cfg.s.adaptiveInterval) SetTimer(hwnd, TIMER_MAIN, (UINT)curInterval(), nullptr);
            logInfo(wfmt(L"Power source changed (%ls): adaptive policy re-derived, polling every %d ms", p.onBattery ? L"battery" : L"AC", curInterval()));
        }
    }
    autoReliefTick();
    if (g_ctl && g_ctl->activeCount() > 0) {
        std::set<uint32_t> fg;
        for (auto& p : g_lastProcs) if (p.foreground) fg.insert(p.pid);
        g_ctl->tick(fg);
        if (g_ctl->activeCount() == 0 && g_sessionRunning) finishSession("all changes released (time limit, programs closed or came to the foreground)", opt::RestoreReport{});
    }
}

// ---------------------------------------------------------------- page ----
enum { ID_BUILD = 40, ID_APPLY, ID_RESTORE, ID_EXPORT_SESSION, ID_RESET_SAFE, ID_AUTORELIEF, ID_ROW0 = 100 };

void toggleAutoRelief(HWND hwnd) {
    if (!g_cfg.s.autoRelief) {
        if (saas::featureDisabledByFleet(g_fleet, "auto_relief") || g_pol.monitorOnly || !g_pol.allowMemoryTrim) {
            MessageBoxW(hwnd, L"Auto RAM relief is not available on this PC or is disabled by your organization.", L"QUADREST", MB_OK | MB_ICONINFORMATION);
            return;
        }
        if (!g_cfg.s.autoDetect) {
            MessageBoxW(hwnd, L"Auto RAM relief needs to know which programs are running.\n\nTurn Task Detection ON first (it reads program names locally only), then switch Auto RAM relief on.", L"QUADREST", MB_OK | MB_ICONINFORMATION);
            return;
        }
        const std::wstring msg = wfmt(L"Auto RAM relief works only while your task mode is Gaming, Coding, Video Editing or Heavy Task - and only when Windows reports real memory pressure (Moderate or worse).\n\n"
                                      L"Then, at most once every %.0f minutes and only if at least %.0f MB can be released, QUADREST asks Windows to move the IDLE memory of optional background programs (browser tabs, chat, launchers, media, cloud sync...) out of RAM.\n\n"
                                      L"• Nothing is closed, paused or deleted; the programs keep running and Windows loads pages back when they need them (a program may feel a moment slower when you return to it).\n"
                                      L"• Never touched: the program in front of you, games, anti-cheat, system and security programs, QUADREST itself, programs you excluded.\n"
                                      L"• Nothing to undo. You can switch it off here at any time.\n\nSwitch Auto RAM relief ON?",
                                      kAutoReliefCooldownSec / 60.0, (double)(kAutoReliefMinBytes >> 20));
        if (MessageBoxW(hwnd, msg.c_str(), L"QUADREST - Auto RAM relief", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
        g_autoReliefAt = -1e9;
    }
    g_cfg.s.autoRelief = !g_cfg.s.autoRelief;
    g_cfg.save();
    logInfo(g_cfg.s.autoRelief ? L"Auto RAM relief switched ON by the user (memory trims only, while the task mode is not Balanced and memory pressure is Moderate or worse)" : L"Auto RAM relief switched OFF by the user");
    InvalidateRect(hwnd, nullptr, FALSE);
}

void layoutAdaptiveButtons(int W) {
    (void)W;
    const int m = S(20), gap = S(8), w = S(170), h = S(36), y = S(112);
    struct B { int id; std::wstring label; bool en; bool on; };
    std::vector<B> v = {
        {ID_BUILD, L"Build Plan", !g_sessionRunning, false},
        {ID_APPLY, g_havePlan ? wfmt(L"Apply Selected (%u)", selectedCount()) : std::wstring(L"Apply Selected"), g_havePlan && selectedCount() > 0 && !g_sessionRunning, g_havePlan && selectedCount() > 0},
        {ID_RESTORE, L"Restore Defaults", true, g_sessionRunning},
        {ID_EXPORT_SESSION, L"Export Session", g_haveSummary, false},
        {ID_AUTORELIEF, g_cfg.s.autoRelief ? L"Auto RAM relief: ON" : L"Auto RAM relief: OFF", true, g_cfg.s.autoRelief},
    };
    if (g_ctl && g_ctl->safeMode()) v.push_back({ID_RESET_SAFE, L"Reset Safe Mode", true, false});
    int x = m;
    for (auto& b : v) {
        Btn bt; bt.id = b.id; bt.r = RECT{x, y, x + w, y + h}; bt.label = b.label; bt.enabled = b.en; bt.on = b.on;
        g_btns.push_back(bt);
        x += w + gap;
    }
}

const wchar_t* capDot(adapt::CapStatus s) { return s == adapt::CapStatus::Full ? L"● " : s == adapt::CapStatus::Limited ? L"◐ " : L"○ "; }
COLORREF capColor(adapt::CapStatus s) { return s == adapt::CapStatus::Full ? C_GREEN : s == adapt::CapStatus::Limited ? C_AMBER : C_MUTED; }

std::wstring actionLabel(const opt::PlannedAction& a) {
    const wchar_t* k = a.kind == opt::ActionKind::LowerPriority ? L"lower priority" : a.kind == opt::ActionKind::EcoQos ? L"efficiency mode" : a.kind == opt::ActionKind::TrimMemory ? L"free memory" : L"core restriction";
    return appName(a.exe) + L"  -  " + k + (a.kind == opt::ActionKind::TrimMemory && a.sizeBytes ? wfmt(L" (%.0f MB)", (double)a.sizeBytes / 1048576.0) : std::wstring());
}

void paintAdaptive(HDC dc, int W, int H) {
    const int m = S(20), gap = S(14), pad = S(16);
    const int y1 = S(160), ch = S(238), cw = (W - 2 * m - 2 * gap) / 3;
    auto cardRect = [&](int i) { return RECT{m + i * (cw + gap), y1, i == 2 ? W - m : m + i * (cw + gap) + cw, y1 + ch}; };
    const int tw = cw - 2 * pad;

    // ---- card 0: your PC ----
    {
        RECT c = cardRect(0);
        card(dc, c, L"YOUR PC");
        const adapt::TierResult tr = adapt::classifyTier(g_hp);
        text(dc, wfmt(L"%ls tier", W8(adapt::tierName(tr.tier)).c_str()), c.left + pad, c.top + S(30), tw, S(26), fBig, C_CYAN);
        std::wstring gpus;
        for (auto& g : g_hp.gpus) gpus += (gpus.empty() ? L"" : L", ") + fromUtf8(adapt::gpuVendorName(g.vendor)) + (g.integrated ? L" iGPU" : L" GPU");
        if (gpus.empty()) gpus = L"none detected";
        std::wstring t = wfmt(L"CPU: %ls, %u cores / %u threads%ls%ls%ls\nRAM: %.1f GB   |   Windows drive: %ls\nGPU: %ls\nForm: %ls%ls   |   Windows build %lu\n%ls%ls",
                              W8(adapt::cpuVendorName(g_hp.cpuVendor)).c_str(), g_hp.physicalCores, g_hp.logicalCores, g_hp.hybrid() ? L", hybrid P/E" : L"",
                              g_hp.l3Domains > 1 ? wfmt(L", %u cache domains", g_hp.l3Domains).c_str() : L"", g_hp.processorGroups > 1 ? L", multi-group" : L"",
                              g_hp.ramGb(), W8(adapt::storageKindName(g_hp.systemStorage)).c_str(), gpus.c_str(), W8(adapt::formFactorName(g_hp.form)).c_str(),
                              g_hp.batteryPresent ? (g_pw.onBattery ? L" (on battery)" : L" (plugged in)") : L"", (unsigned long)g_hp.windowsBuild,
                              g_hp.virtualMachine ? L"Virtual machine detected.  " : L"", g_hp.elevated ? L"Running as administrator." : L"");
        para(dc, t, c.left + pad, c.top + S(62), tw, S(100), fSmall, C_TEXT);
        std::wstring q;
        for (auto& x : g_pol.quirks) if (x.severity == adapt::QuirkSeverity::Caution) q += L"⚠ " + fromUtf8(x.note) + L"\n";
        para(dc, q.empty() ? L"No hardware cautions." : q, c.left + pad, c.top + S(150), tw, c.bottom - c.top - S(156), fSmall, q.empty() ? C_MUTED : C_AMBER);
    }
    // ---- card 1: adapted settings ----
    {
        RECT c = cardRect(1);
        card(dc, c, L"HOW QUADREST ADAPTED TO THIS PC");
        std::wstring t;
        for (auto& r : g_pol.rationale) t += L"• " + fromUtf8(r) + L"\n";
        para(dc, t, c.left + pad, c.top + S(32), tw, c.bottom - c.top - S(38), fSmall, C_TEXT);
    }
    // ---- card 2: capabilities ----
    {
        RECT c = cardRect(2);
        card(dc, c, L"WHAT WORKS ON THIS PC");
        const auto caps = adapt::evaluateCapabilities(g_hp, g_pol);
        int yy = c.top + S(32);
        for (auto& cp : caps) {
            if (yy + S(17) > c.bottom - S(4)) break;
            text(dc, std::wstring(capDot(cp.status)) + fromUtf8(cp.name), c.left + pad, yy, tw - S(70), S(17), fSmall, capColor(cp.status));
            text(dc, fromUtf8(adapt::capStatusName(cp.status)), c.right - pad - S(68), yy, S(68), S(17), fSmall, C_MUTED, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
            yy += S(17);
        }
    }

    // ---- bottom: plan list (left) + session / plan & policy (right) ----
    const int y2 = y1 + ch + gap, h2 = std::max(S(150), H - y2 - S(40));
    const int wl = (int)((W - 2 * m - gap) * 0.58);
    {
        RECT c{m, y2, m + wl, y2 + h2};
        card(dc, c, g_sessionRunning ? L"ACTIVE SESSION - changes in effect" : L"OPTIMIZATION PLAN  (nothing changes until you approve)");
        const int rw = c.right - c.left - 2 * pad;
        int yy = c.top + S(34);
        if (g_sessionRunning) {
            text(dc, wfmt(L"%u change(s) active - started %.0f s ago.", (unsigned)g_ctl->activeCount(), nowSec() - g_ctl->sessionStart()), c.left + pad, yy, rw, S(20), fBody, C_GREEN);
            yy += S(26);
            std::wstring t = wfmt(L"Applied %u, skipped %u, failed %u.  Changes are released automatically when a program comes to the foreground or closes, after %u min, or when you press Restore Defaults.",
                                  g_applyRep.applied, g_applyRep.skipped, g_applyRep.failed, g_pol.sessionMaxMinutes);
            para(dc, t, c.left + pad, yy, rw, S(60), fSmall, C_MUTED);
            yy += S(52);
            for (auto& r : g_ctl->active()) { if (yy + S(18) > c.bottom - S(4)) break;
                text(dc, appName(r.exe) + (r.kind == opt::ActionKind::LowerPriority ? L"  -  priority lowered" : r.kind == opt::ActionKind::EcoQos ? L"  -  efficiency mode" : L"  -  cores restricted"), c.left + pad, yy, rw, S(18), fSmall, C_TEXT);
                yy += S(18); }
        } else if (!g_havePlan) {
            para(dc, g_cfg.s.autoDetect ? L"Press Build Plan. QUADREST looks at the optional background apps for your task mode - busy ones, and idle ones that still hold memory - and proposes changes: lower priority, efficiency mode, and (when Windows is short of RAM) freeing their idle memory. You can untick any of them. Balanced mode never changes anything."
                                        : L"Turn Task Detection ON first (second button row on the Dashboard / Intelligence page): QUADREST needs the list of running programs to plan. Program names are only read locally.",
                 c.left + pad, yy, rw, S(70), fSmall, C_MUTED);
        } else {
            for (auto& n : g_plan.notes) { int hh = paraH(dc, fromUtf8(n), rw, fSmall); para(dc, fromUtf8(n), c.left + pad, yy, rw, hh, fSmall, C_AMBER); yy += hh + S(4); }
            if (g_plan.actions.empty()) text(dc, L"Nothing to propose right now.", c.left + pad, yy, rw, S(20), fBody, C_MUTED);
            const int rowH = S(40);
            size_t i = 0;
            for (; i < g_plan.actions.size(); ++i) {
                if (yy + rowH > c.bottom - S(4)) break;
                auto& a = g_plan.actions[i];
                RECT rr{c.left + pad, yy, c.right - pad, yy + rowH - S(4)};
                Btn b; b.id = ID_ROW0 + (int)i; b.r = rr; b.enabled = a.validation.ok; b.on = a.selected; b.label = L"\x01";   // \x01 = list row (drawn here, not as a button)
                g_btns.push_back(b);
                const bool hot = g_hover == b.id;
                fillRR(dc, rr, S(8), hot ? RGB(24, 42, 78) : C_CARD2, a.selected && a.validation.ok ? C_BLUE : C_BORDER);
                RECT cb{rr.left + S(8), rr.top + S(9), rr.left + S(8) + S(16), rr.top + S(9) + S(16)};
                fillRR(dc, cb, S(4), a.selected && a.validation.ok ? C_BLUE : C_CARD, C_BORDER);
                if (a.selected && a.validation.ok) text(dc, L"✓", cb.left, cb.top, S(16), S(16), fSmall, C_TEXT, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
                text(dc, actionLabel(a) + (a.risk == intel::Risk::Medium ? L"   [medium risk]" : L""), rr.left + S(32), rr.top + S(2), rr.right - rr.left - S(40), S(18), fSmall, a.validation.ok ? C_TEXT : C_MUTED);
                text(dc, a.validation.ok ? fromUtf8(a.expectedEffect) : fromUtf8(a.validation.reasons.empty() ? "Not allowed." : a.validation.reasons.front()), rr.left + S(32), rr.top + S(19), rr.right - rr.left - S(40), S(16), fSmall, C_MUTED);
                yy += rowH;
            }
            if (i < g_plan.actions.size()) text(dc, wfmt(L"+ %u more (selected ones are applied too)", (unsigned)(g_plan.actions.size() - i)), c.left + pad, yy, rw, S(18), fSmall, C_MUTED);
        }
    }
    {
        RECT c{m + wl + gap, y2, W - m, y2 + h2};
        card(dc, c, g_haveSummary ? L"LAST SESSION REPORT (measured, honest)" : L"PLAN, POLICY & SAFETY");
        const int rw = c.right - c.left - 2 * pad;
        std::wstring t;
        if (g_haveSummary) t = g_sessionNote;
        else {
            t = wfmt(L"Fleet policy: %ls\nSafe mode: %ls\nCloud sync: %ls - %ls\n",
                     g_fleet.present ? (L"active (" + (g_fleet.org.empty() ? std::wstring(L"managed") : fromUtf8(g_fleet.org)) + L")").c_str() : (g_fleetStatus == saas::FleetStatus::Invalid ? L"invalid - ignored" : g_fleetStatus == saas::FleetStatus::Expired ? L"expired - ignored" : L"none"),
                     g_ctl && g_ctl->safeMode() ? fromUtf8("ON - " + g_ctl->safeModeReason()).c_str() : L"off",
                     W8(saas::consentName((saas::SyncConsent)g_cfg.s.syncConsent)).c_str(), L"no cloud service exists in this build; nothing is uploaded");
            t += wfmt(L"Auto RAM relief: %ls%ls\n", g_cfg.s.autoRelief ? (g_cfg.s.autoDetect ? L"ON" : L"ON (waiting: Task Detection is OFF)") : L"OFF",
                      g_autoReliefRuns ? (L" - " + wfmt(L"%u run(s), %.0f MB freed in total. ", g_autoReliefRuns, g_autoReliefFreedMb) + g_autoReliefNote).c_str() : L"");
            if (!g_recoveryNote.empty()) t += g_recoveryNote + L"\n";
            t += L"\nSafety: system, security, anti-cheat and game programs are never touched. Only default settings are changed, every change is read back, journaled before it is made and undone on stop, expiry or crash.";
        }
        para(dc, t, c.left + pad, c.top + S(32), rw, c.bottom - c.top - S(38), fSmall, g_haveSummary ? C_TEXT : C_MUTED);
    }
}
