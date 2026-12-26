// Health checks with saved history, and app-wide search. Included inside main.cpp's anonymous namespace.
std::vector<quadrest::diag::Finding> g_findings;
std::wstring g_query;

std::filesystem::path healthFile() { return Config::appDataDir() / L"health_history.txt"; }
void healthTick() {   // cheap; records only changes, so history never repeats itself
    static ULONGLONG last = 0;
    static std::string prev;
    if (last && GetTickCount64() - last < 10000) return;
    last = GetTickCount64();
    ULARGE_INTEGER freeB{}, total{};
    GetDiskFreeSpaceExW(L"C:\\", &freeB, &total, nullptr);
    MEMORYSTATUSEX m{}; m.dwLength = sizeof m; GlobalMemoryStatusEx(&m);
    g_findings = quadrest::diag::check(freeB.QuadPart, total.QuadPart, m.ullAvailPhys, m.ullTotalPhys);
    std::string key;
    for (auto& f : g_findings) key += f.title + "; ";
    if (key == prev) return;
    prev = key;
    SYSTEMTIME t; GetLocalTime(&t);
    char when[32]; snprintf(when, sizeof when, "%04d-%02d-%02d %02d:%02d  ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute);
    std::ofstream(healthFile(), std::ios::app) << when << (key.empty() ? "warnings cleared" : key) << "\n";
}
void paintHealthPage(HDC dc, int SW, int W, int H, int HH, int SB) {
    healthTick();
    const int x = SW + S(24), w = W - x - S(24);
    int y = HH + S(12);
    auto line = [&](const std::string& s, COLORREF c) {
        if (y + S(26) > H - SB) return;
        text(dc, fromUtf8(s.c_str()), x, y, w, S(24), fSmall, c, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        y += S(26);
    };
    if (g_findings.empty()) line("No low disk space (C:) or memory pressure warnings.", C_GREEN);
    for (auto& f : g_findings) { line(f.severity + ": " + f.title, C_ORANGE); line(f.evidence + ". " + f.action, C_TEXT); }
    y += S(12);
    line("History (newest first)", C_MUTED);
    std::ifstream in(healthFile());
    std::deque<std::string> rows;
    for (std::string s; std::getline(in, s);) { rows.push_front(s); if (rows.size() > 20) rows.pop_back(); }
    for (auto& s : rows) line(s, C_TEXT);
}
void paintSearchPage(HDC dc, int SW, int W, int H, int HH, int SB) {
    const int x = SW + S(24), w = W - x - S(24);
    int y = HH + S(12);
    fillCard(dc, mk(x, y, x + w, y + S(44)), S(12), C_ACC);
    text(dc, g_query.empty() ? L"Type to search pages, apps, startup entries, processes, security and network" : g_query + L"|", x + S(14), y, w - S(28), S(44), fHead, g_query.empty() ? C_MUTED : C_TEXT, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    y += S(56);
    if (g_query.empty()) return;
    auto low = [](std::wstring s) { for (auto& c : s) c = (wchar_t)towlower(c); return s; };
    const std::wstring q = low(g_query);
    static std::vector<SecRow> sec;
    static ULONGLONG last = 0;
    if (!g_swLoaded) swLoad();
    if (!last || GetTickCount64() - last > 15000) { sec = securityRows(); netRefresh(); last = GetTickCount64(); }
    auto hit = [&](const std::wstring& kind, const std::wstring& name, int page) {
        if (low(name).find(q) == std::wstring::npos || y + S(36) > H - SB) return;
        const RECT r = mk(x, y, x + w, y + S(34));
        fillCard(dc, r, S(8), g_hover == ID_NAV0 + page ? C_ACC : C_BORDER);
        text(dc, kind + L":  " + name, x + S(12), y, w - S(24), S(34), fSmall, C_TEXT, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
        hitArea(ID_NAV0 + page, r);
        y += S(38);
    };
    for (int i = 0; i < kNavCount; ++i) if (i != 9) hit(L"Page", kPageTitles[i], i);
    for (auto& r : sec) hit(L"Security", r.name, 12);
    for (auto& n : g_nets) hit(L"Network", n.name, 11);
    for (auto& a : g_apps) hit(L"App", a.name, 13);
    for (auto& a : g_startups) hit(L"Startup", a.name, 13);
    static std::vector<std::wstring> procs;
    static ULONGLONG ptime = 0;
    if (!ptime || GetTickCount64() - ptime > 5000) {
        ptime = GetTickCount64(); procs.clear();
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        PROCESSENTRY32W e{}; e.dwSize = sizeof e;
        if (snap != INVALID_HANDLE_VALUE) {
            for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e)) procs.push_back(e.szExeFile);
            CloseHandle(snap);
        }
    }
    for (auto& p : procs) hit(L"Process", p, 8);
}
