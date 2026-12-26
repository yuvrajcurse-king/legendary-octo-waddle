// QUADREST Phase 5 - "Insights" page: thermal forecast, profile suggestion, self-tuning, benchmark A/B, history reports.
// Included INSIDE the anonymous namespace of main.cpp, after adaptive_ui.inc.

// ---------------------------------------------------------------- persistence ----
void saveText(const std::filesystem::path& p, const std::string& s) { std::ofstream f(p, std::ios::binary | std::ios::trunc); if (f) f << s; }
std::string loadText(const std::filesystem::path& p) { return saas::readTextFile(p, 1 << 20); }

void loadInsightsState() {
    g_usage.parse(loadText(g_base / L"usage.tsv"));
    g_tuner.parse(loadText(g_base / L"tuner.tsv"));
    const unsigned bad = g_hist.parse(loadText(g_base / L"history.tsv"));
    logInfo(wfmt(L"Insights state loaded: %u session(s) in history (%u unreadable), %u tuner record(s), %.0f min of usage learned", (unsigned)g_hist.items.size(), bad, (unsigned)g_tuner.size(), g_usage.totalMinutes()));
}
void saveInsightsState() {
    saveText(g_base / L"history.tsv", g_hist.serialize());
    saveText(g_base / L"tuner.tsv", g_tuner.serialize());
    if (g_usage.dirty()) { saveText(g_base / L"usage.tsv", g_usage.serialize()); g_usage.markSaved(); }
}

// called by finishSession (adaptive_ui.inc)
void recordSessionResult(const adapt::SessionSummary& s) {
    reports::HistoryEntry e = reports::makeEntry((int64_t)saas::unixNow(), s, adapt::tierName(g_pol.tier), intel::modeName((intel::TaskMode)g_cfg.s.taskMode));
    int benchVerdict = -1;
    {
        std::lock_guard<std::mutex> lk(g_benchMx);
        if (g_benchCmp.valid && g_benchCmpAt >= g_sessionStartedAt) {            // a comparison made DURING / after this session
            e.benchOk = true; e.benchCpuPct = g_benchCmp.cpuPct; e.benchMemPct = g_benchCmp.memPct; e.benchVerdict = (int)g_benchCmp.overall; benchVerdict = e.benchVerdict;
        }
    }
    if (s.applied > 0) {
        g_hist.add(e);
        g_tuner.record({s.aff > 0, tuning::classify(s, benchVerdict)});
        rederivePolicy();                                                          // the tuner may now restrict this PC's policy
    }
    saveInsightsState();
}

// ---------------------------------------------------------------- feeding ----
void insightsTick(const intel::TelemetryPoint& tp) {
    g_fc.setLimit(g_pol.cpuLimits.highC);
    if (tp.cpuTempOk) g_fc.add(tp.t, tp.cpuTempC, tp.cpuTotal);
    for (auto& g : tp.gpus) if (!g.integratedLikely && g.tempOk) { g_fcGpu.setLimit(g_pol.gpuLimits.highC); g_fcGpu.add(tp.t, g.tempC, g.utilOk ? g.utilPct : tp.cpuTotal); break; }
    static double lastT = 0, lastSave = 0;
    if (g_res.detectionEnabled && lastT > 0 && tp.t > lastT) {
        SYSTEMTIME st; GetLocalTime(&st);
        g_usage.add((int)st.wDayOfWeek, (int)st.wHour, g_res.stableSuggestion, tp.t - lastT);
    }
    lastT = tp.t;
    if (tp.t - lastSave > 300) { lastSave = tp.t; if (g_usage.dirty()) saveInsightsState(); }
}

