// AdsJumbo banner in WebView2 (https://adsjumbo.com/sdk, "Win32 C++"). Free edition, after consent, all pages.
#ifdef QUADREST_ADS
#include "ads_id.h"
#include <wrl.h>
#include <WebView2.h>
using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;
constexpr UINT IDM_ADS = 0x1FF0;
ComPtr<ICoreWebView2Controller> g_adCtl;
ComPtr<ICoreWebView2> g_adView;
bool g_adLoaded = false, g_adBusy = false;
HWND g_adWnd = nullptr;

std::wstring adData() { wchar_t p[MAX_PATH] = {0}; GetEnvironmentVariableW(L"LOCALAPPDATA", p, MAX_PATH); return std::wstring(p) + L"\\QUADREST"; }
std::wstring adText(const std::wstring& path) { std::wifstream f(std::filesystem::path{path}); std::wstring s; f >> s; return s; }
std::wstring adUrl() {
    wchar_t p[MAX_PATH] = {0}; GetModuleFileNameW(nullptr, p, MAX_PATH);
    std::wstring id = QUADREST_ADS_APP_ID;   // built in; adsid.txt is only a fallback for testing
    if (id.empty()) id = adText((std::filesystem::path(p).parent_path() / L"adsid.txt").wstring());
    if (id.empty() || !std::all_of(id.begin(), id.end(), [](wchar_t c) { return iswalnum(c) || c == L'-' || c == L'_'; })) return L"";
    return L"https://adsjumbo.com/ad.php?size=728x90&app=" + id;
}
bool adsAllowed() { return g_lic.effective == saas::Edition::Free && adText(adData() + L"\\ads_consent") == L"yes"; }
int adsHeight() { return g_adLoaded && adsAllowed() ? MulDiv(90, GetDpiForWindow(g_adWnd), 96) : 0; }
void adsLayout() {
    if (!g_adCtl) return;
    RECT c; GetClientRect(g_adWnd, &c);
    const int w = MulDiv(728, GetDpiForWindow(g_adWnd), 96), h = adsHeight();
    const bool show = h > 0 && c.right >= w && !IsIconic(g_adWnd);
    if (show) g_adCtl->put_Bounds(RECT{(c.right - w) / 2, c.bottom - h, (c.right + w) / 2, c.bottom});
    g_adCtl->put_IsVisible(show);
    InvalidateRect(g_adWnd, nullptr, FALSE);
}
void adsStart() {
    const std::wstring url = adUrl();
    if (g_adBusy || g_adCtl || url.empty() || !adsAllowed()) return;
    g_adBusy = true;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(nullptr, (adData() + L"\\webview2").c_str(), nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>([url](HRESULT r, ICoreWebView2Environment* env) -> HRESULT {
            if (FAILED(r) || !env) { g_adBusy = false; return S_OK; }
            env->CreateCoreWebView2Controller(g_adWnd, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>([url](HRESULT r2, ICoreWebView2Controller* ctl) -> HRESULT {
                g_adBusy = false;
                if (FAILED(r2) || !ctl) return S_OK;
                g_adCtl = ctl; ctl->get_CoreWebView2(&g_adView); ctl->put_IsVisible(FALSE);
                EventRegistrationToken t;
                g_adView->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>([](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* a) -> HRESULT {
                    a->put_Handled(TRUE);
                    LPWSTR u = nullptr;
                    if (SUCCEEDED(a->get_Uri(&u)) && u) {
                        if (!wcsncmp(u, L"https://", 8) || !wcsncmp(u, L"http://", 7)) ShellExecuteW(nullptr, L"open", u, nullptr, nullptr, SW_SHOWNORMAL);
                        CoTaskMemFree(u);
                    }
                    return S_OK;
                }).Get(), &t);
                g_adView->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>([](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* a) -> HRESULT {
                    LPWSTR j = nullptr;
                    if (SUCCEEDED(a->get_WebMessageAsJson(&j)) && j) {
                        if (wcsstr(j, L"noad")) g_adLoaded = false; else if (wcsstr(j, L"loaded")) g_adLoaded = true;
                        CoTaskMemFree(j);
                        adsLayout();
                    }
                    return S_OK;
                }).Get(), &t);
                g_adView->Navigate(url.c_str());
                return S_OK;
            }).Get());
            return S_OK;
        }).Get());
    if (FAILED(hr)) g_adBusy = false;
}
void adsAsk() {
    const bool yes = MessageBoxW(g_adWnd, L"The free edition can show banner ads from AdsJumbo.\n\nIf you agree, your PC connects to AdsJumbo, which may receive your IP address and device information (adsjumbo.com/privacypolicy).\n\nAllow ads? You can change this from the window's title-bar menu (Ad choices).",
        L"Ads and your privacy", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES;
    std::error_code ec; std::filesystem::create_directories(adData(), ec);
    std::wofstream(std::filesystem::path{adData() + L"\\ads_consent"}) << (yes ? L"yes" : L"no");
    adsStart(); adsLayout();
}
void CALLBACK adsTick(HWND, UINT, UINT_PTR, DWORD) {   // every 60 s: retry, or refresh only while visible
    if (!IsWindowVisible(g_adWnd) || IsIconic(g_adWnd)) return;
    if (!g_adCtl) adsStart(); else if (adsAllowed()) g_adView->Reload();
    adsLayout();
}
void adsInit(HWND hwnd) {
    g_adWnd = hwnd;
    if (adUrl().empty()) return;
    AppendMenuW(GetSystemMenu(hwnd, FALSE), MF_STRING, IDM_ADS, L"Ad choices...");
    SetTimer(hwnd, 0xAD5, 60000, adsTick);
    if (IsWindowVisible(hwnd) && g_lic.effective == saas::Edition::Free && adText(adData() + L"\\ads_consent").empty()) adsAsk(); else adsStart();
}
#else
int adsHeight() { return 0; }
void adsLayout() {}
void adsInit(HWND) {}
#endif
