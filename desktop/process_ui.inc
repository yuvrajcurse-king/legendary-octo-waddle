// QUADREST 0.8.0 - background process window: a page that lists running apps, shows whether they own a visible window,
// and lets the user close that window politely or, as a last resort, end the task. Windows-only code, included inside
// the anonymous namespace of main.cpp after remote_ui.inc.

enum { ID_PROC_REFRESH = 1300, ID_PROC_SORT, ID_PROC_SCOPE, ID_PROC_PREV, ID_PROC_NEXT,
       ID_PROC_CLOSE0 = 1400, ID_PROC_END0 = 1500 };

struct ProcEntry {
    std::wstring name;
    DWORD pid = 0;
    double cpuPct = 0, memMb = 0;
    bool foreground = false, protectedProc = false;
    HWND hwnd = nullptr;
    ULONGLONG created = 0;
};

std::vector<ProcEntry> g_procList;
std::unordered_map<DWORD, HWND> g_procWindows;
std::unique_ptr<ProcessSampler> g_procSampler;
int g_procPage = 0, g_procSort = 0;   // sort: 0 memory, 1 CPU, 2 name
bool g_procBgOnly = false;
ULONGLONG g_procLastRefresh = 0;

ULONGLONG procFileTime(const FILETIME& f) { return ((ULONGLONG)f.dwHighDateTime << 32) | f.dwLowDateTime; }

BOOL CALLBACK procWindowEnum(HWND h, LPARAM) {
    if (!IsWindowVisible(h)) return TRUE;
    if (GetWindow(h, GW_OWNER)) return TRUE;
    if (GetWindowTextLengthW(h) == 0) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid && g_procWindows.find(pid) == g_procWindows.end()) g_procWindows[pid] = h;
    return TRUE;
}

bool procIsProtected(const std::wstring& n, DWORD pid) {
    if (pid == GetCurrentProcessId()) return true;
    static const wchar_t* critical[] = {L"system", L"system idle process", L"csrss.exe", L"wininit.exe", L"services.exe", L"lsass.exe",
                                        L"smss.exe", L"winlogon.exe", L"svchost.exe", L"explorer.exe", L"dwm.exe", L"fontdrvhost.exe",
                                        L"audiodg.exe", L"quadrest.exe"};
    for (const wchar_t* c : critical) if (n == c) return true;
    return false;
}

void refreshProcesses() {
    if (!g_procSampler) {
        g_procSampler = std::make_unique<ProcessSampler>(g_mon.hardware().logicalCores);
        g_procSampler->init();
    }
    bool fresh = false;
    g_procSampler->sample(fresh, 0);                                  // first pass only builds CPU baselines
    const std::vector<intel::ProcessInfo>& src = g_procSampler->sample(fresh, 0);

    g_procWindows.clear();
    EnumWindows(procWindowEnum, 0);

    g_procList.clear();
    g_procList.reserve(src.size());
    for (const auto& p : src) {
        if (g_procBgOnly && p.foreground) continue;
        ProcEntry e;
        e.name = fromUtf8(p.name);
        e.pid = p.pid;
        e.cpuPct = p.cpuPct;
        e.memMb = (double)p.workingSet / 1048576.0;
        e.foreground = p.foreground;
        e.created = p.created;
        auto w = g_procWindows.find(p.pid);
        if (w != g_procWindows.end()) e.hwnd = w->second;
        e.protectedProc = procIsProtected(e.name, p.pid);
        g_procList.push_back(std::move(e));
    }
    if (g_procSort == 0) std::stable_sort(g_procList.begin(), g_procList.end(), [](const ProcEntry& a, const ProcEntry& b) { return a.memMb > b.memMb; });
    else if (g_procSort == 1) std::stable_sort(g_procList.begin(), g_procList.end(), [](const ProcEntry& a, const ProcEntry& b) { return a.cpuPct > b.cpuPct; });
    else std::stable_sort(g_procList.begin(), g_procList.end(), [](const ProcEntry& a, const ProcEntry& b) { return a.name < b.name; });
    g_procLastRefresh = GetTickCount64();
}