// ---------------------------------------------------------------- benchmark (worker thread) ----
void startBenchmark(HWND hwnd) {
    if (g_benchRunning) return;
    const bool hot = g_haveRes && g_res.cpuThermal.valid && g_res.cpuThermal.state == intel::ThermalState::High;
    bench::BenchPlan plan = bench::planBenchmark(g_hp, g_pol, g_pw, hot);
    if (!plan.allowed) { MessageBoxW(hwnd, fromUtf8(plan.reason).c_str(), L"QUADREST - benchmark", MB_OK | MB_ICONINFORMATION); return; }
    const bool isBaseline = !g_benchHaveBase;
    std::wstring msg = wfmt(L"The benchmark uses all %u logical processors for about %.0f seconds and then measures memory speed. Your PC will be busy and fans may spin up.\n\n%ls\n\nStart?",
                            plan.spec.threads, plan.spec.runs * plan.spec.secondsPerRun * 2 + 1,
                            isBaseline ? L"This run becomes the BASELINE. Apply a plan afterwards, then run it again to compare." : L"This run is compared with your baseline.");
    if (MessageBoxW(hwnd, msg.c_str(), L"QUADREST - benchmark", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    if (g_benchThread.joinable()) g_benchThread.join();
    g_benchCancel = false; g_benchRunning = true; g_benchProgress = L"starting...";
    g_benchThread = std::thread([hwnd, plan, isBaseline] {
        bench::BenchResult r = bench::runBenchmark(plan.spec, g_benchCancel, [hwnd](unsigned d, unsigned n) {
            { std::lock_guard<std::mutex> lk(g_benchMx); g_benchProgress = wfmt(L"run %u of %u done", d, n); }
            PostMessageW(hwnd, WM_APP + 1, 0, 0);
        });
        {
            std::lock_guard<std::mutex> lk(g_benchMx);
            if (r.ok()) {
                if (isBaseline) { g_benchBase = r; g_benchHaveBase = true; g_benchCmp = {}; g_benchProgress = L"baseline saved"; }
                else { g_benchLast = r; g_benchCmp = bench::compareBench(g_benchBase, r); g_benchCmpAt = nowSec(); g_benchProgress = L"compared with baseline"; }
                g_benchLastOk = true; g_benchLastResult = r;
            } else g_benchProgress = L"cancelled";
        }
        g_benchRunning = false;
        PostMessageW(hwnd, WM_APP + 1, 0, 0);
    });
}

void clearBaseline(HWND hwnd) {
    if (g_benchRunning) { g_benchCancel = true; }
    std::lock_guard<std::mutex> lk(g_benchMx);
    g_benchHaveBase = false; g_benchCmp = {}; g_benchProgress = L"baseline cleared";
    InvalidateRect(hwnd, nullptr, FALSE);
}

void stopBenchmarkThread() { g_benchCancel = true; if (g_benchThread.joinable()) g_benchThread.join(); }

// ---------------------------------------------------------------- actions ----
void applyIntelSettings();   // defined later in main.cpp
void useSuggestedMode(HWND hwnd) {
    if (forcedMode()) { MessageBoxW(hwnd, L"The task mode is set by your organization.", L"QUADREST", MB_OK | MB_ICONINFORMATION); return; }
    SYSTEMTIME st; GetLocalTime(&st);
    auto s = g_usage.suggest((int)st.wDayOfWeek, (int)st.wHour);
    if (!s.has) { MessageBoxW(hwnd, L"There is no suggestion for this time slot yet.", L"QUADREST", MB_OK | MB_ICONINFORMATION); return; }
    g_cfg.s.taskMode = (int)s.mode; g_cfg.save(); applyIntelSettings();
    logInfo(wfmt(L"Task mode set to %ls by the user (accepted the usage-based suggestion)", wmode(s.mode)));
    InvalidateRect(hwnd, nullptr, FALSE);
}

void exportReport(HWND hwnd, int kind /*0 csv 1 json 2 html*/) {
    if (!hasFeature(saas::Feature::AdvancedReports)) { showPremium(hwnd, saas::Feature::AdvancedReports); return; }
    if (g_hist.items.empty()) { MessageBoxW(hwnd, L"No sessions in the history yet. Apply a plan and end it with Restore Defaults first.", L"QUADREST", MB_OK | MB_ICONINFORMATION); return; }
    const wchar_t* ext[] = {L"csv", L"json", L"html"};
    const wchar_t* filt[] = {L"CSV files (*.csv)\0*.csv\0All files\0*.*\0", L"JSON files (*.json)\0*.json\0All files\0*.*\0", L"HTML files (*.html)\0*.html\0All files\0*.*\0"};
    SYSTEMTIME t; GetLocalTime(&t);
    wchar_t file[MAX_PATH];
    wcsncpy(file, wfmt(L"quadrest_report_%04d%02d%02d.%ls", t.wYear, t.wMonth, t.wDay, ext[kind]).c_str(), MAX_PATH - 1);
    file[MAX_PATH - 1] = 0;
    OPENFILENAMEW o{};
    o.lStructSize = sizeof o; o.hwndOwner = hwnd; o.lpstrFilter = filt[kind]; o.lpstrFile = file; o.nMaxFile = MAX_PATH; o.lpstrDefExt = ext[kind]; o.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&o)) return;
    const std::string data = kind == 0 ? reports::toCsv(g_hist.items) : kind == 1 ? reports::toJson(g_hist.items, kAppVersion) : reports::toHtml(g_hist.items, kAppVersion);
    std::ofstream f(std::filesystem::path(file), std::ios::binary);
    if (!f) { MessageBoxW(hwnd, L"Could not write the file.", L"QUADREST", MB_OK | MB_ICONERROR); return; }
    f << data;
    logInfo(wfmt(L"Exported performance report (%ls, %u session(s))", ext[kind], (unsigned)g_hist.items.size()));
}

