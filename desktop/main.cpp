// QUADREST Phase 4 - native Windows dashboard (Win32 + GDI, no external dependencies).
// Monitoring + analysis by default. Active optimization exists only on the Adaptive page, only after an explicit approval, and is fully reversible.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#include <powrprof.h>
#include <windowsx.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cwctype>
#include <deque>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "core/config.h"
#include "core/logger.h"
#include "adaptive/hardware_detect.h"
#include "adaptive/policy.h"
#include "adaptive/session_report.h"
#include "bench/benchmark.h"
#include "predict/thermal_forecast.h"
#include "predict/usage_profile.h"
#include "reports/history.h"
#include "storage/analyzer.h"
#include "optimizer/safety_context.h"
#include "reports/system_report.h"
#include "diagnostics/checks.h"
#include <tlhelp32.h>
#include "tuning/adaptive_tuner.h"
#include "core/util.h"
#include "cpu/topology.h"
#include "intelligence/adapter.h"
#include "intelligence/analysis_json.h"
#include "intelligence/engine.h"
#include "intelligence/process_sampler.h"
#include "optimizer/controller.h"
#include "optimizer/journal.h"
#include "optimizer/win_backend.h"
#include "saas/fleet_policy.h"
#include "saas/license.h"
#include "saas/outbox.h"
#include "saas/vendor_key.h"
#include "intelligence/alerts.h"
#include "intelligence/health.h"
#include "saas/win_saas.h"
#include "remote/remote_proto.h"
#include "remote_page.h"
#include "scheduler/containment_planner.h"
#include "telemetry/export_json.h"
#include "telemetry/monitor.h"
#include "platform/os_info.h"

#ifdef _MSC_VER
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "dwmapi.lib")
#endif

using namespace quadrest;