void procCloseWindow(HWND hwnd, size_t idx) {
    if (idx >= g_procList.size()) return;
    const ProcEntry& e = g_procList[idx];
    if (!e.hwnd || !IsWindow(e.hwnd)) { MessageBoxW(hwnd, L"That process no longer has an open window.", L"QUADREST - Background processes", MB_OK | MB_ICONINFORMATION); return; }
    if (MessageBoxW(hwnd, wfmt(L"Close the window of %ls (PID %u)?\n\nWindows will ask the app to close politely. Nothing is forced and no file is touched.", e.name.c_str(), e.pid).c_str(),
                    L"QUADREST - Close window", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
    PostMessageW(e.hwnd, WM_CLOSE, 0, 0);
    logInfo(wfmt(L"Asked %ls (PID %u) to close its window", e.name.c_str(), e.pid));
}

void procEndTask(HWND hwnd, size_t idx) {
    if (idx >= g_procList.size()) return;
    const ProcEntry& e = g_procList[idx];
    if (e.protectedProc) { MessageBoxW(hwnd, L"QUADREST never ends Windows system, security or its own processes.", L"QUADREST - Background processes", MB_OK | MB_ICONWARNING); return; }
    if (MessageBoxW(hwnd, wfmt(L"Force-close %ls (PID %u)?\n\nUnsaved work in that app will be lost. Use this only if closing its window did not work.", e.name.c_str(), e.pid).c_str(),
                    L"QUADREST - End task", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
    HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, e.pid);
    if (!h) { MessageBoxW(hwnd, L"Windows did not allow QUADREST to open that process. It may already be gone or protected.", L"QUADREST - End task", MB_OK | MB_ICONWARNING); return; }
    FILETIME cr, ex, kr, us;
    const bool same = GetProcessTimes(h, &cr, &ex, &kr, &us) && procFileTime(cr) == e.created;
    const bool ok = same && TerminateProcess(h, 1) != 0;
    CloseHandle(h);
    if (ok) logInfo(wfmt(L"Ended %ls (PID %u) at the user's request", e.name.c_str(), e.pid));
    else MessageBoxW(hwnd, L"That process changed or could not be ended. Refresh the list and try again.", L"QUADREST - End task", MB_OK | MB_ICONWARNING);
    refreshProcesses();
    InvalidateRect(hwnd, nullptr, FALSE);
}

void paintProcessPage(HDC dc, int SW, int W, int H, int HH, int SB) {
    if (GetTickCount64() - g_procLastRefresh > 2000) refreshProcesses();
    const int m = S(24), gap = S(8), pad = S(18);
    const int x0 = SW + m, x1 = W - m, y0 = HH, bottom = H - SB - S(14);
    RECT cardRect = mk(x0, y0, x1, bottom);
    fillCard(dc, cardRect, S(16), C_BORDER);
    cardTitle(dc, cardRect, IC_WIN, C_ACC, L"Background Processes");

    const int l = x0 + pad, r = x1 - pad, span = r - l;
    int y = y0 + S(56);
    size_t windows = 0;
    for (const auto& p : g_procList) if (p.hwnd) ++windows;
    text(dc, wfmt(L"%u process(es), %u with a visible window. Close asks the app to exit; End task is a last resort.",
                  (unsigned)g_procList.size(), (unsigned)windows), l, y, span, S(20), fSmall, C_MUTED);
    y += S(28);

    const int rh = S(30);
    const int rows = std::max(1, (bottom - S(44) - (y + S(42) + S(24))) / rh);
    const int pages = std::max(1, (int)((g_procList.size() + (size_t)rows - 1) / (size_t)rows));
    if (g_procPage >= pages) g_procPage = pages - 1;

    const int cw = (span - 4 * gap) / 5;
    pushBtn(ID_PROC_REFRESH, mk(l, y, l + cw, y + S(32)), L"Refresh", true, false, 1);
    pushBtn(ID_PROC_SORT, mk(l + cw + gap, y, l + 2 * cw + gap, y + S(32)),
            g_procSort == 0 ? L"Sort: Memory" : g_procSort == 1 ? L"Sort: CPU" : L"Sort: Name", true, false, 1);
    pushBtn(ID_PROC_SCOPE, mk(l + 2 * cw + 2 * gap, y, l + 3 * cw + 2 * gap, y + S(32)),
            g_procBgOnly ? L"Show: Background" : L"Show: All", true, false, 1);
    pushBtn(ID_PROC_PREV, mk(l + 3 * cw + 3 * gap, y, l + 4 * cw + 3 * gap, y + S(32)), L"Previous", g_procPage > 0, false, 1);
    pushBtn(ID_PROC_NEXT, mk(l + 4 * cw + 4 * gap, y, r, y + S(32)), L"Next", g_procPage + 1 < pages, false, 1);
    for (int i = 0; i < 5; ++i) drawOneBtn(dc, g_btns[g_btns.size() - 5 + i]);
    y += S(42);

    const int headY = y;
    const int dataTop = headY + S(24);

    const int cPid = l + span * 38 / 100, cCpu = l + span * 47 / 100, cRam = l + span * 58 / 100, cWin = l + span * 70 / 100;
    text(dc, L"PROCESS", l, headY, cPid - l - gap, S(22), fHead, C_MUTED);
    text(dc, L"PID", cPid, headY, cCpu - cPid - gap, S(22), fHead, C_MUTED);
    text(dc, L"CPU", cCpu, headY, cRam - cCpu - gap, S(22), fHead, C_MUTED);
    text(dc, L"RAM", cRam, headY, cWin - cRam - gap, S(22), fHead, C_MUTED);
    text(dc, L"WINDOW / ACTIONS", cWin, headY, r - cWin, S(22), fHead, C_MUTED);

    const size_t start = (size_t)g_procPage * (size_t)rows;
    if (g_procList.empty()) text(dc, L"No processes to show.", l, dataTop + S(8), span, S(24), fBody, C_MUTED);
    for (int i = 0; i < rows && start + (size_t)i < g_procList.size(); ++i) {
        const ProcEntry& e = g_procList[start + (size_t)i];
        const int ry = dataTop + i * rh;
        if (i % 2 == 0) fillRect(dc, mk(l, ry, r, ry + rh), C_CARD2);
        const std::wstring label = e.foreground ? e.name + L"  (front)" : e.name;
        text(dc, label, l + gap, ry, cPid - l - 2 * gap, rh, fSmall, e.foreground ? C_ACC : C_TEXT, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        text(dc, std::to_wstring(e.pid), cPid, ry, cCpu - cPid - gap, rh, fSmall, C_MUTED, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
        text(dc, wfmt(L"%.1f%%", e.cpuPct), cCpu, ry, cRam - cCpu - gap, rh, fSmall, e.cpuPct >= 50 ? C_AMBER : C_MUTED, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
        text(dc, wfmt(L"%.0f MB", e.memMb), cRam, ry, cWin - cRam - gap, rh, fSmall, C_MUTED, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
        text(dc, e.protectedProc ? L"system" : e.hwnd ? L"open" : L"hidden", cWin, ry, S(52), rh, fSmall, e.hwnd ? C_GREEN : C_MUTED, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
        const int aw = (r - cWin - S(60)) / 2;
        pushBtn(ID_PROC_CLOSE0 + i, mk(cWin + S(56), ry + S(2), cWin + S(56) + aw, ry + rh - S(2)), L"Close",
                !e.protectedProc && e.hwnd != nullptr && IsWindow(e.hwnd), false, 1);
        pushBtn(ID_PROC_END0 + i, mk(cWin + S(60) + aw, ry + S(2), r, ry + rh - S(2)), L"End task", !e.protectedProc, false, 1);
        drawOneBtn(dc, g_btns[g_btns.size() - 2]);
        drawOneBtn(dc, g_btns.back());
    }
    text(dc, wfmt(L"Page %d of %d  \u2022  auto-refreshes every 2 seconds", g_procPage + 1, pages),
         l, bottom - S(30), span, S(20), fSmall, C_MUTED);
    (void)W;
    (void)HH;
}