// ---------------------------------------------------------------- page ----
enum { ID_BENCH = 60, ID_BENCH_CLEAR, ID_USE_SUGGEST, ID_REP_CSV, ID_REP_JSON, ID_REP_HTML };

void layoutInsightsButtons(int W) {
    (void)W;
    const int m = S(20), gap = S(8), w = S(160), h = S(36), y = S(112);
    SYSTEMTIME st; GetLocalTime(&st);
    const auto sug = g_usage.suggest((int)st.wDayOfWeek, (int)st.wHour);
    struct B { int id; std::wstring label; bool en; bool on; };
    std::vector<B> v = {
        {ID_BENCH, g_benchRunning ? L"Benchmark running..." : g_benchHaveBase ? L"Benchmark: compare" : L"Benchmark: baseline", !g_benchRunning, g_benchRunning},
        {ID_BENCH_CLEAR, L"Clear Baseline", g_benchHaveBase || g_benchRunning, false},
        {ID_USE_SUGGEST, L"Use Suggested Mode", sug.has && (int)sug.mode != g_cfg.s.taskMode && !forcedMode(), sug.has && (int)sug.mode != g_cfg.s.taskMode},
        {ID_REP_CSV, L"Report: CSV", !g_hist.items.empty(), false},
        {ID_REP_JSON, L"Report: JSON", !g_hist.items.empty(), false},
        {ID_REP_HTML, L"Report: HTML", !g_hist.items.empty(), false},
    };
    int x = m;
    for (auto& b : v) { Btn bt; bt.id = b.id; bt.r = RECT{x, y, x + w, y + h}; bt.label = b.label; bt.enabled = b.en; bt.on = b.on; g_btns.push_back(bt); x += w + gap; }
}

std::wstring forecastText(const char* label, const predict::ThermalForecast& f, bool haveSensor) {
    std::wstring t = fromUtf8(label) + L": ";
    if (!haveSensor) return t + L"no temperature sensor.\n";
    t += wfmt(L"now %.0f °C\n", f.nowC);
    if (!f.valid) return t + L"   " + fromUtf8(f.note) + L"\n";
    for (auto& p : f.points) t += wfmt(L"   in %.0f s: %.0f ± %.0f °C\n", p.afterSec, p.tempC, p.bandC);
    t += wfmt(L"   levels off near %.0f °C   (confidence %.0f %%)\n", f.steadyStateC, f.confidence * 100.0);
    if (f.limitReachable) t += wfmt(L"   ⚠ could reach %.0f °C in ~%.0f s if the load stays the same\n", f.limitC, f.secondsToLimit);
    return t;
}

