// QUADREST 0.5.2 - "Optimizer" page: one place for task mode, RAM relief, idle-app reduction and file-cache release.
// Included INSIDE the anonymous namespace of main.cpp, after adaptive_ui.inc (uses its plan / apply / session logic).

enum { ID_OPT_MODE0 = 70, ID_OPT_IDLE = 75, ID_OPT_RAM, ID_OPT_CACHE, ID_OPT_NOW };   // ID_OPT_MODE0 .. +4 = Balanced, Gaming, Coding, Video Editing, Heavy Task

std::wstring g_optCacheNote;

void layoutOptimizerButtons(int W) {
    (void)W;
    const int m = S(20), gap = S(8), h = S(36);
    const int mode = g_cfg.s.taskMode;
    const wchar_t* mn[5] = {L"Balanced (off)", L"Gaming", L"Coding", L"Video Editing", L"Heavy Task"};
    int x = m;
    const int w1 = S(150);
    for (int i = 0; i < 5; ++i) {
        Btn b; b.id = ID_OPT_MODE0 + i; b.r = RECT{x, S(112), x + w1, S(112) + h}; b.label = mn[i]; b.enabled = !forcedMode(); b.on = mode == i;
        g_btns.push_back(b); x += w1 + gap;
    }
    struct B { int id; std::wstring label; bool en; bool on; };
    const bool cacheOk = g_pol.allowCacheTrim && !g_pol.monitorOnly;
    std::vector<B> v = {
        {ID_OPT_IDLE, g_cfg.s.optIdle ? L"Idle apps: reduce" : L"Idle apps: leave", !g_pol.monitorOnly, g_cfg.s.optIdle},
        {ID_OPT_RAM, g_cfg.s.optRam ? L"Free RAM: ON" : L"Free RAM: OFF", g_pol.allowMemoryTrim, g_cfg.s.optRam && g_pol.allowMemoryTrim},
        {ID_OPT_CACHE, !cacheOk ? L"File cache (needs admin)" : g_cfg.s.optCache ? L"Free file cache: ON" : L"Free file cache: OFF", cacheOk, g_cfg.s.optCache && cacheOk},
        {ID_AUTORELIEF, g_cfg.s.autoRelief ? L"Auto RAM relief: ON" : L"Auto RAM relief: OFF", true, g_cfg.s.autoRelief},
        {ID_OPT_NOW, g_sessionRunning ? L"Optimizing (active)" : L"Optimize Now", !g_sessionRunning && !g_pol.monitorOnly, !g_sessionRunning && !g_pol.monitorOnly},
        {ID_RESTORE, L"Restore Defaults", true, g_sessionRunning},
    };
    x = m;
    const int w2 = S(170);
    for (auto& b : v) {
        Btn bt; bt.id = b.id; bt.r = RECT{x, S(156), x + w2, S(156) + h}; bt.label = b.label; bt.enabled = b.en; bt.on = b.on;
        g_btns.push_back(bt); x += w2 + gap;
    }
}

void toggleOptFlag(HWND hwnd, bool& flag, const wchar_t* what) {
    flag = !flag;
    g_cfg.save();
    logInfo(std::wstring(L"Optimizer: ") + what + (flag ? L" switched ON" : L" switched OFF"));
    InvalidateRect(hwnd, nullptr, FALSE);
}

