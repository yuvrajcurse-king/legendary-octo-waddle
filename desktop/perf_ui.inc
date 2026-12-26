// QUADREST 0.7.0 - Performance page, network + battery sampling, performance alerts, tray icon, start-with-Windows.
// Included INSIDE the anonymous namespace of main.cpp after remote_ui.inc. Everything here is read-only monitoring or a user-switched convenience.

// ---------------------------------------------------------------- network ----
double g_netDown = 0, g_netUp = 0;     // bytes per second over all physical adapters that are up
bool g_netOk = false;
ULONGLONG g_netTick = 0;
uint64_t g_netIn = 0, g_netOut = 0;

void sampleNetwork() {
    MIB_IF_TABLE2* t = nullptr;
    uint64_t in = 0, out = 0;
    bool got = false;
    if (GetIfTable2(&t) == NO_ERROR && t) {
        got = true;
        for (ULONG i = 0; i < t->NumEntries; ++i) {
            const MIB_IF_ROW2& r = t->Table[i];
            if (r.OperStatus != IfOperStatusUp || r.Type == IF_TYPE_SOFTWARE_LOOPBACK || !r.InterfaceAndOperStatusFlags.HardwareInterface) continue;
            in += r.InOctets; out += r.OutOctets;
        }
        FreeMibTable(t);
    }
    const ULONGLONG now = GetTickCount64();
    if (got && g_netTick && now > g_netTick && in >= g_netIn && out >= g_netOut) {
        const double dt = (double)(now - g_netTick) / 1000.0;
        g_netDown = (double)(in - g_netIn) / dt; g_netUp = (double)(out - g_netOut) / dt; g_netOk = true;
    } else if (!got) { g_netOk = false; g_netDown = g_netUp = 0; }
    if (got) { g_netTick = now; g_netIn = in; g_netOut = out; }
    pushHist(hNetDown, g_netOk ? g_netDown : 0);
    pushHist(hNetUp, g_netOk ? g_netUp : 0);
}

// ---------------------------------------------------------------- battery + power plan ----
struct PowerInfo { bool battery = false, ac = true; int pct = -1, secs = -1; std::wstring plan; } g_power;
int g_powerTick = 0;
void refreshPower() {
    SYSTEM_POWER_STATUS sps{};
    if (GetSystemPowerStatus(&sps)) {
        g_power.battery = sps.BatteryFlag != 128 && sps.BatteryFlag != 255;
        g_power.ac = sps.ACLineStatus == 1;
        g_power.pct = sps.BatteryLifePercent <= 100 ? (int)sps.BatteryLifePercent : -1;
        g_power.secs = sps.BatteryLifeTime != (DWORD)-1 ? (int)sps.BatteryLifeTime : -1;
    }
    GUID* g = nullptr;
    if (PowerGetActiveScheme(nullptr, &g) == ERROR_SUCCESS && g) {
        wchar_t buf[128] = {0};
        DWORD sz = sizeof buf;
        if (PowerReadFriendlyName(nullptr, g, nullptr, nullptr, reinterpret_cast<PUCHAR>(buf), &sz) == ERROR_SUCCESS) g_power.plan = buf;
        LocalFree(g);
    }
}

// ---------------------------------------------------------------- tray icon + alerts ----
constexpr UINT WM_TRAY = WM_APP + 30;
constexpr UINT WM_QUIT_REQ = WM_APP + 31;   // 0x801F = 32799 (used by installer/quadrest.nsi)
NOTIFYICONDATAW g_nid{};
bool g_trayOn = false, g_quitting = false, g_trayHinted = false;
intel::AlertEngine g_alertEng;