void paintInsights(HDC dc, int W, int H) {
    const int m = S(20), gap = S(14), pad = S(16);
    const int y1 = S(160), ch = S(252), cw = (W - 2 * m - 2 * gap) / 3;
    auto cardRect = [&](int i) { return RECT{m + i * (cw + gap), y1, i == 2 ? W - m : m + i * (cw + gap) + cw, y1 + ch}; };
    const int tw = cw - 2 * pad;
    SYSTEMTIME st; GetLocalTime(&st);

    {   // thermal forecast
        RECT c = cardRect(0);
        card(dc, c, L"THERMAL FORECAST  (model, not a guarantee)");
        {
            std::wstring t = forecastText("CPU", g_fc.forecast(), g_hp.tel.cpuTemp);
            bool gpuSensor = false; for (auto& g : g_hp.gpus) if (!g.integrated && g.tempTelemetry) gpuSensor = true;
            if (gpuSensor) t += L"\n" + forecastText("GPU", g_fcGpu.forecast(), true);
            para(dc, t, c.left + pad, c.top + S(34), tw, c.bottom - c.top - S(40), fSmall, C_TEXT);
        }
    }
    {   // profile insight
        RECT c = cardRect(1);
        card(dc, c, L"PROFILE INSIGHT  (learned locally)");
        const auto sug = g_usage.suggest((int)st.wDayOfWeek, (int)st.wHour);
        static const wchar_t* dn[] = {L"Sunday", L"Monday", L"Tuesday", L"Wednesday", L"Thursday", L"Friday", L"Saturday"};
        std::wstring t = wfmt(L"Now: %ls, %02d:00\nCurrent mode: %ls\n\n", dn[st.wDayOfWeek % 7], (int)st.wHour, wmode((intel::TaskMode)g_cfg.s.taskMode));
        if (!g_cfg.s.autoDetect && g_usage.totalMinutes() < 1) t += L"Turn Task Detection ON and QUADREST learns, on this PC only, which mode you usually use at which time. No program names are stored.\n";
        else if (sug.has) t += wfmt(L"Suggestion: %ls\n%ls\n", wmode(sug.mode), fromUtf8(sug.reason).c_str());
        else t += fromUtf8(sug.reason) + L"\n";
        t += wfmt(L"\nLearned so far: %.0f minutes%ls.", g_usage.totalMinutes(), g_cfg.s.autoDetect ? L"" : L" (learning is paused while detection is OFF)");
        para(dc, t, c.left + pad, c.top + S(34), tw, c.bottom - c.top - S(40), fSmall, C_TEXT);
    }
    {   // self-tuning
        RECT c = cardRect(2);
        card(dc, c, L"SELF-TUNING  (can only make QUADREST more careful)");
        const auto d = g_tuner.decide();
        std::wstring t = wfmt(L"Sessions with measured results: %u\n\n", (unsigned)g_tuner.size());
        if (!d.any() && g_tuner.size() < 4) t += L"Not enough results yet. After a few sessions QUADREST checks whether its changes really helped on this PC and backs off where they did not.";
        else if (!d.any()) t += L"Your results look fine - no adjustment needed.";
        for (auto& r : d.reasons) t += L"• " + fromUtf8(r) + L"\n";
        para(dc, t, c.left + pad, c.top + S(34), tw, c.bottom - c.top - S(40), fSmall, d.any() ? C_AMBER : C_TEXT);
    }

    const int y2 = y1 + ch + gap, h2 = std::max(S(150), H - y2 - S(40));
    const int wl = (int)((W - 2 * m - gap) * 0.5);
    {   // benchmark
        RECT c{m, y2, m + wl, y2 + h2};
        card(dc, c, L"BENCHMARK A/B  (CPU + memory throughput while your PC runs normally)");
        std::wstring t;
        {
            std::lock_guard<std::mutex> lk(g_benchMx);
            t = wfmt(L"Baseline: %ls   |   Status: %ls\n", g_benchHaveBase ? wfmt(L"CPU %.0f Mops/s, memory %.0f MB/s", g_benchBase.cpuMedian(), g_benchBase.memMedian()).c_str() : L"none", g_benchProgress.empty() ? L"idle" : g_benchProgress.c_str());
            if (g_benchLastOk && !g_benchHaveBase) t += wfmt(L"Last run: CPU %.0f Mops/s, memory %.0f MB/s\n", g_benchLastResult.cpuMedian(), g_benchLastResult.memMedian());
            if (g_benchCmp.valid) {
                auto nm = [](adapt::Verdict v) { return v == adapt::Verdict::Better ? L"better" : v == adapt::Verdict::Worse ? L"worse" : L"no measurable change"; };
                t += wfmt(L"\nCompared with baseline:\n  CPU:    %+.1f %%  (noise ±%.1f %%)  %ls\n  Memory: %+.1f %%  (noise ±%.1f %%)  %ls\n", g_benchCmp.cpuPct, g_benchCmp.cpuNoisePct, nm(g_benchCmp.cpu), g_benchCmp.memPct, g_benchCmp.memNoisePct, nm(g_benchCmp.mem));
            }
        }
        t += L"\nHow to use: 1) Benchmark: baseline.  2) Build Plan + Apply on the Adaptive page.  3) Benchmark: compare.  The score is raw throughput, not FPS. Differences smaller than the noise or 3 % are reported as no change.";
        para(dc, t, c.left + pad, c.top + S(34), c.right - c.left - 2 * pad, c.bottom - c.top - S(40), fSmall, C_TEXT);
    }
    {   // report summary
        RECT c{m + wl + gap, y2, W - m, y2 + h2};
        card(dc, c, L"PERFORMANCE REPORT  (all sessions, measured)");
        const auto s = reports::summarize(g_hist.items);
        std::wstring t = fromUtf8(reports::honestSummaryText(s)) + L"\n\n";
        if (s.sessions) {
            t += wfmt(L"Available memory: %u better / %u same / %u worse\nMemory pressure: %u better / %u same / %u worse\nDisk latency: %u better / %u same / %u worse\n",
                      s.ram.better, s.ram.same, s.ram.worse, s.mem.better, s.mem.same, s.mem.worse, s.disk.better, s.disk.same, s.disk.worse);
            if (s.benchSessions) t += wfmt(L"Benchmark: %u better / %u worse (of %u compared)\n", s.benchBetter, s.benchWorse, s.benchSessions);
        }
        t += L"\nExports contain numbers and hardware class only - no program names.";
        para(dc, t, c.left + pad, c.top + S(34), c.right - c.left - 2 * pad, c.bottom - c.top - S(40), fSmall, C_TEXT);
    }
}