namespace {

// ---- palette: deep navy + vivid accent (the accent and sidebar colours come from the selected theme, see shell_ui.inc) ----
constexpr COLORREF C_BG = RGB(8, 12, 20), C_CARD = RGB(19, 27, 41), C_CARD2 = RGB(12, 18, 29), C_BORDER = RGB(46, 60, 86);
constexpr COLORREF C_TEXT = RGB(242, 247, 255), C_MUTED = RGB(152, 166, 192), C_BLUE = RGB(40, 156, 255);
constexpr COLORREF C_CYAN = RGB(48, 190, 255), C_AMBER = RGB(255, 190, 20), C_RED = RGB(255, 88, 88), C_GREEN = RGB(50, 224, 128);
constexpr COLORREF C_PURPLE = RGB(170, 108, 255), C_ORANGE = RGB(255, 176, 30);
COLORREF C_ACC = RGB(36, 178, 255), C_SIDE_SEL = RGB(22, 72, 132), C_SIDE_TOP = RGB(10, 16, 28), C_SIDE_BOT = RGB(8, 46, 104);

constexpr UINT_PTR TIMER_MAIN = 1, TIMER_FIRST = 2;
constexpr size_t HIST = 7300;   // ~1 hour at the fastest (500 ms) sampling interval
enum { ID_START = 1, ID_STOP, ID_EXPORT, ID_INTERVAL, ID_LOG, ID_EXPORT_JSON, ID_VIEW, ID_MODE, ID_DETECT, ID_EXPORT_ANALYSIS };
int curInterval();   // defined in adaptive_ui.inc
double nowSec();     // defined in adaptive_ui.inc
saas::LicenseInfo g_lic; // defined early (used by hasFeature); also referenced by adaptive_ui.inc
bool hasFeature(saas::Feature) { return true; }   // QUADREST is free: every feature is available
void showPremium(HWND, saas::Feature) {}

int g_dpi = 96;
int S(int v) { return MulDiv(v, g_dpi, 96); }

HFONT fTitle, fBig, fHead, fBody, fSmall, fMid, fNav, fLogo;

SystemMonitor g_mon;
Config g_cfg;
Snapshot g_cur;
platform::OsInfo g_os;
bool g_have = false, g_running = false;
unsigned g_samples = 0;
std::deque<double> hCpu, hRam, hGpu, hDisk, hTemp, hTime, hNetDown, hNetUp;
bool g_startup = false;               // "Start with Windows" is currently registered
std::deque<std::wstring> g_alerts;   // recent performance alerts (newest first, UI thread only)   // hTime = nowSec() of each sample
std::vector<Snapshot> g_rec;

// ---- Phase 3: intelligence (advice only) ----
std::unique_ptr<TelemetryAdapter> g_adapter;
std::unique_ptr<ProcessSampler> g_procs;       // created lazily, only after the user switches Task Detection on
intel::IntelligenceEngine g_ai;
intel::AnalysisResult g_res;
bool g_haveRes = false;
int g_page = 0;                                // 0 = dashboard, 1 = intelligence, 2 = adaptive / optimization, 3 = insights, 4 = optimizer, 5 = phone remote / premium, 6 = settings
HWND g_hwnd = nullptr;
std::vector<intel::AnalysisResult> g_analysisLog;
unsigned g_analysisTick = 0;

struct Btn { int id; RECT r; std::wstring label; bool enabled; bool on = false; int style = 0; };   // style 0 = filled, 1 = outline; label "\x01" = custom-drawn hit area
std::vector<Btn> g_btns;
int g_hover = -1, g_down = -1;
int g_minW = 1100, g_minH = 790;
constexpr int kSS = 2;   // supersampling factor of the UI renderer

HFONT mkFont(int pt, int weight) {
    return CreateFontW(-MulDiv(pt, g_dpi, 72), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
}

COLORREF blend(COLORREF a, COLORREF b, double t) {
    auto m = [&](int x, int y) { return (int)(x + (y - x) * t); };
    return RGB(m(GetRValue(a), GetRValue(b)), m(GetGValue(a), GetGValue(b)), m(GetBValue(a), GetBValue(b)));
}
COLORREF loadColor(double p) { return p >= 90 ? C_RED : p >= 75 ? C_AMBER : C_CYAN; }

void fillRR(HDC dc, RECT r, int rad, COLORREF fill, COLORREF border) {
    HBRUSH b = CreateSolidBrush(fill);
    HPEN p = CreatePen(PS_SOLID, std::max(1, S(1)), border);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, rad, rad);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(b);
    DeleteObject(p);
}
// Rounded rectangle filled with a vertical gradient (top -> bottom) + a crisp border. Works inside shifted viewports too.
void gradRR(HDC dc, RECT r, int rad, COLORREF top, COLORREF bot, COLORREF border);
void fillRect(HDC dc, RECT r, COLORREF c);
void fillCard(HDC dc, RECT r, int rad, COLORREF border, COLORREF tint = 0, double tintAmt = 0.0);
void fillRect(HDC dc, RECT r, COLORREF c) {
    HBRUSH b = CreateSolidBrush(c);
    FillRect(dc, &r, b);
    DeleteObject(b);
}
void gradRR(HDC dc, RECT r, int rad, COLORREF top, COLORREF bot, COLORREF border) {
    POINT o{0, 0};
    GetViewportOrgEx(dc, &o);   // clip regions are in device units, so follow the viewport shift used by the older pages
    HRGN rg = CreateRoundRectRgn(r.left + o.x, r.top + o.y, r.right + o.x + 1, r.bottom + o.y + 1, rad, rad);
    SelectClipRgn(dc, rg);
    const int h = std::max(1, (int)(r.bottom - r.top)), step = std::max(2, h / 48);
    for (int y = 0; y < h; y += step) fillRect(dc, RECT{r.left, r.top + y, r.right, std::min<LONG>(r.bottom, r.top + y + step)}, blend(top, bot, (double)y / h));
    SelectClipRgn(dc, nullptr);
    DeleteObject(rg);
    HPEN p = CreatePen(PS_SOLID, std::max(1, S(1)), border);
    HGDIOBJ op = SelectObject(dc, p), ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
    RoundRect(dc, r.left, r.top, r.right, r.bottom, rad, rad);
    SelectObject(dc, op);
    SelectObject(dc, ob);
    DeleteObject(p);
}
void fillCard(HDC dc, RECT r, int rad, COLORREF border, COLORREF tint, double tintAmt) {
    COLORREF top = blend(C_CARD, RGB(255, 255, 255), 0.07), bot = blend(C_CARD, RGB(0, 0, 0), 0.32);
    if (tintAmt > 0) { top = blend(top, tint, tintAmt); bot = blend(bot, tint, tintAmt * 0.3); }
    gradRR(dc, r, rad, top, bot, border);
    // soft highlight along the top edge
    fillRect(dc, RECT{r.left + rad / 2, r.top + std::max(1, S(1)), r.right - rad / 2, r.top + 2 * std::max(1, S(1))}, blend(top, RGB(255, 255, 255), 0.10));
}
void text(HDC dc, const std::wstring& t, int x, int y, int w, int h, HFONT f, COLORREF c,
          UINT fl = DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS) {
    RECT r{x, y, x + w, y + h};
    SelectObject(dc, f);
    SetTextColor(dc, c);
    DrawTextW(dc, t.c_str(), (int)t.size(), &r, fl);
}

void card(HDC dc, RECT r, const wchar_t* title) {
    fillCard(dc, r, S(16), C_BORDER);
    text(dc, title, r.left + S(16), r.top + S(10), r.right - r.left - S(32), S(20), fHead, C_ACC);
}

void pushHist(std::deque<double>& d, double v) {
    d.push_back(v);
    while (d.size() > HIST) d.pop_front();
}

const wchar_t* wmode(intel::TaskMode m) {
    switch (m) {
    case intel::TaskMode::Gaming: return L"Gaming";
    case intel::TaskMode::Coding: return L"Coding";
    case intel::TaskMode::VideoEditing: return L"Video Editing";
    case intel::TaskMode::HeavyTask: return L"Heavy Task";
    default: return L"Balanced";
    }
}
std::wstring W8(const char* s) { return fromUtf8(s); }

std::wstring gb(uint64_t b) { return formatBytes((double)b); }


int paraH(HDC dc, const std::wstring& t, int w, HFONT f) {
    RECT r{0, 0, std::max(10, w), 0};
    SelectObject(dc, f);
    DrawTextW(dc, t.c_str(), (int)t.size(), &r, DT_LEFT | DT_WORDBREAK | DT_CALCRECT);
    return r.bottom - r.top;
}
void para(HDC dc, const std::wstring& t, int x, int y, int w, int h, HFONT f, COLORREF c) {
    RECT r{x, y, x + w, y + std::max(0, h)};
    SelectObject(dc, f);
    SetTextColor(dc, c);
    DrawTextW(dc, t.c_str(), (int)t.size(), &r, DT_LEFT | DT_WORDBREAK);
}
COLORREF sevColor(intel::Severity s) {
    switch (s) {
    case intel::Severity::Critical: return C_RED;
    case intel::Severity::Warning: return C_AMBER;
    case intel::Severity::Advice: return C_BLUE;
    default: return C_CYAN;
    }
}
COLORREF coreColor(intel::CoreState s) {
    switch (s) {
    case intel::CoreState::HighLoad: return C_RED;
    case intel::CoreState::ThermalPressure: return RGB(255, 120, 40);
    case intel::CoreState::Active: return C_CYAN;
    case intel::CoreState::Reserve: return C_GREEN;
    case intel::CoreState::Idle: return RGB(50, 70, 110);
    default: return RGB(35, 50, 85);
    }
}
std::wstring thermalLine(const wchar_t* label, const intel::ThermalAssessment& a) {
    if (a.state == intel::ThermalState::Unknown)
        return wfmt(L"%ls  %.0f \u00B0C   (collecting trend data)", label, a.tempC);
    return wfmt(L"%ls  %.0f \u00B0C   %+.1f \u00B0C/min   %ls   pressure %.0f", label, a.tempC, a.slopeCPerMin, W8(intel::thermalStateName(a.state)).c_str(), a.pressure);
}
std::wstring appName(const std::string& exe) {
    std::wstring w = fromUtf8(exe);
    if (w.size() > 4 && _wcsicmp(w.c_str() + w.size() - 4, L".exe") == 0) w.resize(w.size() - 4);
    return w;
}

void paintIntelligence(HDC dc, int W, int H) {
    const int m = S(20), gap = S(14);
    const int y = S(160), cw = (W - 2 * m - 3 * gap) / 4, ch = S(236), pad = S(16), tw = cw - 2 * pad;
    const intel::AnalysisResult& r = g_res;
    const intel::TaskMode mode = (intel::TaskMode)g_cfg.s.taskMode;
    auto cardRect = [&](int i) { return RECT{m + i * (cw + gap), y, i == 3 ? W - m : m + i * (cw + gap) + cw, y + ch}; };

    // ---- card 0: task + detection ----
    {
        RECT c = cardRect(0);
        card(dc, c, L"TASK MODE & DETECTION");
        text(dc, wfmt(L"Active mode: %ls", wmode(mode)), c.left + pad, c.top + S(32), tw, S(22), fBody, C_TEXT);
        para(dc, W8(intel::policyFor(mode).summary), c.left + pad, c.top + S(56), tw, S(54), fSmall, C_MUTED);
        int yy = c.top + S(112);
        if (!g_cfg.s.autoDetect) {
            text(dc, L"Detection: OFF", c.left + pad, yy, tw, S(20), fHead, C_AMBER);
            para(dc, L"QUADREST is not looking at your running programs. Turn detection on for profile suggestions and app-specific advice. Only program names are read, locally.", c.left + pad, yy + S(22), tw, c.bottom - yy - S(30), fSmall, C_MUTED);
        } else if (!g_haveRes || !r.detectionEnabled) {
            text(dc, L"Detection: ON - collecting...", c.left + pad, yy, tw, S(20), fHead, C_CYAN);
        } else {
            const bool has = r.stableSuggestion != intel::TaskMode::Balanced;
            text(dc, has ? wfmt(L"Suggested: %ls  (%.0f%%)", wmode(r.stableSuggestion), r.detection.confidence * 100.0) : std::wstring(L"Suggested: Balanced"),
                 c.left + pad, yy, tw, S(20), fHead, has ? C_GREEN : C_MUTED);
            std::wstring why;
            for (auto& x : r.detection.reasons) why += L"\u2022 " + fromUtf8(x.text) + L"\n";
            para(dc, why, c.left + pad, yy + S(22), tw, c.bottom - yy - S(30), fSmall, C_MUTED);
        }
    }
    // ---- card 1: CPU load distribution ----
    {
        RECT c = cardRect(1);
        card(dc, c, L"CPU LOAD DISTRIBUTION");
        const intel::LoadAssessment& a = r.cpu;
        if (!g_haveRes || !a.valid) {
            text(dc, L"Waiting for per-core data...", c.left + pad, c.top + S(36), tw, S(22), fBody, C_MUTED);
        } else {
            COLORREF pc = a.pattern == intel::LoadPattern::Saturated ? C_AMBER : C_CYAN;
            text(dc, W8(intel::loadPatternName(a.pattern)), c.left + pad, c.top + S(32), tw, S(24), fBody, pc);
            para(dc, W8(a.summary.c_str()), c.left + pad, c.top + S(58), tw, S(58), fSmall, C_MUTED);
            text(dc, wfmt(L"Busy %u | Idle %u | High %u | Reserve %u | Heat %u  (of %u)", a.busy, a.idle, a.highLoad, a.reserve, a.thermal, a.logical),
                 c.left + pad, c.top + S(118), tw, S(18), fSmall, C_TEXT);
            std::wstring l2 = wfmt(L"Imbalance %.0f%%", a.imbalance * 100.0);
            if (a.topologyKnown) l2 += wfmt(L"  |  %u cores  |  SMT contention %.0f%%%ls", a.physicalCores, a.smtContention * 100.0, a.hybrid ? L"  |  hybrid" : L"");
            text(dc, l2, c.left + pad, c.top + S(138), tw, S(18), fSmall, C_MUTED);
            // per-core state strip
            const int sq = S(13), sg = S(3);
            int perRow = std::max(1, (tw + sg) / (sq + sg));
            int x0 = c.left + pad, y0 = c.top + S(164);
            for (size_t i = 0; i < a.cores.size(); ++i) {
                int rx = x0 + (int)(i % (size_t)perRow) * (sq + sg), ry = y0 + (int)(i / (size_t)perRow) * (sq + sg);
                if (ry + sq > c.bottom - S(6)) break;
                fillRect(dc, RECT{rx, ry, rx + sq, ry + sq}, coreColor(a.cores[i].state));
            }
        }
    }
    // ---- card 2: thermal trend ----
    {
        RECT c = cardRect(2);
        card(dc, c, L"THERMAL TREND");
        int yy = c.top + S(32);
        auto block = [&](const std::wstring& line, const std::string& note, COLORREF col) {
            text(dc, line, c.left + pad, yy, tw, S(20), fSmall, col, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
            int h = std::min(S(34), paraH(dc, fromUtf8(note), tw, fSmall));
            para(dc, fromUtf8(note), c.left + pad, yy + S(20), tw, h, fSmall, C_MUTED);
            yy += S(22) + h + S(6);
        };
        if (!g_haveRes) {
            text(dc, L"Waiting for data...", c.left + pad, yy, tw, S(22), fBody, C_MUTED);
        } else {
            if (r.cpuThermal.valid) block(thermalLine(L"CPU", r.cpuThermal), r.cpuThermal.note, loadColor(r.cpuThermal.pressure));
            else block(L"CPU  temperature not exposed", "Run LibreHardwareMonitor (as admin) to enable CPU thermal analysis.", C_MUTED);
            int shown = 0;
            for (size_t i = 0; i < r.gpuThermal.size() && shown < 2; ++i)
                if (r.gpuThermal[i].a.valid) { block(thermalLine(wfmt(L"GPU %u", (unsigned)i).c_str(), r.gpuThermal[i].a), r.gpuThermal[i].a.note, loadColor(r.gpuThermal[i].a.pressure)); ++shown; }
            if (shown == 0 && !r.gpuThermal.empty()) block(L"GPU  temperature not exposed", "Vendor provider (NVML / ADL) or LibreHardwareMonitor needed.", C_MUTED);
        }
        para(dc, L"Trend = straight-line fit of the last ~90 s. An estimate, not a forecast.", c.left + pad, c.bottom - S(36), tw, S(30), fSmall, C_MUTED);
    }
    // ---- card 3: memory pressure ----
    {
        RECT c = cardRect(3);
        card(dc, c, L"MEMORY PRESSURE");
        const intel::MemoryAssessment& a = r.mem;
        if (!g_haveRes || !a.valid) {
            text(dc, L"Waiting for data...", c.left + pad, c.top + S(36), tw, S(22), fBody, C_MUTED);
        } else {
            COLORREF col = a.level >= intel::PressureLevel::High ? C_RED : a.level == intel::PressureLevel::Moderate ? C_AMBER : C_GREEN;
            text(dc, wfmt(L"%ls  (score %.0f)", W8(intel::pressureName(a.level)).c_str(), a.score), c.left + pad, c.top + S(32), tw, S(24), fBody, col);
            std::wstring why;
            for (size_t i = 0; i < a.reasons.size() && i < 3; ++i) why += L"\u2022 " + fromUtf8(a.reasons[i]) + L"\n";
            para(dc, why, c.left + pad, c.top + S(60), tw, S(112), fSmall, C_TEXT);
            text(dc, wfmt(L"Available %.0f%%  |  Commit %.0f%%", a.availPct, a.commitPct), c.left + pad, c.top + S(176), tw, S(18), fSmall, C_MUTED);
            text(dc, a.trendOk ? wfmt(L"Availability trend %+.0f MB/min", a.availTrendMbPerMin) : std::wstring(L"Availability trend: collecting..."), c.left + pad, c.top + S(194), tw, S(18), fSmall, C_MUTED);
        }
    }

    // ---- row 2: recommendations + top apps ----
    const int y2 = y + ch + gap, h2 = std::max(S(200), H - y2 - S(34)), totalW = W - 2 * m - gap, w1 = totalW * 64 / 100;
    {
        RECT c{m, y2, m + w1, y2 + h2};
        card(dc, c, L"RECOMMENDATIONS  (advice only - QUADREST does not change anything)");
        int yy = c.top + S(36);
        const int rw = c.right - c.left - 2 * pad;
        if (!g_haveRes) {
            text(dc, L"Waiting for first analysis...", c.left + pad, yy, rw, S(22), fBody, C_MUTED);
        } else if (r.recs.empty()) {
            text(dc, L"No findings - nothing stands out for this mode.", c.left + pad, yy, rw, S(22), fBody, C_GREEN);
            para(dc, L"Findings appear here when memory, CPU, GPU, storage or thermals need attention.", c.left + pad, yy + S(26), rw, S(40), fSmall, C_MUTED);
        } else {
            for (const auto& rec : r.recs) {
                std::wstring title = fromUtf8(rec.title), det = fromUtf8(rec.detail);
                int dh = std::min(paraH(dc, det, rw - S(14), fSmall), S(16) * 4);
                if (yy + S(22) + dh > c.bottom - S(6)) break;
                fillRect(dc, RECT{c.left + pad, yy + S(3), c.left + pad + S(4), yy + S(20) + dh}, sevColor(rec.severity));
                text(dc, title, c.left + pad + S(14), yy, rw - S(14), S(20), fHead, sevColor(rec.severity));
                para(dc, det, c.left + pad + S(14), yy + S(20), rw - S(14), dh, fSmall, C_TEXT);
                yy += S(22) + dh + S(8);
            }
        }
    }
    {
        RECT c{m + w1 + gap, y2, W - m, y2 + h2};
        card(dc, c, L"TOP APPS  (read locally, never exported)");
        const int rw = c.right - c.left - 2 * pad;
        int yy = c.top + S(36);
        if (!g_cfg.s.autoDetect) {
            para(dc, L"Detection is OFF, so QUADREST is not reading the list of running programs. Switch it on to see CPU / memory / GPU use per app and to get app-specific advice.", c.left + pad, yy, rw, S(90), fSmall, C_MUTED);
        } else if (!g_haveRes || r.topApps.empty()) {
            text(dc, L"Collecting...", c.left + pad, yy, rw, S(22), fSmall, C_MUTED);
        } else {
            for (const auto& a : r.topApps) {
                if (yy + S(40) > c.bottom) break;
                std::wstring nm = appName(a.name) + (a.count > 1 ? wfmt(L" (%u)", a.count) : std::wstring());
                if (a.foreground) nm += L"  [foreground]";
                if (a.info.isProtected) nm += L"  [protected]";
                text(dc, nm, c.left + pad, yy, rw, S(20), fSmall, C_TEXT);
                std::wstring st = wfmt(L"CPU %.0f%%   RAM %ls", a.cpuPct, gb(a.workingSet).c_str());
                if (a.gpuOk) st += wfmt(L"   GPU %.0f%%", a.gpuPct);
                text(dc, st, c.left + pad, yy + S(18), rw, S(18), fSmall, C_MUTED);
                yy += S(42);
            }
        }
    }
}

#include "adaptive_ui.inc"
#include "insights_ui.inc"
#include "optimizer_ui.inc"

#include "shell_ui.inc"
#include "storage_ui.inc"
#include "network_ui.inc"
#include "security_ui.inc"
#include "software_ui.inc"
#include "health_ui.inc"
#include "report_ui.inc"

#include "remote_server.inc"
#include "remote_ui.inc"
#include "process_ui.inc"
#include "perf_ui.inc"
#include "ads_webview.inc"

void runIntelligence();

void doSample(HWND hwnd) {
    try {
        g_cur = g_mon.sample();
        g_have = true;
        ++g_samples;
        pushHist(hCpu, g_cur.cpuTotal);
        pushHist(hRam, g_cur.ramLoadPct);
        pushHist(hGpu, g_cur.gpuLoadOk ? g_cur.gpuLoadPct : 0);
        pushHist(hDisk, g_cur.diskOk ? g_cur.diskActivePct : 0);
        pushHist(hTemp, g_cur.cpuTempOk ? g_cur.cpuTempC : (g_cur.gpuTempOk ? g_cur.gpuTempC : 0));
        pushHist(hTime, nowSec());
        sampleNetwork();
        if (g_powerTick++ % 10 == 0) refreshPower();
        if (g_rec.size() >= 20000) g_rec.erase(g_rec.begin(), g_rec.begin() + 1000);
        g_rec.push_back(g_cur);
        runIntelligence();
        alertsTick();
        trayTip();
        remotePublish();
        remoteFlushEvents();
    } catch (const std::exception& e) {
        logError(L"Sampling exception: " + std::wstring(e.what(), e.what() + strlen(e.what())));
    } catch (...) {
        logError(L"Sampling failed with unknown exception");
    }
    InvalidateRect(hwnd, nullptr, FALSE);
}

void startMonitoring(HWND hwnd) {
    if (g_running) return;
    g_mon.prime();
    SetTimer(hwnd, TIMER_MAIN, (UINT)curInterval(), nullptr);
    SetTimer(hwnd, TIMER_FIRST, 400, nullptr);
    g_running = true;
    logInfo(wfmt(L"Monitoring started (interval %d ms%ls)", curInterval(), g_cfg.s.adaptiveInterval ? L", chosen by the adaptive policy" : L""));
    InvalidateRect(hwnd, nullptr, FALSE);
}
void stopMonitoring(HWND hwnd) {
    if (!g_running) return;
    KillTimer(hwnd, TIMER_MAIN);
    KillTimer(hwnd, TIMER_FIRST);
    g_running = false;
    logInfo(L"Monitoring stopped");
    InvalidateRect(hwnd, nullptr, FALSE);
}

void exportCsv(HWND hwnd) {
    if (g_rec.empty()) {
        MessageBoxW(hwnd, L"No samples recorded yet. Start monitoring first.", L"QUADREST", MB_OK | MB_ICONINFORMATION);
        return;
    }
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t file[MAX_PATH];
    wcsncpy(file, wfmt(L"quadrest_session_%04d%02d%02d_%02d%02d%02d.csv", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond).c_str(), MAX_PATH - 1);
    file[MAX_PATH - 1] = 0;
    OPENFILENAMEW o{};
    o.lStructSize = sizeof o;
    o.hwndOwner = hwnd;
    o.lpstrFilter = L"CSV files (*.csv)\0*.csv\0All files\0*.*\0";
    o.lpstrFile = file;
    o.nMaxFile = MAX_PATH;
    o.lpstrDefExt = L"csv";
    o.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&o)) return;
    std::ofstream f(std::filesystem::path(file), std::ios::binary);
    if (!f) {
        MessageBoxW(hwnd, L"Could not write the file.", L"QUADREST", MB_OK | MB_ICONERROR);
        logError(L"CSV export failed to open file");
        return;
    }
    auto fld = [](bool ok, double v, const char* fmt) {
        if (!ok) return std::string();
        char b[64];
        snprintf(b, sizeof b, fmt, v);
        return std::string(b);
    };
    f << "timestamp,cpu_total_pct,cpu_clock_mhz,cpu_temp_c,ram_used_pct,ram_used_mb,commit_used_mb,pagefile_pct,disk_active_pct,disk_read_bps,"
         "disk_write_bps,disk_latency_ms,gpu_load_pct,gpu_vram_used_mb,cpu_temp_source,gpu_temp_c,gpu_power_w,gpu_clock_mhz,gpu_fan_pct,gpu_count\r\n";
    for (auto& s : g_rec) {
        f << s.timestamp << ',' << fld(true, s.cpuTotal, "%.1f") << ',' << fld(s.cpuClockOk, s.cpuMhz, "%.0f") << ',' << fld(s.cpuTempOk, s.cpuTempC, "%.1f")
          << ',' << fld(true, s.ramLoadPct, "%.0f") << ',' << fld(true, (double)(s.ramTotal - s.ramAvail) / 1048576.0, "%.0f") << ','
          << fld(true, (double)s.commitUsed / 1048576.0, "%.0f") << ',' << fld(s.pagefileOk, s.pagefilePct, "%.1f") << ','
          << fld(s.diskOk, s.diskActivePct, "%.1f") << ',' << fld(s.diskOk, s.diskReadBps, "%.0f") << ',' << fld(s.diskOk, s.diskWriteBps, "%.0f") << ','
          << fld(s.diskOk, s.diskLatencyMs, "%.3f") << ',' << fld(s.gpuLoadOk, s.gpuLoadPct, "%.1f") << ','
          << fld(s.gpuVramOk, (double)s.gpuVramUsed / 1048576.0, "%.0f") << ',' << (s.cpuTempOk ? toUtf8(s.cpuTempSrc) : std::string())
          << ',' << fld(s.gpuTempOk, s.gpuTempC, "%.0f") << ',' << fld(s.gpuPowerOk, s.gpuPowerW, "%.1f") << ',' << fld(s.gpuClockOk, s.gpuClockMhz, "%.0f")
          << ',' << fld(s.gpuFanOk, s.gpuFanPct, "%.0f") << ',' << s.gpus.size() << "\r\n";
    }
    logInfo(wfmt(L"Exported %u samples to CSV", (unsigned)g_rec.size()));
}