void trayAdd(HWND hwnd) {
    g_nid = NOTIFYICONDATAW{};
    g_nid.cbSize = sizeof g_nid; g_nid.hWnd = hwnd; g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAY;
    g_nid.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1));
    if (!g_nid.hIcon) g_nid.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy_s(g_nid.szTip, L"QUADREST - Monitor, Optimize, Perform");
    g_trayOn = Shell_NotifyIconW(NIM_ADD, &g_nid) != FALSE;
}
void trayRemove() { if (g_trayOn) { Shell_NotifyIconW(NIM_DELETE, &g_nid); g_trayOn = false; } }
void trayBalloon(const std::wstring& title, const std::wstring& msg, DWORD icon = NIIF_WARNING) {
    if (!g_trayOn) return;
    NOTIFYICONDATAW n = g_nid;
    n.uFlags = NIF_INFO;
    n.dwInfoFlags = icon;
    wcsncpy_s(n.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(n.szInfo, msg.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &n);
}
void showFromTray(HWND hwnd) { ShowWindow(hwnd, SW_SHOW); ShowWindow(hwnd, SW_RESTORE); SetForegroundWindow(hwnd); }
void trayMenu(HWND hwnd) {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, 1, L"Open QUADREST");
    AppendMenuW(m, MF_STRING, 2, g_running ? L"Pause monitoring" : L"Resume monitoring");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 3, L"Exit QUADREST");
    POINT pt; GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    const int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, 0, hwnd, nullptr);
    DestroyMenu(m);
    PostMessageW(hwnd, WM_NULL, 0, 0);
    if (cmd == 1) showFromTray(hwnd);
    else if (cmd == 2) { if (g_running) stopMonitoring(hwnd); else startMonitoring(hwnd); }
    else if (cmd == 3) { g_quitting = true; DestroyWindow(hwnd); }
}
#ifndef NIN_BALLOONUSERCLICK
#define NIN_BALLOONUSERCLICK (WM_USER + 5)
#endif
struct DriveFree { std::wstring root; double freePct = 100, freeGB = 1e9; };
std::vector<DriveFree> g_driveFree;
int g_driveTick = 0;
void refreshDriveFree() {   // live free space (the hardware list is read once at start-up)
    g_driveFree.clear();
    for (const auto& d : g_mon.hardware().drives) {
        ULARGE_INTEGER avail{}, total{}, freeB{};
        if (!GetDiskFreeSpaceExW(d.root.c_str(), &avail, &total, &freeB) || total.QuadPart == 0) continue;
        g_driveFree.push_back({d.root, 100.0 * (double)avail.QuadPart / (double)total.QuadPart, (double)avail.QuadPart / 1073741824.0});
    }
}
void raiseAlert(const intel::Alert& a) {
    SYSTEMTIME st; GetLocalTime(&st);
    const std::wstring w = fromUtf8(a.text);
    g_alerts.push_front(wfmt(L"%02d:%02d  ", st.wHour, st.wMinute) + w);
    while (g_alerts.size() > 6) g_alerts.pop_back();
    logWarn(L"[alert] " + w + L" - " + fromUtf8(a.advice));
    trayBalloon(L"QUADREST: something needs attention", w + L"\n" + fromUtf8(a.advice));
}
void alertsTick() {
    if (!g_cfg.s.alerts || !g_have) return;
    const bool tOk = g_cur.cpuTempOk || g_cur.gpuTempOk;
    const double tC = g_cur.cpuTempOk ? g_cur.cpuTempC : g_cur.gpuTempC;
    const double now = nowSec();
    for (const auto& a : g_alertEng.update(now, g_cur.cpuTotal, g_cur.ramLoadPct, tOk, tC, g_cur.diskOk, g_cur.diskActivePct)) raiseAlert(a);
    if (g_driveTick++ % 30 == 0) refreshDriveFree();
    intel::ExtraInputs x;
    const DriveFree* worst = nullptr;
    for (const auto& d : g_driveFree) {
        const bool low = d.freePct <= 8.0 || d.freeGB <= 5.0, wLow = worst && (worst->freePct <= 8.0 || worst->freeGB <= 5.0);
        if (!worst || (low && !wLow) || (low == wLow && d.freePct < worst->freePct)) worst = &d;
    }
    if (worst) { x.driveOk = true; x.minFreePct = worst->freePct; x.minFreeGB = worst->freeGB; x.driveName = toUtf8(worst->root.substr(0, 2)); }
    x.batteryOk = g_power.battery && g_power.pct >= 0; x.onBattery = !g_power.ac; x.batteryPct = g_power.pct;
    x.uptimeDays = (double)GetTickCount64() / 86400000.0;
    for (const auto& a : g_alertEng.updateExtra(now, x)) raiseAlert(a);
}
// The tray tooltip is the always-visible status light: hover the icon any time to see how the PC is doing.
void trayTip() {
    if (!g_trayOn) return;
    static std::wstring last;
    const SysState st = sysState();
    const intel::HealthScore hs = currentHealth();
    std::wstring t = std::wstring(L"QUADREST - ") + st.text;
    if (g_have) t += wfmt(L"\nCPU %.0f%%  RAM %.0f%%  Health %d", g_cur.cpuTotal, g_cur.ramLoadPct, hs.overall);
    if (!g_alerts.empty()) t += L"\n! " + g_alerts.front().substr(7);
    if (t == last) return;
    last = t;
    NOTIFYICONDATAW n = g_nid;
    n.uFlags = NIF_TIP;
    wcsncpy_s(n.szTip, t.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &n);
}

