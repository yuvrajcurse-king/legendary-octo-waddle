// Security page: read-only status checks. Nothing here changes any Windows setting. Unknown stays "Not available".
struct SecRow { std::wstring name, value; int level; };   // level: 1 good, -1 attention, 0 unknown

bool regDword(const wchar_t* key, const wchar_t* name, DWORD& out) {
    DWORD size = sizeof out;
    return RegGetValueW(HKEY_LOCAL_MACHINE, key, name, RRF_RT_REG_DWORD, nullptr, &out, &size) == ERROR_SUCCESS;
}
SecRow wscRow(const wchar_t* name, DWORD provider) {   // Windows Security Center (also covers third-party antivirus/firewall)
    using Fn = HRESULT(WINAPI*)(DWORD, int*);
    static HMODULE lib = LoadLibraryExW(L"wscapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    static Fn fn = lib ? reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(lib, "WscGetSecurityProviderHealth"))) : nullptr;
    int h = -1;
    if (!fn || fn(provider, &h) != S_OK) return {name, L"Not available", 0};
    if (h == 0) return {name, L"Good", 1};
    if (h == 1) return {name, L"Not monitored", 0};
    return {name, h == 3 ? L"Snoozed" : L"Needs attention", -1};
}
SecRow bitlockerRow() {   // shell property; readable without administrator rights on most systems
    SecRow row{L"Drive encryption (BitLocker, C:)", L"Not available", 0};
    using Fn = HRESULT(WINAPI*)(PCWSTR, PROPERTYKEY*);
    HMODULE lib = LoadLibraryExW(L"propsys.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    Fn key = lib ? reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(lib, "PSGetPropertyKeyFromName"))) : nullptr;
    const HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    PROPERTYKEY pk{};
    IShellItem2* item = nullptr;
    int v = 0;
    if (key && SUCCEEDED(key(L"System.Volume.BitLockerProtection", &pk)) && SUCCEEDED(SHCreateItemFromParsingName(L"C:\\", nullptr, IID_IShellItem2, reinterpret_cast<void**>(&item)))) {
        if (SUCCEEDED(item->GetInt32(pk, &v))) {
            if (v == 1) { row.value = L"On"; row.level = 1; }
            else if (v == 2) { row.value = L"Off"; row.level = -1; }
            else if (v == 3) row.value = L"Encrypting";
            else if (v == 4) row.value = L"Decrypting";
            else if (v == 5) { row.value = L"Suspended"; row.level = -1; }
        }
        item->Release();
    }
    if (SUCCEEDED(co)) CoUninitialize();
    if (lib) FreeLibrary(lib);
    return row;
}
std::vector<SecRow> securityRows() {
    std::vector<SecRow> v{wscRow(L"Antivirus", 0x4), wscRow(L"Firewall", 0x1), wscRow(L"Automatic updates", 0x2), wscRow(L"User Account Control", 0x20)};
    DWORD d = 0;
    if (regDword(L"SYSTEM\\CurrentControlSet\\Control\\SecureBoot\\State", L"UEFISecureBootEnabled", d)) v.push_back({L"Secure Boot", d ? L"On" : L"Off", d ? 1 : -1});
    else v.push_back({L"Secure Boot", L"Not available", 0});
    v.push_back(bitlockerRow());
    return v;
}
void paintSecurityPage(HDC dc, int SW, int W, int H, int HH, int SB) {
    static std::vector<SecRow> rows;
    static ULONGLONG last = 0;
    if (!last || GetTickCount64() - last > 15000) { rows = securityRows(); last = GetTickCount64(); }
    const int x = SW + S(24), w = W - x - S(24);
    int y = HH + S(12);
    text(dc, L"Read-only. QUADREST does not change any security setting.", x, y, w, S(24), fSmall, C_MUTED);
    y += S(34);
    for (auto& r : rows) {
        if (y + S(54) > H - SB) break;
        fillCard(dc, mk(x, y, x + w, y + S(54)), S(12), C_BORDER);
        text(dc, r.name, x + S(16), y, w / 2, S(54), fHead, C_TEXT, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
        text(dc, r.value, x + w / 2, y, w / 2 - S(16), S(54), fHead, r.level > 0 ? C_GREEN : r.level < 0 ? C_ORANGE : C_MUTED, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
        y += S(64);
    }
}
