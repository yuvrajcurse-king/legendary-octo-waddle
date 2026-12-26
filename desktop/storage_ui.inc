// Storage page: read-only scan of a folder the user picks. Included inside main.cpp's anonymous namespace.
std::atomic<bool> g_stStop{false}, g_stBusy{false};
std::atomic<uint64_t> g_stSeen{0};
std::mutex g_stLock;
std::shared_ptr<quadrest::storage::Result> g_stRes;

void storageScan(HWND hwnd) {
    if (g_stBusy) return;
    BROWSEINFOW bi{};
    bi.hwndOwner = hwnd; bi.lpszTitle = L"Choose a folder or drive to analyze (read-only)";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    PIDLIST_ABSOLUTE id = SHBrowseForFolderW(&bi);
    wchar_t path[MAX_PATH]{};
    const bool ok = id && SHGetPathFromIDListW(id, path);
    if (id) CoTaskMemFree(id);
    CoUninitialize();
    if (!ok) return;
    g_stStop = false; g_stSeen = 0; g_stBusy = true;
    std::thread([root = std::filesystem::path(path)] {
        try {
            auto r = std::make_shared<quadrest::storage::Result>(quadrest::storage::scan(root, g_stStop, g_stSeen));
            std::lock_guard<std::mutex> l(g_stLock); g_stRes = r;
        } catch (...) { logError(L"storage scan failed"); }
        g_stBusy = false;
        InvalidateRect(g_hwnd, nullptr, FALSE);
    }).detach();
    InvalidateRect(hwnd, nullptr, FALSE);
}

void paintStoragePage(HDC dc, int SW, int W, int /*H*/, int HH, int /*SB*/) {
    const int x = SW + S(24), w = W - x - S(24);
    int y = HH + S(12);
    pushBtn(ID_ST_SCAN, mk(x, y, x + S(170), y + S(38)), L"Choose folder & scan", !g_stBusy);
    pushBtn(ID_ST_CANCEL, mk(x + S(182), y, x + S(282), y + S(38)), L"Cancel", g_stBusy);
    drawButtonsFrom(dc, g_btns.size() - 2);
    std::shared_ptr<quadrest::storage::Result> r;
    { std::lock_guard<std::mutex> l(g_stLock); r = g_stRes; }
    auto gb = [](uint64_t n) { return n >= (1ull << 30) ? wfmt(L"%.2f GB", n / 1073741824.0) : wfmt(L"%.1f MB", n / 1048576.0); };
    std::wstring status = L"Read-only: nothing is ever deleted.";
    if (g_stBusy) status = wfmt(L"Scanning... %llu files", (unsigned long long)g_stSeen.load());
    else if (r) status = gb(r->bytes) + wfmt(L" in %llu files, %llu unreadable", (unsigned long long)r->files, (unsigned long long)r->errors) + L", duplicates waste " + gb(r->wasted) + (r->cancelled ? L" (cancelled, partial)" : L"");
    text(dc, status, x + S(300), y, w - S(300), S(38), fSmall, C_MUTED, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    if (!r) return;
    y += S(52);
    const int colW = (w - S(12)) / 2, cardH = S(270);
    auto card = [&](int col, int row, const wchar_t* title, const std::vector<std::pair<std::wstring, uint64_t>>& rows) {
        const int cx = x + col * (colW + S(12)), cy = y + row * (cardH + S(12));
        fillCard(dc, mk(cx, cy, cx + colW, cy + cardH), S(14), C_BORDER);
        text(dc, title, cx + S(14), cy + S(8), colW - S(28), S(24), fHead, C_TEXT);
        for (size_t i = 0; i < rows.size() && i < 9; ++i) {
            const int ry = cy + S(40) + (int)i * S(24);
            text(dc, rows[i].first, cx + S(14), ry, colW - S(128), S(22), fSmall, C_TEXT, DT_LEFT | DT_SINGLELINE | DT_PATH_ELLIPSIS | DT_NOPREFIX);
            text(dc, gb(rows[i].second), cx + colW - S(108), ry, S(94), S(22), fSmall, C_MUTED, DT_RIGHT | DT_SINGLELINE);
        }
    };
    std::vector<std::pair<std::wstring, uint64_t>> a, b, c, d;
    for (auto& i : r->folders) a.push_back({i.path.wstring(), i.size});
    for (auto& i : r->large) b.push_back({i.path.wstring(), i.size});
    for (auto& g : r->dups) c.push_back({wfmt(L"%u x ", (unsigned)g.size()) + g[0].path.filename().wstring(), g[0].size * (g.size() - 1)});
    for (auto& t : r->types) d.push_back({W8(t.first.c_str()), t.second});
    card(0, 0, L"Biggest folders", a);
    card(1, 0, L"Largest files", b);
    card(0, 1, L"Duplicates (1 MB+), space wasted", c);
    card(1, 1, L"File types", d);
}