// ---------------------------------------------------------------- start with Windows ----
const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
// MSIX virtualizes HKCU writes, so a packaged build uses the manifest startupTask instead.
bool isPackaged() {
    using Fn = LONG(WINAPI*)(UINT32*, PWSTR);
    auto fn = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetCurrentPackageFullName")));
    UINT32 n = 0;
    return fn && fn(&n, nullptr) == ERROR_INSUFFICIENT_BUFFER;
}
bool startupEnabled() {
    if (isPackaged()) return false;   // state is owned by Windows Settings
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
    const bool on = RegQueryValueExW(k, L"QUADREST", nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
    RegCloseKey(k);
    return on;
}
void setStartup(bool on) {
    if (isPackaged()) { if (on) ShellExecuteW(nullptr, L"open", L"ms-settings:startupapps", nullptr, nullptr, SW_SHOWNORMAL); return; }
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
    if (on) {
        wchar_t p[MAX_PATH] = {0};
        GetModuleFileNameW(nullptr, p, MAX_PATH);
        const std::wstring v = L"\"" + std::wstring(p) + L"\" --tray";   // starts hidden in the notification area
        RegSetValueExW(k, L"QUADREST", 0, REG_SZ, reinterpret_cast<const BYTE*>(v.c_str()), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
    } else RegDeleteValueW(k, L"QUADREST");
    RegCloseKey(k);
}
void toggleStartup(HWND hwnd) { g_startup = !g_startup; setStartup(g_startup); g_startup = startupEnabled(); logInfo(g_startup ? L"Start with Windows: ON" : L"Start with Windows: OFF"); InvalidateRect(hwnd, nullptr, FALSE); }
void toggleAlerts(HWND hwnd) { g_cfg.s.alerts = !g_cfg.s.alerts; g_cfg.save(); g_alertEng.reset(); InvalidateRect(hwnd, nullptr, FALSE); }
bool alwaysOn() { return (g_startup || isPackaged()) && g_cfg.s.trayClose && g_cfg.s.alerts; }
// One switch for "keep watching my PC": starts with Windows (hidden), survives closing the window, and warns about problems.
void toggleAlwaysOn(HWND hwnd) {
    const bool on = !alwaysOn();
    g_startup = on; setStartup(on); g_startup = startupEnabled();
    g_cfg.s.trayClose = on;
    if (on) g_cfg.s.alerts = true;
    g_cfg.save();
    logInfo(on ? L"Always-on protection switched ON by the user" : L"Always-on protection switched OFF by the user");
    InvalidateRect(hwnd, nullptr, FALSE);
}
constexpr UINT WM_FIRSTRUN = WM_APP + 32;
void firstRunPrompt(HWND hwnd) {
    if (g_cfg.s.onboarded) return;
    g_cfg.s.onboarded = true;
    g_cfg.save();
    if (MessageBoxW(hwnd, L"Keep QUADREST always on?\n\n\u2022 It starts with Windows, quietly in the notification area\n\u2022 It keeps watching when you close this window\n\u2022 It tells you when something is wrong: high CPU / memory / heat, a nearly full drive, a low battery, or a PC that has not been restarted for weeks\n\nYour monitoring data stays on this PC. You can change this any time in Settings.",
                    L"QUADREST - always-on protection", MB_YESNO | MB_ICONQUESTION) == IDYES) toggleAlwaysOn(hwnd);
}
void toggleTrayClose(HWND hwnd) { g_cfg.s.trayClose = !g_cfg.s.trayClose; g_cfg.save(); InvalidateRect(hwnd, nullptr, FALSE); }
void setThemeIdx(HWND hwnd, int i) { g_cfg.s.theme = std::clamp(i, 0, 4); applyTheme(g_cfg.s.theme); g_cfg.save(); InvalidateRect(hwnd, nullptr, FALSE); }

// ---------------------------------------------------------------- Performance page ----
std::wstring rateText(double bps) { return formatBytes(bps) + L"/s"; }
double windowMax(const std::deque<double>& a, const std::deque<double>& b, size_t n, double floorV) {
    double m = floorV;
    for (size_t i = a.size() > n ? a.size() - n : 0; i < a.size(); ++i) m = std::max(m, a[i]);
    for (size_t i = b.size() > n ? b.size() - n : 0; i < b.size(); ++i) m = std::max(m, b[i]);
    return m;
}
void scoreBar(HDC dc, int x, int y, int w, const wchar_t* label, int v) {
    text(dc, label, x, y, S(70), S(22), fSmall, C_MUTED);
    const int bx = x + S(72), bw = w - S(72) - S(34);
    fillRR(dc, mk(bx, y + S(7), bx + bw, y + S(15)), S(8), C_CARD2, C_CARD2);
    const int fw = bw * std::clamp(v, 0, 100) / 100;
    if (fw > S(6)) fillRR(dc, mk(bx, y + S(7), bx + fw, y + S(15)), S(8), healthColor(v), healthColor(v));
    text(dc, wfmt(L"%d", v), x + w - S(30), y, S(30), S(22), fSmall, C_TEXT, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
}

void paintPerfPage(HDC dc, int SW, int W, int H, int HH, int SB) {
    const int m = S(24), gap = S(14), pad = S(18);
    const int x0 = SW + m, x1 = W - m, y0 = HH, bottom = H - SB - S(14);
    const int hA = std::clamp((bottom - y0 - gap) * 46 / 100, S(236), S(320)), wl = (x1 - x0 - gap) * 58 / 100;
    const Snapshot& s = g_cur;
    const HardwareInfo& hw = g_mon.hardware();

    {   // ---- CPU cores ----
        RECT c = mk(x0, y0, x0 + wl, y0 + hA);
        fillCard(dc, c, S(16), C_BORDER);
        cardTitle(dc, c, IC_CPU, C_BLUE, L"CPU Cores");
        double avg = g_have ? s.cpuTotal : 0;
        text(dc, g_have ? wfmt(L"%uC / %uT   \u2022   average %.0f%%%ls", hw.physicalCores, hw.logicalCores, avg, s.cpuClockOk ? wfmt(L"   \u2022   %.2f GHz", s.cpuMhz / 1000.0).c_str() : L"") : std::wstring(),
             c.left + S(180), c.top + S(12), c.right - c.left - S(196), S(26), fSmall, C_MUTED, DT_RIGHT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        const auto& pc = s.perCore;
        const int n = (int)pc.size();
        const int ax = c.left + pad, aw = c.right - c.left - 2 * pad, ay = c.top + S(52), ah = c.bottom - S(14) - ay;
        if (n == 0) text(dc, L"Per-core data is not available on this PC.", ax, ay, aw, S(24), fBody, C_MUTED);
        else {
            const int rows = n > 16 ? 2 : 1, perRow = (n + rows - 1) / rows, g2 = S(8);
            const int rowH = (ah - (rows - 1) * S(8)) / rows;
            const int barW = std::clamp((aw - (perRow - 1) * g2) / perRow, S(10), S(46));
            const int tw = perRow * barW + (perRow - 1) * g2, sx = ax + (aw - tw) / 2;
            for (int i = 0; i < n; ++i) {
                const int rr = i / perRow, cc = i % perRow;
                const int bx = sx + cc * (barW + g2), top = ay + rr * (rowH + S(8));
                const int by0 = top + S(18), by1 = top + rowH - S(18);
                const double v = std::clamp((double)pc[(size_t)i], 0.0, 100.0);
                fillRR(dc, mk(bx, by0, bx + barW, by1), S(8), C_CARD2, blend(C_CARD2, C_BORDER, 0.6));
                const int fh = (int)((by1 - by0) * v / 100.0);
                if (fh > S(4)) {
                    const COLORREF col = gaugeColor(v / 100.0);
                    gradRR(dc, mk(bx, by1 - fh, bx + barW, by1), S(8), blend(col, RGB(255, 255, 255), 0.25), blend(col, RGB(0, 0, 0), 0.15), col);
                }
                if (barW >= S(22)) text(dc, wfmt(L"%.0f", v), bx - S(6), top, barW + S(12), S(18), fSmall, C_TEXT, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
                text(dc, wfmt(L"%d", i), bx - S(6), by1 + S(1), barW + S(12), S(17), fSmall, C_MUTED, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
            }
        }
    }
    {   // ---- Health score ----
        RECT c = mk(x0 + wl + gap, y0, x1, y0 + hA);
        const intel::HealthScore hs = currentHealth();
        const COLORREF hc = g_have ? healthColor(hs.overall) : C_MUTED;
        fillCard(dc, c, S(16), blend(C_BORDER, hc, 0.4), hc, 0.07);
        cardTitle(dc, c, IC_SHIELD, hc, L"Health Score");
        const int alertsH = S(74);
        const int rh = c.bottom - c.top - S(54) - alertsH;
        const int thick = std::max(6, S(12));
        const int rad = std::clamp(rh / 2 - S(10), S(28), S(70));
        const int cx = c.left + pad + rad + thick, cy = c.top + S(54) + rh / 2;
        drawGauge(dc, cx, cy, rad, thick, g_have ? hs.overall / 100.0 : 0.0, hc);
        text(dc, g_have ? wfmt(L"%d", hs.overall) : std::wstring(L"--"), cx - rad, cy - S(24), rad * 2, S(34), fBig, C_TEXT, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
        text(dc, g_have ? W8(hs.verdict) : std::wstring(L"..."), cx - rad, cy + S(8), rad * 2, S(20), fSmall, hc, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
        const int bx = cx + rad + thick + S(16), bw = c.right - pad - bx;
        if (bw > S(110)) {
            const int step = std::min(S(30), rh / 4);
            int by = c.top + S(54) + (rh - 4 * step) / 2;
            scoreBar(dc, bx, by, bw, L"CPU", hs.cpu); by += step;
            scoreBar(dc, bx, by, bw, L"Memory", hs.memory); by += step;
            scoreBar(dc, bx, by, bw, L"Thermal", hs.thermal); by += step;
            scoreBar(dc, bx, by, bw, L"Storage", hs.storage);
        }
        const int ay = c.bottom - alertsH;
        fillRect(dc, mk(c.left + pad, ay, c.right - pad, ay + 1), C_BORDER);
        drawIcon(dc, IC_BULB, c.left + pad, ay + S(8), S(16), g_alerts.empty() ? C_GREEN : C_AMBER);
        text(dc, !g_cfg.s.alerts ? L"Alerts are off (Settings)" : g_alerts.empty() ? L"No alerts - everything looks fine" : L"Recent alerts", c.left + pad + S(24), ay + S(5), c.right - c.left - 2 * pad - S(24), S(22), fSmall, C_TEXT);
        for (size_t i = 0; i < g_alerts.size() && i < 2; ++i)
            text(dc, g_alerts[i], c.left + pad + S(24), ay + S(26) + (int)i * S(20), c.right - c.left - 2 * pad - S(24), S(20), fSmall, C_MUTED, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    }

    // ---- row B: disk | network | battery & power | memory & drives ----
    const int y1 = y0 + hA + gap, hB = std::max(S(200), bottom - y1), cw4 = (x1 - x0 - 3 * gap) / 4;
    auto col = [&](int i) { return mk(x0 + i * (cw4 + gap), y1, i == 3 ? x1 : x0 + i * (cw4 + gap) + cw4, y1 + hB); };
    const double now = hTime.empty() ? nowSec() : hTime.back(), t0 = now - 120.0;
    {   // disk
        RECT c = col(0);
        fillCard(dc, c, S(16), blend(C_BORDER, C_ORANGE, 0.3), C_ORANGE, 0.08);
        cardTitle(dc, c, IC_BARS, C_ORANGE, L"Disk");
        text(dc, s.diskOk ? wfmt(L"%.0f%%", s.diskActivePct) : std::wstring(L"N/A"), c.left + pad, c.top + S(46), c.right - c.left - 2 * pad, S(46), fBig, s.diskOk ? C_TEXT : C_MUTED);
        text(dc, s.diskOk ? L"active time" : L"no disk counters", c.left + pad, c.top + S(92), c.right - c.left - 2 * pad, S(20), fSmall, C_MUTED);
        if (s.diskOk) {
            text(dc, L"Read   " + rateText((double)s.diskReadBps), c.left + pad, c.top + S(116), c.right - c.left - 2 * pad, S(20), fSmall, C_TEXT);
            text(dc, L"Write  " + rateText((double)s.diskWriteBps), c.left + pad, c.top + S(136), c.right - c.left - 2 * pad, S(20), fSmall, C_TEXT);
            text(dc, wfmt(L"Latency  %.2f ms", s.diskLatencyMs), c.left + pad, c.top + S(156), c.right - c.left - 2 * pad, S(20), fSmall, C_TEXT);
        }
        RECT pr = mk(c.left + S(12), c.top + S(184), c.right - S(12), c.bottom - S(12));
        if (pr.bottom - pr.top > S(30) && s.diskOk) plotSeries(dc, pr, hDisk, 100, t0, now, C_ORANGE, 0.30, blend(C_CARD, C_ORANGE, 0.08), std::max(1, S(2)), true);
    }
    {   // network
        RECT c = col(1);
        fillCard(dc, c, S(16), blend(C_BORDER, C_CYAN, 0.3), C_CYAN, 0.08);
        cardTitle(dc, c, IC_PULSE, C_CYAN, L"Network");
        text(dc, g_netOk ? L"\u2193  " + rateText(g_netDown) : std::wstring(L"--"), c.left + pad, c.top + S(46), c.right - c.left - 2 * pad, S(36), fMid, g_netOk ? C_CYAN : C_MUTED);
        text(dc, g_netOk ? L"\u2191  " + rateText(g_netUp) : std::wstring(L"collecting..."), c.left + pad, c.top + S(82), c.right - c.left - 2 * pad, S(30), fMid, g_netOk ? C_ORANGE : C_MUTED);
        text(dc, L"all physical adapters", c.left + pad, c.top + S(116), c.right - c.left - 2 * pad, S(20), fSmall, C_MUTED);
        RECT pr = mk(c.left + S(12), c.top + S(150), c.right - S(12), c.bottom - S(12));
        if (pr.bottom - pr.top > S(30) && g_netOk) {
            const double ymax = windowMax(hNetDown, hNetUp, 120, 64.0 * 1024);
            plotSeries(dc, pr, hNetDown, ymax, t0, now, C_CYAN, 0.28, blend(C_CARD, C_CYAN, 0.08), std::max(1, S(2)), true);
            plotSeries(dc, pr, hNetUp, ymax, t0, now, C_ORANGE, 0.0, C_CARD, std::max(1, S(2)), true);
            text(dc, L"peak " + rateText(ymax), pr.left, pr.top - S(2), pr.right - pr.left, S(18), fSmall, C_MUTED, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
        }
    }
    {   // battery + power
        RECT c = col(2);
        const COLORREF bc = !g_power.battery ? C_GREEN : g_power.pct >= 50 ? C_GREEN : g_power.pct >= 20 ? C_AMBER : C_RED;
        fillCard(dc, c, S(16), blend(C_BORDER, bc, 0.3), bc, 0.08);
        cardTitle(dc, c, IC_BOLT, bc, L"Battery & Power");
        if (g_power.battery && g_power.pct >= 0) {
            text(dc, wfmt(L"%d%%", g_power.pct), c.left + pad, c.top + S(46), c.right - c.left - 2 * pad, S(46), fBig, C_TEXT);
            RECT bar = mk(c.left + pad, c.top + S(98), c.right - pad, c.top + S(110));
            fillRR(dc, bar, S(12), C_CARD2, C_CARD2);
            const int fw = (bar.right - bar.left) * g_power.pct / 100;
            if (fw > S(8)) fillRR(dc, mk(bar.left, bar.top, bar.left + fw, bar.bottom), S(12), bc, bc);
            text(dc, g_power.ac ? L"Plugged in / charging" : L"On battery", c.left + pad, c.top + S(120), c.right - c.left - 2 * pad, S(22), fBody, C_TEXT);
            if (!g_power.ac && g_power.secs > 0) text(dc, wfmt(L"About %dh %02dm left", g_power.secs / 3600, (g_power.secs / 60) % 60), c.left + pad, c.top + S(144), c.right - c.left - 2 * pad, S(20), fSmall, C_MUTED);
        } else {
            text(dc, L"Plugged in", c.left + pad, c.top + S(52), c.right - c.left - 2 * pad, S(34), fMid, C_GREEN);
            text(dc, L"No battery detected (desktop PC)", c.left + pad, c.top + S(90), c.right - c.left - 2 * pad, S(20), fSmall, C_MUTED);
        }
        fillRect(dc, mk(c.left + pad, c.top + S(176), c.right - pad, c.top + S(177)), C_BORDER);
        text(dc, L"Power plan", c.left + pad, c.top + S(186), c.right - c.left - 2 * pad, S(20), fSmall, C_MUTED);
        text(dc, g_power.plan.empty() ? std::wstring(L"--") : g_power.plan, c.left + pad, c.top + S(206), c.right - c.left - 2 * pad, S(26), fMid, C_TEXT, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        text(dc, uptimeText(), c.left + pad, c.top + S(240), c.right - c.left - 2 * pad, S(20), fSmall, C_MUTED);
    }
    {   // memory + drives
        RECT c = col(3);
        fillCard(dc, c, S(16), blend(C_BORDER, C_GREEN, 0.3), C_GREEN, 0.08);
        cardTitle(dc, c, IC_RAM, C_GREEN, L"Memory & Drives");
        const auto& tm = g_mon.topMemory();
        const uint64_t mx = tm.empty() ? 1 : tm[0].bytes;
        const int rw = c.right - c.left - 2 * pad;
        int yy = c.top + S(46);
        text(dc, L"Biggest memory users", c.left + pad, yy, rw, S(18), fSmall, C_MUTED);
        yy += S(22);
        for (size_t i = 0; i < tm.size() && i < 5 && yy + S(22) < c.bottom - S(80); ++i, yy += S(22)) {
            text(dc, tm[i].name, c.left + pad, yy, rw * 44 / 100, S(22), fSmall, C_TEXT);
            const int bx = c.left + pad + rw * 46 / 100, bwid = rw * 28 / 100;
            fillRR(dc, mk(bx, yy + S(7), bx + bwid, yy + S(15)), S(8), C_CARD2, C_CARD2);
            const int fw = (int)((double)bwid * (double)tm[i].bytes / (double)mx);
            if (fw > S(6)) fillRR(dc, mk(bx, yy + S(7), bx + fw, yy + S(15)), S(8), C_GREEN, C_GREEN);
            text(dc, gb(tm[i].bytes), bx + bwid + S(4), yy, rw * 26 / 100 - S(4), S(22), fSmall, C_MUTED, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
        }
        int dy = std::max<int>(yy + S(8), c.bottom - S(14) - (int)std::min<size_t>(hw.drives.size(), 3) * S(26) - S(24));
        text(dc, L"Drives (used)", c.left + pad, dy, rw, S(18), fSmall, C_MUTED);
        dy += S(22);
        for (size_t i = 0; i < hw.drives.size() && i < 3 && dy + S(22) < c.bottom - S(4); ++i, dy += S(26)) {
            const DriveInfo& d = hw.drives[i];
            const double used = d.total ? 1.0 - (double)d.freeBytes / (double)d.total : 0.0;
            text(dc, d.root.substr(0, 2) + L" " + d.kind, c.left + pad, dy, rw * 40 / 100, S(22), fSmall, C_TEXT);
            const int bx = c.left + pad + rw * 42 / 100, bwid = rw * 36 / 100;
            fillRR(dc, mk(bx, dy + S(7), bx + bwid, dy + S(15)), S(8), C_CARD2, C_CARD2);
            const int fw = (int)(bwid * used);
            if (fw > S(6)) fillRR(dc, mk(bx, dy + S(7), bx + fw, dy + S(15)), S(8), gaugeColor(std::max(0.0, (used - 0.5) / 0.5)), gaugeColor(std::max(0.0, (used - 0.5) / 0.5)));
            text(dc, wfmt(L"%.0f%%", used * 100.0), bx + bwid + S(4), dy, rw * 22 / 100 - S(4), S(22), fSmall, C_MUTED, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
        }
    }
}