void exportJson(HWND hwnd) {
    if (g_rec.empty()) {
        MessageBoxW(hwnd, L"No samples recorded yet. Start monitoring first.", L"QUADREST", MB_OK | MB_ICONINFORMATION);
        return;
    }
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t file[MAX_PATH];
    wcsncpy(file, wfmt(L"quadrest_session_%04d%02d%02d_%02d%02d%02d.json", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond).c_str(), MAX_PATH - 1);
    file[MAX_PATH - 1] = 0;
    OPENFILENAMEW o{};
    o.lStructSize = sizeof o;
    o.hwndOwner = hwnd;
    o.lpstrFilter = L"JSON files (*.json)\0*.json\0All files\0*.*\0";
    o.lpstrFile = file;
    o.nMaxFile = MAX_PATH;
    o.lpstrDefExt = L"json";
    o.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&o)) return;
    std::ofstream f(std::filesystem::path(file), std::ios::binary);
    if (!f) {
        MessageBoxW(hwnd, L"Could not write the file.", L"QUADREST", MB_OK | MB_ICONERROR);
        logError(L"JSON export failed to open file");
        return;
    }
    f << sessionToJson(g_mon.hardware(), g_rec, "0.3.0");
    logInfo(wfmt(L"Exported %u samples to JSON (schema quadrest.session/1)", (unsigned)g_rec.size()));
}

