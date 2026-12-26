// QUADREST 0.6.0 - the "Phone Remote" page. Included INSIDE the anonymous namespace of main.cpp
// after remote_server.inc. Drawing + the small action functions the buttons call.

void remoteToggle(HWND hwnd) {
    if (!g_cfg.s.remoteEnabled) {
        if (MessageBoxW(hwnd, L"Turn on Phone Remote?\n\nYour phone will be able to see live CPU / RAM / GPU / temperature and switch the task mode while it is on the SAME Wi-Fi and knows the PIN. Nothing leaves your home network, and it cannot apply optimizations.\n\nWindows may ask to allow QUADREST on private networks - choose Allow.",
                        L"QUADREST Phone Remote", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    }
    g_cfg.s.remoteEnabled = !g_cfg.s.remoteEnabled;
    g_cfg.save();
    remoteApply(hwnd);
    InvalidateRect(hwnd, nullptr, FALSE);
}
void remoteToggleControl(HWND hwnd) {
    g_cfg.s.remoteControl = !g_cfg.s.remoteControl;
    g_cfg.save();
    g_rb.ctl = g_cfg.s.remoteControl;
    logInfo(g_cfg.s.remoteControl ? L"Phone control allowed by the user" : L"Phone is now view-only (control switched off by the user)");
    remotePublish();
    InvalidateRect(hwnd, nullptr, FALSE);
}
void remoteNewPin(HWND hwnd) {
    if (MessageBoxW(hwnd, L"Create a new PIN?\n\nEvery phone that is paired now will have to enter the new PIN.", L"QUADREST Phone Remote", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    g_cfg.s.remotePin = newPin();
    g_cfg.save();
    remotePinChanged();
    logInfo(L"Phone Remote PIN regenerated; all phones unpaired");
    InvalidateRect(hwnd, nullptr, FALSE);
}

struct PortDialog {
    HWND hwnd = nullptr, edit = nullptr;
    bool done = false;
    int result = 0;
} g_portDlg;

LRESULT CALLBACK portDlgProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    static HBRUSH bg = nullptr;
    switch (msg) {
    case WM_CREATE: {
        g_portDlg.hwnd = h;
        HINSTANCE inst = GetModuleHandleW(nullptr);
        HWND label = CreateWindowExW(0, L"STATIC", L"Listening port (1024 - 65535)", WS_CHILD | WS_VISIBLE | SS_LEFT, S(18), S(16), S(300), S(20), h, nullptr, inst, nullptr);
        g_portDlg.edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", std::to_wstring(g_cfg.s.remotePort).c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_NUMBER,
                                         S(18), S(42), S(300), S(26), h, (HMENU)(INT_PTR)1, inst, nullptr);
        HWND ok = CreateWindowExW(0, L"BUTTON", L"Use this port", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, S(18), S(80), S(144), S(30), h, (HMENU)(INT_PTR)2, inst, nullptr);
        HWND cancel = CreateWindowExW(0, L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, S(174), S(80), S(144), S(30), h, (HMENU)(INT_PTR)3, inst, nullptr);
        for (HWND c : {label, g_portDlg.edit, ok, cancel}) SendMessageW(c, WM_SETFONT, (WPARAM)fBody, TRUE);
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == 2) {
            wchar_t buf[32] = {0};
            GetWindowTextW(g_portDlg.edit, buf, 32);
            int p = -1;
            try { p = std::stoi(buf); } catch (...) { p = -1; }
            if (p < 1024 || p > 65535) { MessageBoxW(h, L"Enter a port between 1024 and 65535.", L"QUADREST Phone Remote", MB_OK | MB_ICONWARNING); return 0; }
            g_portDlg.result = p;
            g_portDlg.done = true;
            DestroyWindow(h);
            return 0;
        }
        if (LOWORD(wp) == 3) { g_portDlg.result = 0; g_portDlg.done = true; DestroyWindow(h); return 0; }
        break;
    case WM_CLOSE:
        g_portDlg.result = 0;
        g_portDlg.done = true;
        DestroyWindow(h);
        return 0;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)wp, C_TEXT);
        SetBkColor((HDC)wp, C_CARD);
        if (!bg) bg = CreateSolidBrush(C_CARD);
        return (LRESULT)bg;
    case WM_DESTROY:
        if (bg) { DeleteObject(bg); bg = nullptr; }
        g_portDlg.hwnd = nullptr;
        return 0;
    default:
        break;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

void remoteAskPort(HWND hwnd) {
    static bool registered = false;
    if (!registered) {
        static HBRUSH dlgBg = CreateSolidBrush(C_CARD);
        WNDCLASSW wc{};
        wc.lpfnWndProc = portDlgProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = dlgBg;
        wc.lpszClassName = L"QUADRESTPortDialog";
        registered = RegisterClassW(&wc) != 0;
    }
    if (!registered) { MessageBoxW(hwnd, L"Could not open the port dialog.", L"QUADREST Phone Remote", MB_OK | MB_ICONWARNING); return; }
    RECT pr{};
    GetWindowRect(hwnd, &pr);
    const int w = S(336), h = S(150);
    HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT, L"QUADRESTPortDialog", L"Change Phone Remote port", WS_POPUP | WS_CAPTION | WS_SYSMENU,
                               pr.left + ((pr.right - pr.left) - w) / 2, pr.top + ((pr.bottom - pr.top) - h) / 2, w, h, hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!dlg) { MessageBoxW(hwnd, L"Could not open the port dialog.", L"QUADREST Phone Remote", MB_OK | MB_ICONWARNING); return; }
    g_portDlg.done = false;
    g_portDlg.result = 0;
    EnableWindow(hwnd, FALSE);
    ShowWindow(dlg, SW_SHOW);
    SetFocus(g_portDlg.edit);
    SendMessageW(g_portDlg.edit, EM_SETSEL, 0, (LPARAM)-1);
    SetForegroundWindow(dlg);
    MSG msg;
    while (!g_portDlg.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(dlg, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    if (IsWindow(dlg)) DestroyWindow(dlg);
    EnableWindow(hwnd, TRUE);
    SetForegroundWindow(hwnd);
    if (g_portDlg.result > 0) remoteSetPort(hwnd, g_portDlg.result);
}

void paintRemotePage(HDC dc, int SW, int W, int H, int HH, int SB) {
    const int m = S(24), gap = S(14), pad = S(20);
    const int x0 = SW + m, x1 = W - m, y0 = HH, bottom = H - SB - S(14);
    const int wl = (x1 - x0 - gap) * 60 / 100;
    const bool on = g_cfg.s.remoteEnabled, running = g_rs.running;
    const int topH = S(378);
    RECT c = mk(x0, y0, x0 + wl, y0 + topH);
    fillCard(dc, c, S(16), C_BORDER);
    cardTitle(dc, c, IC_PHONE, C_ACC, L"Phone Remote");
    int y = c.top + S(54);
    const int l = c.left + pad, r = c.right - pad;
    settingRow(dc, l, r, y, L"Phone Remote", L"Serve the live dashboard on your Wi-Fi", ID_REMOTE_TOGGLE, on, true);
    y += S(58);
    std::wstring status; COLORREF sc = C_MUTED;
    if (running) { status = L"Running - open this address on your phone"; sc = C_GREEN; }
    else if (on && !g_rs.error.empty()) { status = g_rs.error; sc = C_RED; }
    else status = L"Off";
    text(dc, status, l, y, r - l, S(22), fSmall, sc, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    y += S(24);
    const std::wstring url = running ? remoteUrl() : std::wstring(L"http://-.-.-.-:") + std::to_wstring(g_cfg.s.remotePort);
    text(dc, url, l, y, r - l, S(46), fBig, running ? C_TEXT : C_MUTED, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    y += S(52);
    std::wstring pin = g_cfg.s.remotePin.size() == 6 ? g_cfg.s.remotePin : std::wstring(L"------");
    std::wstring spaced; for (size_t i = 0; i < pin.size(); ++i) { spaced += pin[i]; if (i + 1 < pin.size()) spaced += L' '; }
    text(dc, L"PIN", l, y + S(6), S(40), S(24), fSmall, C_MUTED);
    text(dc, running ? spaced : std::wstring(L"- - - - - -"), l + S(44), y, S(300), S(40), fBig, running ? C_ACC : C_MUTED, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
    y += S(52);
    const int bw = (r - l - 3 * S(8)) / 4;
    pushBtn(ID_REMOTE_COPY, mk(l, y, l + bw, y + S(36)), L"Copy address", running, false, 1);
    pushBtn(ID_REMOTE_PIN, mk(l + bw + S(8), y, l + 2 * bw + S(8), y + S(36)), L"New PIN", true, false, 1);
    pushBtn(ID_REMOTE_PORT, mk(l + 2 * bw + 2 * S(8), y, l + 3 * bw + 2 * S(8), y + S(36)), L"Change port", true, false, 1);
    pushBtn(ID_REMOTE_AUTOPORT, mk(l + 3 * bw + 3 * S(8), y, r, y + S(36)), L"Find free port", true, false, 1);
    drawOneBtn(dc, g_btns[g_btns.size() - 4]);
    drawOneBtn(dc, g_btns[g_btns.size() - 3]);
    drawOneBtn(dc, g_btns[g_btns.size() - 2]);
    drawOneBtn(dc, g_btns.back());
    y += S(46);
    settingRow(dc, l, r, y, L"Allow control from phone", L"Off = the phone can only watch", ID_REMOTE_CTL, g_cfg.s.remoteControl, true);
    y += S(46);
    text(dc, wfmt(L"Port %d - if it is busy, change it here and open the new address on your phone. New PIN loses pairing.", g_cfg.s.remotePort),
         l, y, r - l, S(22), fSmall, C_MUTED);

    RECT rc = mk(c.right + gap, y0, x1, y0 + topH);
    fillCard(dc, rc, S(16), C_BORDER);
    cardTitle(dc, rc, IC_SHIELD, C_GREEN, L"Connect & stay safe");
    para(dc, L"1.  Phone on the SAME Wi-Fi as this PC.\n2.  Open the address in the phone's browser.\n3.  Enter the PIN. Add the page to your home screen if you like.\n\nSafety:\n\u2022 Only devices on your local network can connect.\n\u2022 5 wrong PINs lock that device out for 5 minutes.\n\u2022 The phone can switch task mode, pause monitoring and restore defaults - it cannot apply optimizations.\n\u2022 Plain HTTP: use it on your own Wi-Fi, not on public hotspots.",
         rc.left + pad, rc.top + S(54), rc.right - rc.left - 2 * pad, rc.bottom - rc.top - S(64), fSmall, C_TEXT);

    // activity
    RECT ac = mk(x0, y0 + topH + gap, x1, std::max<int>(y0 + topH + gap + S(150), bottom));
    if (ac.bottom > bottom) ac.bottom = std::max<int>(bottom, ac.top + S(110));
    fillCard(dc, ac, S(16), C_BORDER);
    cardTitle(dc, ac, IC_PULSE, C_ACC, L"Phone activity");
    std::vector<RemoteServer::Dev> devs;
    { std::lock_guard<std::mutex> g(g_rs.devMu); devs = g_rs.devs; }
    int yy = ac.top + S(46);
    text(dc, running ? wfmt(L"%u phone(s) paired", (unsigned)g_gate.pairedCount()) : std::wstring(L"Remote is off"), ac.left + pad, yy, S(300), S(22), fBody, C_TEXT);
    const ULONGLONG nowT = GetTickCount64();
    std::wstring seen;
    for (auto& d : devs) seen += fromUtf8(d.ip) + wfmt(L" (%llus ago)    ", (unsigned long long)((nowT - d.tick) / 1000));
    text(dc, devs.empty() ? std::wstring(L"No phone has connected yet") : L"Seen: " + seen, ac.left + pad + S(300), yy, ac.right - ac.left - 2 * pad - S(300), S(22), fSmall, C_MUTED, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    yy += S(30);
    for (size_t i = 0; i < g_remoteLog.size() && yy + S(20) < ac.bottom - S(6); ++i, yy += S(20))
        text(dc, L"\u2022 " + g_remoteLog[i], ac.left + pad, yy, ac.right - ac.left - 2 * pad, S(20), fSmall, C_MUTED, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    if (g_remoteLog.empty()) text(dc, L"Pairings and commands from phones will appear here.", ac.left + pad, yy, ac.right - ac.left - 2 * pad, S(20), fSmall, C_MUTED);
    (void)H;
}
