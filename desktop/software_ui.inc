// Software page: read-only list of installed desktop apps and registry startup entries.
struct AppRow { std::wstring name, a, b; };
std::vector<AppRow> g_apps, g_startups;
bool g_swStartup = false, g_swLoaded = false;
int g_swPage = 0;

std::wstring regStr(HKEY k, const wchar_t* sub, const wchar_t* name) {
    wchar_t buf[1024]{};
    DWORD size = sizeof buf - sizeof(wchar_t);
    return RegGetValueW(k, sub, name, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, buf, &size) == ERROR_SUCCESS ? std::wstring(buf) : std::wstring();
}
void swLoad() {
    g_apps.clear(); g_startups.clear();
    const std::pair<HKEY, REGSAM> roots[] = {{HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY}, {HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY}, {HKEY_CURRENT_USER, 0}};
    for (auto& [root, view] : roots) {
        HKEY k;
        if (RegOpenKeyExW(root, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall", 0, KEY_READ | view, &k) != ERROR_SUCCESS) continue;
        wchar_t sub[256];
        for (DWORD i = 0, n = 256; RegEnumKeyExW(k, i, sub, &n, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS; ++i, n = 256) {
            DWORD sys = 0, size = sizeof sys;
            RegGetValueW(k, sub, L"SystemComponent", RRF_RT_REG_DWORD, nullptr, &sys, &size);
            const std::wstring name = regStr(k, sub, L"DisplayName");
            if (name.empty() || sys || !regStr(k, sub, L"ParentKeyName").empty()) continue;
            g_apps.push_back({name, regStr(k, sub, L"DisplayVersion"), regStr(k, sub, L"Publisher")});
        }
        RegCloseKey(k);
    }
    auto less = [](const AppRow& x, const AppRow& y) { const int c = _wcsicmp(x.name.c_str(), y.name.c_str()); return c ? c < 0 : x.a < y.a; };
    std::sort(g_apps.begin(), g_apps.end(), less);
    g_apps.erase(std::unique(g_apps.begin(), g_apps.end(), [](const AppRow& x, const AppRow& y) { return x.name == y.name && x.a == y.a; }), g_apps.end());
    for (auto& [root, view] : roots) {
        HKEY k;
        if (RegOpenKeyExW(root, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_READ | view, &k) != ERROR_SUCCESS) continue;
        wchar_t name[256];
        for (DWORD i = 0, n = 256; RegEnumValueW(k, i, name, &n, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS; ++i, n = 256)
            g_startups.push_back({name, root == HKEY_CURRENT_USER ? L"This user" : L"All users", regStr(k, nullptr, name)});
        RegCloseKey(k);
    }
    std::sort(g_startups.begin(), g_startups.end(), less);
    g_startups.erase(std::unique(g_startups.begin(), g_startups.end(), [](const AppRow& x, const AppRow& y) { return x.name == y.name && x.a == y.a && x.b == y.b; }), g_startups.end());
    g_swLoaded = true;
}
void paintSoftwarePage(HDC dc, int SW, int W, int H, int HH, int SB) {
    if (!g_swLoaded) swLoad();
    const int x = SW + S(24), w = W - x - S(24);
    int y = HH + S(12);
    const auto& list = g_swStartup ? g_startups : g_apps;
    const int per = std::max(1, (int)((H - SB - y - S(84)) / S(28)));
    const int pages = std::max(1, ((int)list.size() + per - 1) / per);
    g_swPage = std::clamp(g_swPage, 0, pages - 1);
    const size_t b0 = g_btns.size();
    pushBtn(ID_SW_APPS, mk(x, y, x + S(150), y + S(36)), L"Installed apps", true, !g_swStartup);
    pushBtn(ID_SW_START, mk(x + S(160), y, x + S(310), y + S(36)), L"Startup apps", true, g_swStartup);
    pushBtn(ID_SW_PREV, mk(x + S(330), y, x + S(420), y + S(36)), L"Previous", g_swPage > 0);
    pushBtn(ID_SW_NEXT, mk(x + S(430), y, x + S(520), y + S(36)), L"Next", g_swPage + 1 < pages);
    pushBtn(ID_SW_REFRESH, mk(x + S(530), y, x + S(620), y + S(36)), L"Refresh", true);
    drawButtonsFrom(dc, b0);
    text(dc, wfmt(L"%u items, page %d of %d", (unsigned)list.size(), g_swPage + 1, pages), x + S(636), y, w - S(636), S(36), fSmall, C_MUTED, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    y += S(48);
    const int c1 = w * 45 / 100, c2 = w * 18 / 100;
    auto row = [&](const std::wstring& a, const std::wstring& b, const std::wstring& c, COLORREF col) {
        const UINT f = DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX;
        text(dc, a, x, y, c1 - S(10), S(26), fSmall, col, f);
        text(dc, b, x + c1, y, c2 - S(10), S(26), fSmall, col, f);
        text(dc, c, x + c1 + c2, y, w - c1 - c2, S(26), fSmall, col, f);
        y += S(28);
    };
    row(L"Name", g_swStartup ? L"Applies to" : L"Version", g_swStartup ? L"Command" : L"Publisher", C_MUTED);
    for (int i = g_swPage * per; i < (int)list.size() && i < (g_swPage + 1) * per; ++i) row(list[i].name, list[i].a, list[i].b, C_TEXT);
}