// ---------------------------------------------------------------- Phase 3 actions ----
void applyIntelSettings() {
    intel::EngineSettings es;
    es.mode = (intel::TaskMode)std::clamp(g_cfg.s.taskMode, 0, 4);
    es.detection = g_cfg.s.autoDetect;
    es.lists = userListsFrom(g_cfg.s);
    g_ai.setSettings(es);
}

void runIntelligence() {
    if (!g_adapter) return;
    intel::TelemetryPoint tp = g_adapter->convert(g_cur);
    bool fresh = false;
    static const std::vector<intel::ProcessInfo> kNone;
    const std::vector<intel::ProcessInfo>* procs = nullptr;
    if (g_cfg.s.autoDetect) {
        if (!g_procs) {
            g_procs = std::make_unique<ProcessSampler>(g_mon.hardware().logicalCores);
            g_procs->init();
        }
        procs = &g_procs->sample(fresh, g_pol.processIntervalMs > 100 ? g_pol.processIntervalMs - 100 : 1900);
        if (fresh) g_lastProcs = *procs;
    }
    g_res = g_ai.update(tp, procs ? procs : (g_cfg.s.autoDetect ? &kNone : nullptr), fresh, g_cur.timestamp);
    g_haveRes = true;
    if (!g_cfg.s.autoDetect && !g_lastProcs.empty()) g_lastProcs.clear();
    adaptiveTick(g_hwnd, tp);
    if (++g_analysisTick % 5 == 0) {   // one result every 5 samples is kept for export
        if (g_analysisLog.size() >= 1000) g_analysisLog.erase(g_analysisLog.begin(), g_analysisLog.begin() + 100);
        g_analysisLog.push_back(g_res);
    }
}

