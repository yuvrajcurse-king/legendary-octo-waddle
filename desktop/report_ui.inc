// Export page: pick sections, preview, save. No user name, IP address, MAC address, file path or startup command is included.
const wchar_t* kRepSections[6] = {L"System", L"Hardware", L"Storage", L"Network", L"Security", L"Software"};
bool g_repOn[6] = {true, true, true, true, true, true};
std::vector<quadrest::report::Row> g_repRows;
bool g_repDirty = true;

void repBuild() {
    g_repRows.clear();
    auto u = [](const std::wstring& s) {
        const int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0, nullptr, nullptr);
        std::string o((size_t)n, '\0');
        if (n) WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), o.data(), n, nullptr, nullptr);
        return o;
    };
    auto add = [&](int sec, const std::string& name, const std::string& value) { g_repRows.push_back({u(kRepSections[sec]), name, value.empty() ? "Not available" : value}); };
    if (g_repOn[0]) {
        add(0, "Operating system", g_os.displayName()); add(0, "Version", g_os.displayVersion()); add(0, "Build", g_os.buildNumber);
        add(0, "Architecture", g_os.arch); add(0, "QUADREST version", "0.8.0");
        healthTick();
        for (auto& f : g_findings) add(0, "Health warning", f.title + " (" + f.evidence + ")");
        if (g_findings.empty()) add(0, "Health", "No low disk space or memory warnings");
    }
    if (g_repOn[1]) {
        const HardwareInfo& hw = g_mon.hardware();
        add(1, "CPU", u(hw.cpuName)); add(1, "Cores / threads", std::to_string(hw.physicalCores) + " / " + std::to_string(hw.logicalCores));
        add(1, "RAM", u(wfmt(L"%.1f GB", hw.ramTotal / 1073741824.0)));
        DISPLAY_DEVICEW d{}; d.cb = sizeof d;
        std::set<std::wstring> seen;
        for (DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &d, 0); ++i) if (seen.insert(d.DeviceString).second) add(1, "Display adapter", u(d.DeviceString));
    }
    if (g_repOn[2]) {
        const DWORD mask = GetLogicalDrives();
        for (int i = 0; i < 26; ++i) {
            if (!(mask & (1u << i))) continue;
            const wchar_t root[4] = {(wchar_t)(L'A' + i), L':', L'\\', 0};
            ULARGE_INTEGER freeB{}, total{};
            if (GetDriveTypeW(root) == DRIVE_FIXED && GetDiskFreeSpaceExW(root, &freeB, &total, nullptr))
                add(2, u(root), u(wfmt(L"%.1f GB free of %.1f GB", freeB.QuadPart / 1073741824.0, total.QuadPart / 1073741824.0)));
        }
    }
    if (g_repOn[3]) { netRefresh(); for (auto& n : g_nets) add(3, u(n.name), u(n.type + (n.up ? L", connected" : L", disconnected"))); }
    if (g_repOn[4]) for (auto& r : securityRows()) add(4, u(r.name), u(r.value));
    if (g_repOn[5]) { swLoad(); for (auto& a : g_apps) add(5, u(a.name), u(a.a)); }
    g_repDirty = false;
}
void repSave(HWND hwnd, int format) {
    repBuild();
    const wchar_t* ext[4] = {L"txt", L"json", L"html", L"csv"};
    wchar_t file[MAX_PATH]{};
    wcsncpy(file, (std::wstring(L"quadrest_report.") + ext[format]).c_str(), MAX_PATH - 1);
    OPENFILENAMEW o{};
    o.lStructSize = sizeof o; o.hwndOwner = hwnd; o.lpstrFile = file; o.nMaxFile = MAX_PATH; o.lpstrDefExt = ext[format];
    o.lpstrFilter = L"All files\0*.*\0"; o.Flags = OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&o)) return;
    std::ofstream out(std::filesystem::path(file), std::ios::binary);
    out << quadrest::report::render(g_repRows, (quadrest::report::Format)format);
    out.close();
    MessageBoxW(hwnd, out ? L"Report saved." : L"Could not save the report.", L"QUADREST", MB_OK | (out ? MB_ICONINFORMATION : MB_ICONWARNING));
}
void paintReportPage(HDC dc, int SW, int W, int H, int HH, int SB) {
    if (g_repDirty) repBuild();
    const int x = SW + S(24), w = W - x - S(24);
    int y = HH + S(12);
    const size_t b0 = g_btns.size();
    for (int i = 0; i < 6; ++i) pushBtn(ID_REP_SEC0 + i, mk(x + i * S(112), y, x + i * S(112) + S(104), y + S(36)), kRepSections[i], true, g_repOn[i]);
    const wchar_t* names[4] = {L"Save TXT", L"Save JSON", L"Save HTML", L"Save CSV"};
    for (int i = 0; i < 4; ++i) pushBtn(ID_REP_SAVE0 + i, mk(x + i * S(122), y + S(46), x + i * S(122) + S(114), y + S(82)), names[i], !g_repRows.empty());
    drawButtonsFrom(dc, b0);
    y += S(96);
    text(dc, L"Preview (first rows)", x, y, w, S(24), fHead, C_TEXT);
    y += S(30);
    for (auto& r : g_repRows) {
        if (y + S(22) > H - SB) break;
        text(dc, fromUtf8((r.section + "  |  " + r.name + ": " + r.value).c_str()), x, y, w, S(20), fSmall, C_MUTED, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        y += S(22);
    }
}