void freeCacheNow(HWND hwnd) {
    if (g_pol.monitorOnly || !g_pol.allowCacheTrim) {
        MessageBoxW(hwnd, g_hp.elevated ? L"Freeing the file cache is not available on this PC or is disabled by your organization."
                                        : L"Freeing the Windows file cache needs administrator rights.\n\nClose QUADREST and start it again with \"Run as administrator\".", L"QUADREST", MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (g_ctl->safeMode()) { MessageBoxW(hwnd, L"QUADREST is in safe mode after a failed change. Use Reset Safe Mode (Adaptive page) first.", L"QUADREST", MB_OK | MB_ICONWARNING); return; }
    if (MessageBoxW(hwnd, L"Free the Windows file cache?\n\nWindows keeps recently used file data in RAM. This asks Windows to release that cache working set right now.\n\n"
                          L"• No file is touched or deleted and no program is closed.\n"
                          L"• Windows refills the cache by itself; the first reads of files you use again may be a little slower.\n"
                          L"• Nothing to undo.\n\nContinue?", L"QUADREST - free file cache", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
    opt::SafetyContext c;
    c.consentGiven = true; c.monitorOnly = g_pol.monitorOnly; c.allowCacheTrim = g_pol.allowCacheTrim;
    const opt::CacheReport r = g_ctl->trimCache(c);
    g_optCacheNote = r.ok ? wfmt(L"File cache: %.0f MB released (%.0f MB -> %.0f MB).", (double)r.freed() / 1048576.0, (double)r.before / 1048576.0, (double)r.after / 1048576.0)
                          : L"File cache: " + fromUtf8(r.text);
    logInfo(g_optCacheNote);
    InvalidateRect(hwnd, nullptr, FALSE);
}

// Builds the plan for the current task mode with only the parts switched on, shows ONE approval dialog (applyPlan), then the cache step.
void optimizeNow(HWND hwnd) {
    const intel::TaskMode mode = (intel::TaskMode)g_cfg.s.taskMode;
    if (mode == intel::TaskMode::Balanced) { MessageBoxW(hwnd, L"Balanced mode keeps normal Windows behaviour.\n\nPick Gaming, Coding, Video Editing or Heavy Task first.", L"QUADREST", MB_OK | MB_ICONINFORMATION); return; }
    if (!g_cfg.s.optIdle && !g_cfg.s.optRam && !g_cfg.s.optCache) { MessageBoxW(hwnd, L"Switch at least one option on: Idle apps, Free RAM or Free file cache.", L"QUADREST", MB_OK | MB_ICONINFORMATION); return; }
    if (g_sessionRunning) { MessageBoxW(hwnd, L"An optimization is already active. Press Restore Defaults first.", L"QUADREST", MB_OK | MB_ICONINFORMATION); return; }
    if (g_cfg.s.optIdle || g_cfg.s.optRam) {
        g_plan.actions.clear(); g_havePlan = false;
        buildPlan(hwnd);                                   // explains by itself when Task Detection is OFF
        if (!g_havePlan) return;
        g_plan.actions.erase(std::remove_if(g_plan.actions.begin(), g_plan.actions.end(), [](const opt::PlannedAction& a) {
            return a.kind == opt::ActionKind::TrimMemory ? !g_cfg.s.optRam : !g_cfg.s.optIdle; }), g_plan.actions.end());
        if (g_plan.actions.empty()) {
            std::wstring why;
            for (auto& n : g_plan.notes) why += L"• " + fromUtf8(n) + L"\n";
            g_havePlan = false;
            MessageBoxW(hwnd, (L"Nothing worth changing right now.\n\n" + why).c_str(), L"QUADREST", MB_OK | MB_ICONINFORMATION);
        } else applyPlan(hwnd);
    }
    if (g_cfg.s.optCache) freeCacheNow(hwnd);
    InvalidateRect(hwnd, nullptr, FALSE);
}

static void bar(HDC dc, RECT r, double pct, COLORREF col) {
    fillRR(dc, r, S(6), C_CARD2, C_BORDER);
    pct = std::clamp(pct, 0.0, 100.0);
    RECT f{r.left, r.top, r.left + (int)((r.right - r.left) * pct / 100.0), r.bottom};
    if (f.right - f.left > S(6)) fillRR(dc, f, S(6), col, col);
}

void paintOptimizer(HDC dc, int W, int H) {
    const int m = S(20), gap = S(14), pad = S(16);
    const int y1 = S(208), ch = std::max(S(260), H - y1 - S(44));
    const int totalW = W - 2 * m - 2 * gap, w1 = totalW * 36 / 100, w2 = totalW * 34 / 100;
    RECT c0{m, y1, m + w1, y1 + ch}, c1{c0.right + gap, y1, c0.right + gap + w2, y1 + ch}, c2{c1.right + gap, y1, W - m, y1 + ch};
    const intel::TaskMode mode = (intel::TaskMode)g_cfg.s.taskMode;

    // ---- memory now ----
    card(dc, c0, L"MEMORY NOW");
    {
        const intel::MemoryAssessment& a = g_res.mem;
        const int tw = c0.right - c0.left - 2 * pad;
        if (!g_haveRes || !a.valid) text(dc, L"Start monitoring to see live memory data.", c0.left + pad, c0.top + S(36), tw, S(22), fBody, C_MUTED);
        else {
            COLORREF col = a.level >= intel::PressureLevel::High ? C_RED : a.level == intel::PressureLevel::Moderate ? C_AMBER : C_GREEN;
            text(dc, wfmt(L"Pressure: %ls  (score %.0f)", W8(intel::pressureName(a.level)).c_str(), a.score), c0.left + pad, c0.top + S(32), tw, S(28), fBody, col);
            int yy = c0.top + S(70);
            text(dc, wfmt(L"Available RAM  %.0f%%", a.availPct), c0.left + pad, yy, tw, S(18), fSmall, C_TEXT);
            bar(dc, RECT{c0.left + pad, yy + S(20), c0.right - pad, yy + S(32)}, a.availPct, C_GREEN);
            yy += S(44);
            text(dc, wfmt(L"Commit charge  %.0f%%", a.commitPct), c0.left + pad, yy, tw, S(18), fSmall, C_TEXT);
            bar(dc, RECT{c0.left + pad, yy + S(20), c0.right - pad, yy + S(32)}, a.commitPct, a.commitPct >= 85 ? C_AMBER : C_CYAN);
            yy += S(48);
            std::wstring why;
            for (size_t i = 0; i < a.reasons.size() && i < 3; ++i) why += L"• " + fromUtf8(a.reasons[i]) + L"\n";
            para(dc, why, c0.left + pad, yy, tw, S(80), fSmall, C_TEXT);
            text(dc, a.trendOk ? wfmt(L"Availability trend %+.0f MB/min", a.availTrendMbPerMin) : std::wstring(L"Availability trend: collecting..."), c0.left + pad, c0.bottom - S(26), tw, S(18), fSmall, C_MUTED);
        }
    }

    // ---- what Optimize Now will do ----
    card(dc, c1, L"WHAT OPTIMIZE NOW DOES");
    {
        const int tw = c1.right - c1.left - 2 * pad;
        const bool pressureNeeded = g_haveRes && g_res.mem.valid && g_res.mem.level >= intel::PressureLevel::Moderate;
        std::wstring t = wfmt(L"Mode: %ls\n%ls\n\n", wmode(mode), fromUtf8(intel::policyFor(mode).summary).c_str());
        if (mode == intel::TaskMode::Balanced) t += L"Balanced keeps normal Windows behaviour. Pick Gaming, Coding, Video Editing or Heavy Task above.\n";
        else {
            t += g_cfg.s.optIdle ? L"✔ Idle optional background apps: lower priority + efficiency mode (reversible).\n" : L"○ Idle apps: left alone.\n";
            t += !g_cfg.s.optRam ? L"○ Free RAM: off.\n" : pressureNeeded ? L"✔ Free RAM from idle background apps (memory pressure is Moderate or worse).\n"
                                                                          : L"✔ Free RAM - skipped while memory pressure is Low (Windows keeps spare RAM as cache).\n";
            t += g_cfg.s.optCache && g_pol.allowCacheTrim ? L"✔ Free the Windows file cache (asks first).\n" : L"○ File cache: off.\n";
            if (!g_cfg.s.autoDetect) t += L"\n⚠ Task Detection is OFF. QUADREST needs it to see which programs are running (names are read locally only). Turn it on from the Dashboard.\n";
        }
        t += L"\nYou approve every change before it is made. Never touched: the app in front of you, games, anti-cheat, system and security programs.";
        para(dc, t, c1.left + pad, c1.top + S(32), tw, c1.bottom - c1.top - S(38), fSmall, C_TEXT);
    }

    // ---- result ----
    card(dc, c2, g_sessionRunning ? L"ACTIVE - changes in effect" : L"LAST RESULT");
    {
        const int tw = c2.right - c2.left - 2 * pad;
        std::wstring t;
        if (g_sessionRunning && g_ctl) t += wfmt(L"%u reversible change(s) active. Press Restore Defaults to undo them.\n\n", (unsigned)g_ctl->activeCount());
        if (!g_optNote.empty()) t += g_optNote + L"\n";
        if (!g_optCacheNote.empty()) t += g_optCacheNote + L"\n";
        if (g_autoReliefRuns) t += wfmt(L"\nAuto RAM relief: %u run(s), %.0f MB freed in total. ", g_autoReliefRuns, g_autoReliefFreedMb) + g_autoReliefNote + L"\n";
        if (t.empty()) t = L"Nothing run yet.\n\nChoose a mode, tick what you want, then press Optimize Now. The exact change list and an approval dialog come first.";
        if (g_haveSummary) t += L"\n" + g_sessionNote;
        para(dc, t, c2.left + pad, c2.top + S(32), tw, c2.bottom - c2.top - S(38), fSmall, C_TEXT);
    }
}