void cycleMode(HWND hwnd);
void setMode(HWND hwnd, int mode) {
    if (forcedMode()) { MessageBoxW(hwnd, L"The task mode is set by your organization.", L"QUADREST", MB_OK | MB_ICONINFORMATION); return; }
    g_cfg.s.taskMode = std::clamp(mode, 0, intel::kModeCount - 1);
    g_cfg.save();
    applyIntelSettings();
    logInfo(wfmt(L"Task mode set to %ls by the user", wmode((intel::TaskMode)g_cfg.s.taskMode)));
    if (g_have) runIntelligence();
    InvalidateRect(hwnd, nullptr, FALSE);
}

void cycleMode(HWND hwnd) {
    if (forcedMode()) { MessageBoxW(hwnd, L"The task mode is set by your organization.", L"QUADREST", MB_OK | MB_ICONINFORMATION); return; }
    g_cfg.s.taskMode = (g_cfg.s.taskMode + 1) % intel::kModeCount;
    g_cfg.save();
    applyIntelSettings();
    logInfo(wfmt(L"Task mode set to %ls by the user (advice only)", wmode((intel::TaskMode)g_cfg.s.taskMode)));
    if (g_have) runIntelligence();
    InvalidateRect(hwnd, nullptr, FALSE);
}

void toggleDetection(HWND hwnd) {
    if (!g_cfg.s.autoDetect && !hasFeature(saas::Feature::AutoTaskDetection)) { showPremium(hwnd, saas::Feature::AutoTaskDetection); return; }
    if (!g_cfg.s.autoDetect && saas::featureDisabledByFleet(g_fleet, "auto_detect")) { MessageBoxW(hwnd, L"Task Detection is disabled by your organization.", L"QUADREST", MB_OK | MB_ICONINFORMATION); return; }
    if (g_cfg.s.autoDetect && g_ctl && g_ctl->activeCount() > 0) restoreDefaults(hwnd, "detection switched off", true);   // no process list -> no safe foreground handoff: end the session
    g_cfg.s.autoDetect = !g_cfg.s.autoDetect;
    g_cfg.save();
    if (g_cfg.s.autoDetect) {
        if (g_procs) g_procs->reset();
    } else {
        g_procs.reset();   // stop holding any process-related state the moment the user turns it off
    }
    applyIntelSettings();
    logInfo(g_cfg.s.autoDetect ? L"Task Detection switched ON by the user (reads running program names locally)" : L"Task Detection switched OFF by the user");
    if (g_have) runIntelligence();
    InvalidateRect(hwnd, nullptr, FALSE);
}

void exportAnalysis(HWND hwnd) {
    std::vector<intel::AnalysisResult> out = g_analysisLog;
    if (g_haveRes) out.push_back(g_res);
    if (out.empty()) {
        MessageBoxW(hwnd, L"No analysis yet. Start monitoring first.", L"QUADREST", MB_OK | MB_ICONINFORMATION);
        return;
    }
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t file[MAX_PATH];
    wcsncpy(file, wfmt(L"quadrest_analysis_%04d%02d%02d_%02d%02d%02d.json", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond).c_str(), MAX_PATH - 1);
    file[MAX_PATH - 1] = 0;
    OPENFILENAMEW o{};
    o.lStructSize = sizeof o;
    o.hwndOwner = hwnd;
    o.lpstrFilter = L"JSON files (*.json)\0*.json\0All files\0*.*\0";
    o.lpstrFile = file;
    o.nMaxFile = MAX_PATH;
    o.lpstrDefExt = L"json";
    o.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&o)) return;
    std::ofstream f(std::filesystem::path(file), std::ios::binary);
    if (!f) {
        MessageBoxW(hwnd, L"Could not write the file.", L"QUADREST", MB_OK | MB_ICONERROR);
        logError(L"Analysis export failed to open file");
        return;
    }
    f << intel::analysisToJson(out, "0.3.0");
    logInfo(wfmt(L"Exported %u analysis results (schema quadrest.analysis/1, no program names)", (unsigned)out.size()));
}



int hitBtn(int x, int y) {
    POINT p{x, y};
    for (auto& b : g_btns)
        if (PtInRect(&b.r, p)) return b.id;
    return -1;
}
bool btnEnabled(int id) {
    for (auto& b : g_btns)
        if (b.id == id) return b.enabled;
    return false;
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        fTitle = mkFont(24, FW_BOLD);
        fMid = mkFont(12, FW_SEMIBOLD);
        fNav = mkFont(12, FW_NORMAL);
        fLogo = mkFont(17, FW_BOLD);
        fBig = mkFont(26, FW_SEMIBOLD);
        fHead = mkFont(9, FW_BOLD);
        fBody = mkFont(11, FW_NORMAL);
        fSmall = mkFont(10, FW_NORMAL);
        BOOL dark = TRUE;
        if (FAILED(DwmSetWindowAttribute(hwnd, 20, &dark, sizeof dark))) DwmSetWindowAttribute(hwnd, 19, &dark, sizeof dark);
        g_hwnd = hwnd;
        applyTheme(g_cfg.s.theme);
        g_startup = startupEnabled();
        refreshPower();
        trayAdd(hwnd);
        PostMessageW(hwnd, WM_FIRSTRUN, 0, 0);
        startMonitoring(hwnd);
        remoteApply(hwnd);   // starts the phone server only if it is switched on
        return 0;
    }
    case WM_TIMER:
        if (wp == TIMER_FIRST) KillTimer(hwnd, TIMER_FIRST);
        if (wp == TIMER_MAIN || wp == TIMER_FIRST) { doSample(hwnd); healthTick(); }
        return 0;
    case WM_CHAR:
        if (g_page == 16) {
            if (wp == VK_BACK) { if (!g_query.empty()) g_query.pop_back(); }
            else if (wp == VK_ESCAPE) g_query.clear();
            else if (wp >= 32 && g_query.size() < 60) g_query += (wchar_t)wp;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC wdc = BeginPaint(hwnd, &ps);
        RECT cr;
        GetClientRect(hwnd, &cr);
        const int W = std::max<int>(1, cr.right), H = std::max<int>(1, cr.bottom - adsHeight());   // the ad gets its own strip
        // Pages are designed for at least 1280x800 (at 96 DPI). On smaller or scaled screens, lay out at that size and shrink to fit, so nothing overlaps.
        const double z = std::min({1.0, W / double(S(1280) / kSS), H / double(S(800) / kSS)});
        const int W2 = std::max(1, (int)(W / z + 0.5)) * kSS, H2 = std::max(1, (int)(H / z + 0.5)) * kSS;
        // The whole UI is drawn at 2x and scaled down with HALFTONE filtering: every edge, curve and line comes out anti-aliased.
        static HBITMAP bmp = nullptr;
        static int bw = 0, bh = 0;
        HDC dc = CreateCompatibleDC(wdc);
        if (!bmp || bw != W2 || bh != H2) {
            if (bmp) DeleteObject(bmp);
            bmp = CreateCompatibleBitmap(wdc, W2, H2);
            bw = W2; bh = H2;
        }
        HGDIOBJ old = SelectObject(dc, bmp);
        paintDashboard(dc, W2, H2);
        for (auto& b : g_btns) { b.r.left = (LONG)(b.r.left * z / kSS); b.r.top = (LONG)(b.r.top * z / kSS); b.r.right = (LONG)(b.r.right * z / kSS); b.r.bottom = (LONG)(b.r.bottom * z / kSS); }   // hit areas live in real pixels
        SetStretchBltMode(wdc, HALFTONE);
        SetBrushOrgEx(wdc, 0, 0, nullptr);
        StretchBlt(wdc, 0, 0, W, H, dc, 0, 0, W2, H2, SRCCOPY);
        SelectObject(dc, old);
        DeleteDC(dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_SIZE:
        adsLayout();
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
#ifdef QUADREST_ADS
    case WM_SYSCOMMAND:
        if ((wp & 0xFFF0) == IDM_ADS) { adsAsk(); return 0; }
        return DefWindowProcW(hwnd, msg, wp, lp);
#endif
    case WM_GETMINMAXINFO: {
        auto* mm = reinterpret_cast<MINMAXINFO*>(lp);
        mm->ptMinTrackSize.x = g_minW;
        mm->ptMinTrackSize.y = g_minH;
        return 0;
    }
    case WM_MOUSEMOVE: {
        int id = hitBtn(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        if (id != g_hover) {
            g_hover = id;
            TRACKMOUSEEVENT tme{sizeof tme, TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&tme);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT && g_hover != -1 && btnEnabled(g_hover)) { SetCursor(LoadCursorW(nullptr, IDC_HAND)); return TRUE; }
        break;
    case WM_MOUSELEAVE:
        g_hover = -1;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_LBUTTONDOWN:
        g_down = hitBtn(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        return 0;
    case WM_LBUTTONUP: {
        int id = hitBtn(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        if (id != -1 && id == g_down && btnEnabled(id)) {
            switch (id) {
            case ID_START: startMonitoring(hwnd); break;
            case ID_ST_SCAN: storageScan(hwnd); break;
            case ID_ST_CANCEL: g_stStop = true; break;
            case ID_NET_TEST: netTest(hwnd); break;
            case ID_REP_SEC0: case ID_REP_SEC0 + 1: case ID_REP_SEC0 + 2: case ID_REP_SEC0 + 3: case ID_REP_SEC0 + 4: case ID_REP_SEC0 + 5: g_repOn[id - ID_REP_SEC0] = !g_repOn[id - ID_REP_SEC0]; g_repDirty = true; InvalidateRect(hwnd, nullptr, FALSE); break;
            case ID_REP_SAVE0: case ID_REP_SAVE0 + 1: case ID_REP_SAVE0 + 2: case ID_REP_SAVE0 + 3: repSave(hwnd, id - ID_REP_SAVE0); break;
            case ID_SW_APPS: g_swStartup = false; g_swPage = 0; InvalidateRect(hwnd, nullptr, FALSE); break;
            case ID_SW_START: g_swStartup = true; g_swPage = 0; InvalidateRect(hwnd, nullptr, FALSE); break;
            case ID_SW_PREV: --g_swPage; InvalidateRect(hwnd, nullptr, FALSE); break;
            case ID_SW_NEXT: ++g_swPage; InvalidateRect(hwnd, nullptr, FALSE); break;
            case ID_SW_REFRESH: g_swLoaded = false; InvalidateRect(hwnd, nullptr, FALSE); break;
            case ID_STOP: stopMonitoring(hwnd); break;
            case ID_EXPORT: exportCsv(hwnd); break;
            case ID_EXPORT_JSON: exportJson(hwnd); break;
            case ID_BUILD: buildPlan(hwnd); break;
            case ID_APPLY: applyPlan(hwnd); break;
            case ID_RESTORE: restoreDefaults(hwnd, "user pressed Restore Defaults", false); break;
            case ID_EXPORT_SESSION: exportSession(hwnd); break;
            case ID_BENCH: startBenchmark(hwnd); break;
            case ID_BENCH_CLEAR: clearBaseline(hwnd); break;
            case ID_USE_SUGGEST: useSuggestedMode(hwnd); break;
            case ID_REP_CSV: exportReport(hwnd, 0); break;
            case ID_REP_JSON: exportReport(hwnd, 1); break;
            case ID_REP_HTML: exportReport(hwnd, 2); break;
            case ID_RESET_SAFE: g_ctl->resetSafeMode(); InvalidateRect(hwnd, nullptr, FALSE); break;
            case ID_AUTORELIEF: toggleAutoRelief(hwnd); break;
            case ID_OPT_MODE0: case ID_OPT_MODE0 + 1: case ID_OPT_MODE0 + 2: case ID_OPT_MODE0 + 3: case ID_OPT_MODE0 + 4: setMode(hwnd, id - ID_OPT_MODE0); break;
            case ID_OPT_IDLE: toggleOptFlag(hwnd, g_cfg.s.optIdle, L"reduce idle apps"); break;
            case ID_OPT_RAM: toggleOptFlag(hwnd, g_cfg.s.optRam, L"free RAM"); break;
            case ID_OPT_CACHE: toggleOptFlag(hwnd, g_cfg.s.optCache, L"free file cache"); break;
            case ID_OPT_NOW: optimizeNow(hwnd); break;
            case ID_MODE: cycleMode(hwnd); break;
            case ID_MON_TOGGLE: if (g_running) stopMonitoring(hwnd); else startMonitoring(hwnd); break;
            case ID_SET_AUTOINT: toggleAutoInterval(hwnd); break;
            case ID_SET_DEBUG: toggleDebugLog(hwnd); break;
            case ID_DBUILD: dashBuildPlan(hwnd); break;
            case ID_SET_ALWAYS: toggleAlwaysOn(hwnd); break;
            case ID_SET_STARTUP: toggleStartup(hwnd); break;
            case ID_SET_ALERTS: toggleAlerts(hwnd); break;
            case ID_SET_TRAY: toggleTrayClose(hwnd); break;
            case ID_REMOTE_TOGGLE:
                if (!g_cfg.s.remoteEnabled && !hasFeature(saas::Feature::PhoneRemote)) { showPremium(hwnd, saas::Feature::PhoneRemote); break; }
                remoteToggle(hwnd); break;
            case ID_REMOTE_CTL: remoteToggleControl(hwnd); break;
            case ID_REMOTE_PIN: remoteNewPin(hwnd); break;
            case ID_REMOTE_PORT: remoteAskPort(hwnd); break;
            case ID_REMOTE_AUTOPORT: remoteAutoPort(hwnd); break;
            case ID_REMOTE_COPY: setClipboardText(hwnd, remoteUrl()); break;
            case ID_PROC_REFRESH: refreshProcesses(); InvalidateRect(hwnd, nullptr, FALSE); break;
            case ID_PROC_SORT: g_procSort = (g_procSort + 1) % 3; g_procPage = 0; refreshProcesses(); InvalidateRect(hwnd, nullptr, FALSE); break;
            case ID_PROC_SCOPE: g_procBgOnly = !g_procBgOnly; g_procPage = 0; refreshProcesses(); InvalidateRect(hwnd, nullptr, FALSE); break;
            case ID_PROC_PREV: if (g_procPage > 0) --g_procPage; InvalidateRect(hwnd, nullptr, FALSE); break;
            case ID_PROC_NEXT: ++g_procPage; InvalidateRect(hwnd, nullptr, FALSE); break;
            case ID_DREPORT: g_page = 3; InvalidateRect(hwnd, nullptr, FALSE); break;
            case ID_DETECT: toggleDetection(hwnd); break;
            case ID_EXPORT_ANALYSIS: exportAnalysis(hwnd); break;
            case ID_LOG: ShellExecuteW(hwnd, L"open", Logger::instance().directory().c_str(), nullptr, nullptr, SW_SHOWNORMAL); break;
            default:
                if (id >= ID_NAV0 && id < ID_NAV0 + kNavCount) { g_page = id - ID_NAV0; InvalidateRect(hwnd, nullptr, FALSE); }
                else if (id >= ID_THEME0 && id < ID_THEME0 + 5) {
                    int ti = id - ID_THEME0;
                    if (ti >= 2 && !hasFeature(saas::Feature::CustomPolicies)) { showPremium(hwnd, saas::Feature::CustomPolicies); }
                    else setThemeIdx(hwnd, ti);
                }
                else if (id >= ID_GOTO0 && id < ID_GOTO0 + 4) { g_page = kGotoPage[id - ID_GOTO0]; InvalidateRect(hwnd, nullptr, FALSE); }
                else if (id >= ID_RANGE0 && id < ID_RANGE0 + 4) { g_range = id - ID_RANGE0; InvalidateRect(hwnd, nullptr, FALSE); }
                else if (id >= ID_TASK0 && id < ID_TASK0 + intel::kModeCount) setMode(hwnd, id - ID_TASK0);
                else if (id >= ID_SET_INT0 && id < ID_SET_INT0 + 4) setIntervalMs(hwnd, kIntervals[id - ID_SET_INT0]);
                else if (id >= ID_PROC_CLOSE0 && id < ID_PROC_CLOSE0 + 64) procCloseWindow(hwnd, (size_t)(id - ID_PROC_CLOSE0));
                else if (id >= ID_PROC_END0 && id < ID_PROC_END0 + 64) procEndTask(hwnd, (size_t)(id - ID_PROC_END0));
                else if (id >= ID_ROW0 && (size_t)(id - ID_ROW0) < g_plan.actions.size()) { auto& a = g_plan.actions[(size_t)(id - ID_ROW0)]; a.selected = !a.selected; InvalidateRect(hwnd, nullptr, FALSE); }
                break;
            }
        }
        g_down = -1;
        return 0;
    }
    case WM_APP + 1:
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_ENDSESSION:
        if (wp && g_ctl) restoreDefaults(hwnd, "Windows is shutting down", true);
        return 0;
    case WM_FIRSTRUN:
        firstRunPrompt(hwnd);
        return 0;
    case WM_QUIT_REQ:   // sent by the installer / uninstaller: really exit, even when the close button only hides to the tray
        g_quitting = true;
        DestroyWindow(hwnd);
        return 0;
    case WM_TRAY:
        if (LOWORD(lp) == NIN_BALLOONUSERCLICK) { g_page = 7; showFromTray(hwnd); InvalidateRect(hwnd, nullptr, FALSE); }   // clicked an alert -> show the details
        else if (LOWORD(lp) == WM_LBUTTONUP || LOWORD(lp) == WM_LBUTTONDBLCLK) showFromTray(hwnd);
        else if (LOWORD(lp) == WM_RBUTTONUP || LOWORD(lp) == WM_CONTEXTMENU) trayMenu(hwnd);
        return 0;
    case WM_CLOSE:
        if (g_cfg.s.trayClose && g_trayOn && !g_quitting) {
            ShowWindow(hwnd, SW_HIDE);
            if (!g_trayHinted) { g_trayHinted = true; trayBalloon(L"QUADREST is still running", L"It keeps monitoring in the notification area. Right-click the icon to exit.", NIIF_INFO); }
            return 0;
        }
        DestroyWindow(hwnd);
        return 0;
    case WM_REMOTE:
        remoteExecute(hwnd, (int)wp, (int)lp);
        return 0;
    case WM_DESTROY:
        trayRemove();
        remoteStop();
        stopBenchmarkThread();
        if (g_ctl) restoreDefaults(hwnd, "QUADREST closed", true);
        saveInsightsState();   // everything QUADREST changed is put back before it exits
        KillTimer(hwnd, TIMER_MAIN);
        KillTimer(hwnd, TIMER_FIRST);
        logInfo(L"QUADREST closed normally");
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LONG WINAPI crashFilter(EXCEPTION_POINTERS* ep) {
    logError(wfmt(L"Unhandled exception 0x%08lX - QUADREST made no system changes, nothing to restore", (unsigned long)ep->ExceptionRecord->ExceptionCode));
    return EXCEPTION_CONTINUE_SEARCH;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR cmdLine, int nShow) {
    HANDLE mtx = CreateMutexW(nullptr, TRUE, L"Local\\QUADREST_UI_Instance");
    if (mtx && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND h = FindWindowW(L"QuadrestMainWindow", nullptr);
        if (h) { ShowWindow(h, SW_RESTORE); SetForegroundWindow(h); }
        return 0;
    }
    SetProcessDPIAware();
    HDC sdc = GetDC(nullptr);
    g_dpi = GetDeviceCaps(sdc, LOGPIXELSX);
    ReleaseDC(nullptr, sdc);
    g_dpi *= kSS;   // everything (fonts, S()) is laid out and drawn at kSS x, then scaled down

    auto base = Config::appDataDir();
    g_cfg.load(base / L"config.ini");
    Logger::instance().init(base / L"logs", g_cfg.s.debugLog ? LogLevel::Debug : LogLevel::Info);
    SetUnhandledExceptionFilter(crashFilter);
    logInfo(L"QUADREST 0.8.0 starting (Phase 5: forecast, usage insight, self-tuning, benchmark, reports, RAM relief; optimization user-approved only)");
    g_os = platform::detectOsInfo();
    if (!g_mon.init()) logWarn(L"Monitor started in degraded mode");
    g_adapter = std::make_unique<TelemetryAdapter>(g_mon.hardware());
    g_topo = detectCpuTopology();
    g_ai.setTopology(g_topo);
    g_hp = detectHardwareProfile(g_mon.hardware(), g_topo);
    g_pw = readPowerContext();

    // ---- SaaS layer: license + fleet policy (offline, signature-checked; invalid or missing = Free / unmanaged) ----
    {
        saas::CngVerifier ver;
        const int64_t now = saas::unixNow();
        const auto lastSeenFile = base / L"lastseen.txt";
        const int64_t lastSeen = (int64_t)atoll(saas::readTextFile(lastSeenFile, 32).c_str());
        g_lic = saas::evaluateLicense(saas::readTextFile(base / L"license.key"), ver, now, lastSeen, "");
        wchar_t pd[MAX_PATH * 2];
        DWORD n = GetEnvironmentVariableW(L"PROGRAMDATA", pd, (DWORD)(sizeof(pd) / sizeof(pd[0])));
        if (n > 0 && n < sizeof(pd) / sizeof(pd[0])) g_fleetStatus = saas::loadFleetPolicy(saas::readTextFile(std::filesystem::path(pd) / L"QUADREST" / L"fleet-policy.key"), ver, now, g_fleet);
        if (now > lastSeen) { std::ofstream f(lastSeenFile, std::ios::trunc); f << now; }
        logInfo(wfmt(L"License: %ls (%ls plan) | Fleet policy: %ls | Vendor key configured: %ls", W8(saas::licenseStateName(g_lic.state)).c_str(), W8(saas::planFor(g_lic.effective).name).c_str(),
                     g_fleet.present ? L"applied" : g_fleetStatus == saas::FleetStatus::Invalid ? L"INVALID (ignored)" : g_fleetStatus == saas::FleetStatus::Expired ? L"expired (ignored)" : L"none",
                     saas::vendorKeyConfigured() ? L"yes" : L"no (development build: everything runs as Free)"));
        if (g_fleet.present && g_fleet.forceMode >= 0) g_cfg.s.taskMode = g_fleet.forceMode;
        if (saas::featureDisabledByFleet(g_fleet, "auto_detect")) g_cfg.s.autoDetect = false;
        if (g_fleet.present && !g_fleet.allowCloudSync) g_cfg.s.syncConsent = 0;
        g_outbox.setConsent((saas::SyncConsent)g_cfg.s.syncConsent);
    }

    // ---- adaptive policy + undo journal (crash recovery first) ----
    g_base = base;
    loadInsightsState();
    g_journal = std::make_unique<opt::FileJournalStore>(base / L"undo.journal");
    g_audit.setSink([](const opt::AuditEntry& e) { logInfo(L"[audit] " + fromUtf8(e.event) + L": " + fromUtf8(e.detail)); });
    g_ctl = std::make_unique<opt::OptimizationController>(g_backend, *g_journal, g_audit, nowSec);
    rederivePolicy();
    {
        opt::RestoreReport rr = g_ctl->recoverFromJournal();
        if (rr.restored + rr.gone + rr.failed > 0) {
            g_recoveryNote = wfmt(L"Recovered from a previous run: %u change(s) undone, %u program(s) had closed, %u could not be undone.", rr.restored, rr.gone, rr.failed);
            logWarn(g_recoveryNote);
        }
    }
    applyIntelSettings();
    logInfo(wfmt(L"Task mode: %ls | Task Detection: %ls (opt-in; reads running program names locally only while ON)", wmode((intel::TaskMode)g_cfg.s.taskMode),
                 g_cfg.s.autoDetect ? L"ON" : L"OFF"));
    g_cfg.save();

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.lpszClassName = L"QuadrestMainWindow";
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(1));      // the Q icon from app.rc (title bar, taskbar, Alt-Tab)
    wc.hIconSm = wc.hIcon;
    RegisterClassExW(&wc);

    RECT wa{0, 0, 1920, 1080};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    const int waW = wa.right - wa.left, waH = wa.bottom - wa.top;
    g_minW = std::min(S(960) / kSS, waW - 20);
    g_minH = std::min(S(600) / kSS, waH - 20);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"QUADREST - Monitor, Optimize, Perform", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, wa.left + (waW - std::min(S(1440) / kSS, waW - 20)) / 2,
                                wa.top + (waH - std::min(S(880) / kSS, waH - 20)) / 2, std::min(S(1440) / kSS, waW - 20), std::min(S(880) / kSS, waH - 20), nullptr, nullptr, hInst, nullptr);
    if (!hwnd) {
        logError(L"CreateWindow failed");
        return 1;
    }
    RegisterApplicationRestart(L"--tray", RESTART_NO_PATCH | RESTART_NO_REBOOT);   // if QUADREST ever crashes or hangs, Windows starts it again
    ShowWindow(hwnd, (cmdLine && wcsstr(cmdLine, L"--tray") && g_trayOn) ? SW_HIDE : nShow);   // --tray = started by "Start with Windows"
    UpdateWindow(hwnd);
    adsInit(hwnd);

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    return (int)m.wParam;
}
