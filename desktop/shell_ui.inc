// QUADREST 0.5.3 - new application shell: sidebar navigation, page header, redesigned Dashboard, Settings page, status bar.
// Included INSIDE the anonymous namespace of main.cpp after the other *_ui.inc files (it uses their state and page painters).
// Everything here is drawing + navigation only; every action still goes through the same reviewed code paths as before.

void toggleDetection(HWND hwnd);       // main.cpp (below)
void setMode(HWND hwnd, int mode);     // main.cpp (below)

// ---------------------------------------------------------------- ids / state ----
constexpr int kNavCount = 17;
constexpr int kNavOrder[kNavCount] = {16, 0, 7, 15, 1, 2, 3, 4, 8, 10, 11, 12, 13, 14, 5, 9, 6};   // sidebar order -> page id (Performance sits right under Dashboard; Plans right above Settings)
enum { ID_ST_SCAN = 1200, ID_ST_CANCEL, ID_NET_TEST, ID_SW_APPS, ID_SW_START, ID_SW_PREV, ID_SW_NEXT, ID_SW_REFRESH, ID_REP_SEC0, ID_REP_SAVE0 = 1220, ID_NAV0 = 1000, ID_GOTO0 = 1100, ID_RANGE0 = 1110, ID_TASK0 = 1120, ID_DBUILD = 1130, ID_DREPORT, ID_MON_TOGGLE, ID_SET_AUTOINT, ID_SET_DEBUG, ID_SET_INT0 = 1140, ID_BUY = 1160, ID_ACTIVATE, ID_REMOTE_TOGGLE, ID_REMOTE_COPY, ID_REMOTE_PIN, ID_REMOTE_CTL, ID_REMOTE_PORT, ID_REMOTE_AUTOPORT, ID_THEME0 = 1170, ID_SET_STARTUP = 1180, ID_SET_ALERTS, ID_SET_TRAY, ID_SET_ALWAYS, ID_PLAN0 = 1190 };
constexpr int kGotoPage[4] = {7, 4, 1, 7};              // CPU / RAM / GPU / Temperature card -> the page that explains it
constexpr int kIntervals[4] = {500, 1000, 2000, 5000};
constexpr int kRangeSec[4] = {60, 300, 900, 3600};
int g_range = 1;                                        // Live Performance window: 0 = 1m, 1 = 5m, 2 = 15m, 3 = 1h

const wchar_t* kNavNames[kNavCount] = {L"Dashboard", L"Intelligence", L"Adaptive", L"Insights", L"Optimizer", L"Phone Remote", L"Settings", L"Performance", L"Processes", L"Plans", L"Storage", L"Network", L"Security", L"Software", L"Export", L"Health", L"Search"};
const wchar_t* kPageTitles[kNavCount] = {L"System Overview", L"Resource Intelligence", L"Adaptive Optimization", L"Insights & Reports", L"Optimizer", L"Phone Remote", L"Settings", L"Performance Details", L"Background Processes", L"Plans & Subscription", L"Storage Analyzer", L"Network", L"Security Status", L"Installed Software", L"Export System Report", L"System Health", L"Search"};

void paintRemotePage(HDC dc, int SW, int W, int H, int HH, int SB);   // remote_ui.inc
void paintProcessPage(HDC dc, int SW, int W, int H, int HH, int SB);  // process_ui.inc
void paintPerfPage(HDC dc, int SW, int W, int H, int HH, int SB);     // perf_ui.inc
void paintStoragePage(HDC dc, int SW, int W, int H, int HH, int SB);  // storage_ui.inc
void paintNetworkPage(HDC dc, int SW, int W, int H, int HH, int SB);  // network_ui.inc
void paintSecurityPage(HDC dc, int SW, int W, int H, int HH, int SB);  // security_ui.inc
void paintSoftwarePage(HDC dc, int SW, int W, int H, int HH, int SB);  // software_ui.inc
void paintReportPage(HDC dc, int SW, int W, int H, int HH, int SB);  // report_ui.inc
void paintHealthPage(HDC dc, int SW, int W, int H, int HH, int SB);  // health_ui.inc
void paintSearchPage(HDC dc, int SW, int W, int H, int HH, int SB);  // health_ui.inc
bool alwaysOn();                                                      // perf_ui.inc

// ---------------------------------------------------------------- button helpers ----
bool isCustomBtn(const Btn& b) { return b.label.size() == 1 && b.label[0] == L'\x01'; }

void drawOneBtn(HDC dc, const Btn& b) {
    if (isCustomBtn(b)) return;
    const bool hot = g_hover == b.id && b.enabled;
    const bool primary = b.on && b.enabled;
    COLORREF fill = primary ? C_ACC : (b.style == 1 ? C_CARD : RGB(24, 33, 50));
    COLORREF border = primary ? C_ACC : (b.style == 1 ? C_ACC : C_BORDER);
    COLORREF fg = primary ? RGB(5, 18, 32) : (b.enabled ? C_TEXT : C_MUTED);
    if (hot) fill = blend(fill, RGB(255, 255, 255), primary ? 0.16 : 0.08);
    if (!b.enabled) { fill = C_CARD2; border = C_BORDER; }
    if (primary) gradRR(dc, b.r, S(10), blend(fill, RGB(255, 255, 255), 0.18), blend(fill, RGB(0, 0, 0), 0.22), border);
    else gradRR(dc, b.r, S(10), blend(fill, RGB(255, 255, 255), 0.05), blend(fill, RGB(0, 0, 0), 0.18), border);
    text(dc, b.label, b.r.left, b.r.top, b.r.right - b.r.left, b.r.bottom - b.r.top, fSmall, fg, DT_CENTER | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
}
void drawButtonsFrom(HDC dc, size_t from) {
    for (size_t i = from; i < g_btns.size(); ++i) drawOneBtn(dc, g_btns[i]);
}
void pushBtn(int id, RECT r, const std::wstring& label, bool en, bool on = false, int style = 0) {
    Btn b; b.id = id; b.r = r; b.label = label; b.enabled = en; b.on = on; b.style = style;
    g_btns.push_back(b);
}
void hitArea(int id, RECT r, bool en = true) { pushBtn(id, r, std::wstring(1, L'\x01'), en); }
void shiftBtns(size_t from, int dx, int dy) {
    for (size_t i = from; i < g_btns.size(); ++i) { g_btns[i].r.left += dx; g_btns[i].r.right += dx; g_btns[i].r.top += dy; g_btns[i].r.bottom += dy; }
}
RECT mk(int l, int t, int r, int b) { return RECT{l, t, r, b}; }

// ---------------------------------------------------------------- small vector icons (GDI, no font dependency) ----
enum Icon { IC_HOME, IC_BRAIN, IC_BOLT, IC_BARS, IC_ROCKET, IC_GEAR, IC_CPU, IC_RAM, IC_GPU, IC_THERMO, IC_PULSE, IC_SHIELD, IC_SPARK, IC_GAMEPAD, IC_CODE,
            IC_FILM, IC_MONITOR, IC_SCALE, IC_WIN, IC_BULB, IC_DOC, IC_WAND, IC_CHECK, IC_PHONE, IC_LINUX };

// Draw a distro/OS logo using local vector shapes (no downloads). Falls back to a neutral icon.
inline void drawOsLogo(HDC dc, const std::string& logoKey, int x, int y, int sz) {
    auto P = [&](int px, int py) { return POINT{(LONG)(x + px * sz / 100), (LONG)(y + py * sz / 100)}; };
    auto fillCircle = [&](int x1,int y1,int x2,int y2,COLORREF c){ HBRUSH b=CreateSolidBrush(c); HGDIOBJ ob=SelectObject(dc,b), op=SelectObject(dc,GetStockObject(NULL_PEN)); Ellipse(dc,x+x1*sz/100,y+y1*sz/100,x+x2*sz/100,y+y2*sz/100); SelectObject(dc,ob); SelectObject(dc,op); DeleteObject(b); };
    auto strokeCircle = [&](int x1,int y1,int x2,int y2,COLORREF c,int pw){ HPEN p=CreatePen(PS_SOLID,std::max(1,pw),c); HGDIOBJ op=SelectObject(dc,p), ob=SelectObject(dc,GetStockObject(NULL_BRUSH)); Ellipse(dc,x+x1*sz/100,y+y1*sz/100,x+x2*sz/100,y+y2*sz/100); SelectObject(dc,op); SelectObject(dc,ob); DeleteObject(p); };
    auto line = [&](int x1,int y1,int x2,int y2,COLORREF c,int pw){ HPEN p=CreatePen(PS_SOLID,std::max(1,pw),c); HGDIOBJ op=SelectObject(dc,p); MoveToEx(dc,x+x1*sz/100,y+y1*sz/100,nullptr); LineTo(dc,x+x2*sz/100,y+y2*sz/100); SelectObject(dc,op); DeleteObject(p); };
    auto txt = [&](const wchar_t* t, int tx,int ty,int tw,int th, COLORREF c, int pt=9){ HFONT f=CreateFontW(-MulDiv(pt,g_dpi,72),0,0,0,FW_BOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH|FF_DONTCARE,L"Segoe UI"); RECT r{(LONG)(x+tx*sz/100),(LONG)(y+ty*sz/100),(LONG)(x+(tx+tw)*sz/100),(LONG)(y+(ty+th)*sz/100)}; SelectObject(dc,f); SetTextColor(dc,c); DrawTextW(dc,t,-1,&r,DT_CENTER|DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX); DeleteObject(f); };

    const std::string k = logoKey;
    if (k == "windows-11" || k == "windows-10" || k == "windows-generic") {
        COLORREF c = RGB(0, 120, 212);
        // four panes
        auto pane=[&](int x1,int y1,int x2,int y2){ HBRUSH b=CreateSolidBrush(c); RECT r{(LONG)(x+x1*sz/100),(LONG)(y+y1*sz/100),(LONG)(x+x2*sz/100),(LONG)(y+y2*sz/100)}; FillRect(dc,&r,b); DeleteObject(b); };
        pane(10,10,47,47); pane(53,10,90,47); pane(10,53,47,90); pane(53,53,90,90);
        return;
    }
    if (k == "kali") {
        fillCircle(6,6,94,94, RGB(20,30,50));
        strokeCircle(18,18,82,82, RGB(0,180,255), std::max(1,sz/14));
        // dragon-ish K tail simplified as a stylized 'K'
        line(35,30,35,74, RGB(0,200,255), std::max(1,sz/12));
        line(35,52,62,28, RGB(0,200,255), std::max(1,sz/12));
        line(38,52,66,74, RGB(0,200,255), std::max(1,sz/12));
        return;
    }
    if (k == "ubuntu") {
        fillCircle(4,4,96,96, RGB(233,84,32));
        fillCircle(40,40,60,60, RGB(255,255,255));
        fillCircle(44,44,56,56, RGB(233,84,32));
        fillCircle(45,10,63,28, RGB(255,255,255));
        fillCircle(14,60,32,78, RGB(255,255,255));
        fillCircle(68,60,86,78, RGB(255,255,255));
        return;
    }
    if (k == "debian") {
        fillCircle(6,6,94,94, RGB(215,10,83));
        // swirl
        HPEN p=CreatePen(PS_SOLID,std::max(1,sz/16),RGB(255,255,255)); HGDIOBJ op=SelectObject(dc,p); HGDIOBJ ob=SelectObject(dc,GetStockObject(NULL_BRUSH));
        Arc(dc,x+28*sz/100,y+20*sz/100,x+78*sz/100,y+72*sz/100,x+70*sz/100,y+25*sz/100,x+35*sz/100,y+70*sz/100);
        SelectObject(dc,op); SelectObject(dc,ob); DeleteObject(p);
        fillCircle(60,28,68,36, RGB(255,255,255));
        return;
    }
    if (k == "fedora") {
        fillCircle(6,6,94,94, RGB(41,65,114));
        HPEN p=CreatePen(PS_SOLID,std::max(2,sz/12),RGB(255,255,255)); HGDIOBJ op=SelectObject(dc,p); HGDIOBJ ob=SelectObject(dc,GetStockObject(NULL_BRUSH));
        Arc(dc,x+24*sz/100,y+24*sz/100,x+76*sz/100,y+76*sz/100,x+74*sz/100,y+30*sz/100,x+40*sz/100,y+76*sz/100);
        SelectObject(dc,op); SelectObject(dc,ob); DeleteObject(p);
        line(30,56,60,56, RGB(255,255,255), std::max(2,sz/12));
        line(46,56,46,76, RGB(255,255,255), std::max(2,sz/12));
        return;
    }
    if (k == "arch") {
        fillCircle(6,6,94,94, RGB(23,147,209));
        // simple A
        POINT tri[3] = {P(50,18), P(20,80), P(80,80)};
        HBRUSH b=CreateSolidBrush(RGB(255,255,255)); HPEN p=CreatePen(PS_SOLID,1,RGB(255,255,255)); HGDIOBJ ob=SelectObject(dc,b), op=SelectObject(dc,p);
        Polygon(dc,tri,3); SelectObject(dc,ob); SelectObject(dc,op); DeleteObject(b); DeleteObject(p);
        fillCircle(40,44,60,64, RGB(23,147,209));
        return;
    }
    if (k == "linuxmint") {
        fillCircle(6,6,94,94, RGB(135,207,62));
        txt(L"lm", 10, 20, 80, 60, RGB(255,255,255), 11);
        return;
    }
    if (k == "manjaro") {
        HBRUSH b=CreateSolidBrush(RGB(53,191,92)); RECT r{(LONG)x,(LONG)y,(LONG)(x+sz),(LONG)(y+sz)}; FillRect(dc,&r,b); DeleteObject(b);
        HBRUSH w=CreateSolidBrush(RGB(255,255,255));
        RECT a{(LONG)(x+58*sz/100),(LONG)(y+10*sz/100),(LONG)(x+84*sz/100),(LONG)(y+90*sz/100)}; FillRect(dc,&a,w);
        RECT b2{(LONG)(x+34*sz/100),(LONG)(y+30*sz/100),(LONG)(x+54*sz/100),(LONG)(y+90*sz/100)}; FillRect(dc,&b2,w);
        DeleteObject(w);
        return;
    }
    if (k == "opensuse") {
        fillCircle(6,6,94,94, RGB(115,186,37));
        txt(L"Geeko", 5, 28, 90, 40, RGB(255,255,255), 8);
        return;
    }
    if (k == "pop") {
        fillCircle(6,6,94,94, RGB(72,185,199));
        txt(L"Pop", 8, 24, 84, 50, RGB(255,255,255), 10);
        return;
    }
    if (k == "zorin") {
        fillCircle(6,6,94,94, RGB(21,166,240));
        POINT t1[4]={P(20,35),P(80,35),P(70,50),P(30,50)}; POINT t2[4]={P(30,55),P(70,55),P(80,70),P(20,70)};
        HBRUSH b=CreateSolidBrush(RGB(255,255,255)); HGDIOBJ ob=SelectObject(dc,b), op=SelectObject(dc,GetStockObject(NULL_PEN)); Polygon(dc,t1,4); Polygon(dc,t2,4); SelectObject(dc,ob); SelectObject(dc,op); DeleteObject(b);
        return;
    }
    if (k == "elementary") {
        fillCircle(6,6,94,94, RGB(100,100,120));
        strokeCircle(24,24,76,76, RGB(255,255,255), std::max(1,sz/16));
        txt(L"e", 30, 25, 40, 55, RGB(255,255,255), 14);
        return;
    }
    if (k == "mxlinux") {
        fillCircle(6,6,94,94, RGB(40,40,40));
        txt(L"MX", 10, 24, 80, 50, RGB(255,255,255), 12);
        return;
    }
    if (k == "antix") {
        fillCircle(6,6,94,94, RGB(40,60,90));
        txt(L"antiX", 6, 30, 88, 40, RGB(255,255,255), 8);
        return;
    }
    if (k == "linuxlite") {
        fillCircle(6,6,94,94, RGB(255,213,0));
        txt(L"Lite", 10, 28, 80, 44, RGB(30,30,30), 10);
        return;
    }
    if (k == "alpine") {
        fillCircle(6,6,94,94, RGB(13,87,125));
        POINT tri[3]={P(50,20),P(22,76),P(78,76)}; HBRUSH b=CreateSolidBrush(RGB(255,255,255)); HGDIOBJ ob=SelectObject(dc,b), op=SelectObject(dc,GetStockObject(NULL_PEN)); Polygon(dc,tri,3); SelectObject(dc,ob); SelectObject(dc,op); DeleteObject(b);
        return;
    }
    if (k == "raspberrypi") {
        fillCircle(6,6,94,94, RGB(188,17,66));
        txt(L"rpi", 10, 26, 80, 48, RGB(255,255,255), 11);
        return;
    }
    // Neutral Linux / unknown
    fillCircle(6,6,94,94, RGB(40,44,52));
    fillCircle(38,22,62,46, RGB(255,204,0)); // head
    fillCircle(42,28,48,34, RGB(30,30,30));
    fillCircle(52,28,58,34, RGB(30,30,30));
    fillCircle(30,50,70,86, RGB(255,204,0)); // body
    return;
}

void drawIcon(HDC dc, Icon ic, int left, int top, int sz, COLORREF col) {
    auto P = [&](int x, int y) { return POINT{(LONG)(left + x * sz / 100), (LONG)(top + y * sz / 100)}; };
    const int pw = std::max(1, sz / 16);
    HPEN pen = CreatePen(PS_SOLID, pw, col);
    HBRUSH fillBr = CreateSolidBrush(col);
    HGDIOBJ op = SelectObject(dc, pen), ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
    auto line = [&](int x1, int y1, int x2, int y2) { POINT a = P(x1, y1), b = P(x2, y2); MoveToEx(dc, a.x, a.y, nullptr); LineTo(dc, b.x, b.y); };
    auto poly = [&](std::initializer_list<POINT> l, bool fill, bool close) {
        std::vector<POINT> v(l);
        if (fill) { SelectObject(dc, fillBr); Polygon(dc, v.data(), (int)v.size()); SelectObject(dc, GetStockObject(NULL_BRUSH)); }
        else { if (close) v.push_back(v[0]); Polyline(dc, v.data(), (int)v.size()); }
    };
    auto rect = [&](int x1, int y1, int x2, int y2, bool fill) { POINT a = P(x1, y1), b = P(x2, y2); if (fill) SelectObject(dc, fillBr); Rectangle(dc, a.x, a.y, b.x, b.y); SelectObject(dc, GetStockObject(NULL_BRUSH)); };
    auto rrect = [&](int x1, int y1, int x2, int y2, int rad) { POINT a = P(x1, y1), b = P(x2, y2); RoundRect(dc, a.x, a.y, b.x, b.y, rad * sz / 100, rad * sz / 100); };
    auto circ = [&](int x1, int y1, int x2, int y2, bool fill) { POINT a = P(x1, y1), b = P(x2, y2); if (fill) SelectObject(dc, fillBr); Ellipse(dc, a.x, a.y, b.x, b.y); SelectObject(dc, GetStockObject(NULL_BRUSH)); };
    switch (ic) {
    case IC_HOME:
        poly({P(10, 50), P(50, 14), P(90, 50)}, false, false);
        poly({P(22, 44), P(22, 86), P(78, 86), P(78, 44)}, false, false);
        poly({P(42, 86), P(42, 62), P(58, 62), P(58, 86)}, false, false);
        break;
    case IC_BRAIN:
        circ(12, 14, 88, 86, false); line(50, 14, 50, 86); line(50, 36, 30, 46); line(50, 62, 70, 52); line(50, 50, 34, 66);
        break;
    case IC_BOLT: poly({P(58, 4), P(20, 56), P(46, 56), P(40, 96), P(80, 40), P(54, 40)}, true, true); break;
    case IC_BARS: rect(12, 56, 32, 90, true); rect(40, 34, 60, 90, true); rect(68, 12, 88, 90, true); break;
    case IC_ROCKET:
        poly({P(50, 4), P(68, 30), P(68, 68), P(32, 68), P(32, 30)}, true, true);
        poly({P(32, 52), P(16, 76), P(32, 68)}, true, true); poly({P(68, 52), P(84, 76), P(68, 68)}, true, true); poly({P(42, 74), P(50, 96), P(58, 74)}, true, true);
        break;
    case IC_GEAR: {
        circ(24, 24, 76, 76, false); circ(38, 38, 62, 62, false);
        for (int k = 0; k < 8; ++k) {
            const double a = k * 3.14159265358979 / 4.0;
            line(50 + (int)(30 * std::cos(a)), 50 + (int)(30 * std::sin(a)), 50 + (int)(44 * std::cos(a)), 50 + (int)(44 * std::sin(a)));
        }
        break;
    }
    case IC_CPU:
        rect(24, 24, 76, 76, false); rect(38, 38, 62, 62, false);
        for (int i = 0; i < 3; ++i) { int v = 38 + i * 12; line(v, 8, v, 24); line(v, 76, v, 92); line(8, v, 24, v); line(76, v, 92, v); }
        break;
    case IC_RAM:
        rrect(4, 30, 96, 70, 8); rect(14, 40, 26, 58, false); rect(34, 40, 46, 58, false); rect(54, 40, 66, 58, false); rect(74, 40, 86, 58, false);
        for (int i = 0; i < 6; ++i) line(14 + i * 14, 70, 14 + i * 14, 80);
        break;
    case IC_GPU:
        rrect(4, 26, 96, 74, 10); circ(16, 36, 44, 64, false); circ(54, 36, 82, 64, false); circ(26, 46, 34, 54, true); circ(64, 46, 72, 54, true);
        break;
    case IC_THERMO: rrect(40, 6, 60, 68, 20); circ(28, 58, 72, 98, false); line(50, 24, 50, 70); break;
    case IC_PULSE: poly({P(2, 50), P(26, 50), P(38, 18), P(54, 84), P(66, 38), P(74, 50), P(98, 50)}, false, false); break;
    case IC_SHIELD:
        poly({P(50, 4), P(88, 18), P(88, 50), P(50, 96), P(12, 50), P(12, 18)}, false, true); poly({P(32, 48), P(46, 62), P(70, 34)}, false, false);
        break;
    case IC_SPARK: poly({P(50, 2), P(60, 40), P(98, 50), P(60, 60), P(50, 98), P(40, 60), P(2, 50), P(40, 40)}, true, true); break;
    case IC_GAMEPAD: rrect(4, 28, 96, 76, 30); line(26, 42, 26, 62); line(16, 52, 36, 52); circ(62, 42, 70, 50, true); circ(74, 54, 82, 62, true); break;
    case IC_CODE: poly({P(34, 26), P(10, 50), P(34, 74)}, false, false); poly({P(66, 26), P(90, 50), P(66, 74)}, false, false); line(56, 20, 44, 80); break;
    case IC_FILM:
        rect(12, 12, 88, 88, false); line(30, 12, 30, 88); line(70, 12, 70, 88);
        for (int y : {30, 48, 66}) { line(12, y, 30, y); line(70, y, 88, y); }
        break;
    case IC_MONITOR: rrect(8, 14, 92, 68, 8); line(50, 68, 50, 84); line(30, 88, 70, 88); break;
    case IC_SCALE:
        line(50, 14, 50, 86); line(28, 88, 72, 88); line(14, 28, 86, 28);
        poly({P(14, 28), P(2, 58), P(26, 58)}, false, true); poly({P(86, 28), P(74, 58), P(98, 58)}, false, true);
        break;
    case IC_WIN: rect(8, 14, 47, 47, true); rect(53, 8, 92, 47, true); rect(8, 53, 47, 86, true); rect(53, 53, 92, 92, true); break;
    case IC_BULB: circ(24, 6, 76, 58, false); line(38, 72, 62, 72); line(42, 84, 58, 84); line(44, 58, 44, 68); line(56, 58, 56, 68); break;
    case IC_DOC:
        poly({P(24, 6), P(60, 6), P(80, 26), P(80, 94), P(24, 94)}, false, true);
        line(34, 48, 68, 48); line(34, 62, 68, 62); line(34, 76, 68, 76);
        break;
    case IC_WAND: line(10, 90, 60, 40); poly({P(72, 6), P(77, 22), P(94, 28), P(77, 34), P(72, 50), P(67, 34), P(50, 28), P(67, 22)}, true, true); break;
    case IC_CHECK: poly({P(16, 54), P(40, 78), P(86, 26)}, false, false); break;
    case IC_PHONE: rrect(26, 4, 74, 96, 12); line(42, 14, 58, 14); circ(44, 80, 56, 90, true); break;
    }
    SelectObject(dc, op);
    SelectObject(dc, ob);
    DeleteObject(pen);
    DeleteObject(fillBr);
}

// ---------------------------------------------------------------- charts ----
void areaFill(HDC dc, const std::vector<POINT>& pts, int bottom, COLORREF bg, COLORREF col, double alpha) {
    if (pts.size() < 2) return;
    std::vector<POINT> poly = pts;
    poly.push_back({pts.back().x, bottom});
    poly.push_back({pts.front().x, bottom});
    HRGN rgn = CreatePolygonRgn(poly.data(), (int)poly.size(), WINDING);
    if (!rgn) return;
    SelectClipRgn(dc, rgn);
    LONG top = bottom;
    for (auto& p : pts) top = std::min(top, p.y);
    const int bands = 10;
    const double bh = std::max(1.0, (double)(bottom - top) / bands);
    for (int k = 0; k < bands; ++k) {
        const int y0 = (int)(top + k * bh), y1 = k == bands - 1 ? bottom : (int)(top + (k + 1) * bh);
        fillRect(dc, mk(pts.front().x - 1, y0, pts.back().x + 2, y1), blend(bg, col, alpha * (1.0 - 0.9 * k / (bands - 1))));
    }
    SelectClipRgn(dc, nullptr);
    DeleteObject(rgn);
}

// One series over the time window [t0, t1] (nowSec() units) inside r. ymax = value at the top edge.
void plotSeries(HDC dc, RECT r, const std::deque<double>& val, double ymax, double t0, double t1, COLORREF col, double fillAlpha, COLORREF bg, int lineW, bool glow = false) {
    const size_t n = std::min(val.size(), hTime.size());
    if (n < 2 || t1 <= t0) return;
    const double w = (double)(r.right - r.left), h = (double)(r.bottom - r.top);
    size_t lo = 0, hi = n;
    while (lo < hi) { const size_t mid = (lo + hi) / 2; if (hTime[mid] < t0) lo = mid + 1; else hi = mid; }
    const size_t start = lo > 0 ? lo - 1 : 0;
    const size_t cnt = n - start;
    const size_t stride = std::max<size_t>(1, cnt / (size_t)std::max(1, (int)w));
    std::vector<POINT> pts;
    auto add = [&](size_t i) {
        double x = r.left + (hTime[i] - t0) / (t1 - t0) * w;
        x = std::clamp(x, (double)r.left, (double)r.right);
        const double y = r.bottom - std::clamp(val[i] / ymax, 0.0, 1.0) * h;
        pts.push_back({(LONG)x, (LONG)y});
    };
    for (size_t i = start; i < n; i += stride) add(i);
    if ((n - 1 - start) % stride != 0) add(n - 1);
    if (pts.size() < 2) return;
    if (fillAlpha > 0) areaFill(dc, pts, r.bottom, bg, col, fillAlpha);
    if (glow) {   // soft halo under the line
        HPEN gp = CreatePen(PS_SOLID, std::max(1, lineW) * 3, blend(bg, col, 0.20));
        HGDIOBJ og = SelectObject(dc, gp);
        Polyline(dc, pts.data(), (int)pts.size());
        SelectObject(dc, og);
        DeleteObject(gp);
    }
    HPEN lp = CreatePen(PS_SOLID, std::max(1, lineW), col);
    HGDIOBJ op = SelectObject(dc, lp);
    Polyline(dc, pts.data(), (int)pts.size());
    SelectObject(dc, op);
    DeleteObject(lp);
}

COLORREF gaugeColor(double t) { return t < 0.55 ? blend(C_GREEN, C_AMBER, t / 0.55) : blend(C_AMBER, C_RED, std::min(1.0, (t - 0.55) / 0.45)); }

void drawGauge(HDC dc, int cx, int cy, int rad, int thick, double frac, COLORREF solid = CLR_NONE) {
    const double PI = 3.14159265358979, a0 = 210.0, sweep = 240.0;
    auto at = [&](double deg) { const double r = deg * PI / 180.0; return POINT{(LONG)(cx + rad * std::cos(r)), (LONG)(cy - rad * std::sin(r))}; };
    LOGBRUSH lb{BS_SOLID, RGB(38, 46, 60), 0};
    auto mkPen = [&](COLORREF c) { LOGBRUSH l{BS_SOLID, c, 0}; return ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_ENDCAP_ROUND | PS_JOIN_ROUND, (DWORD)thick, &l, 0, nullptr); };
    (void)lb;
    {   // track
        std::vector<POINT> v;
        for (double a = a0; a >= a0 - sweep - 0.01; a -= 3.0) v.push_back(at(a));
        HPEN p = mkPen(RGB(38, 46, 60));
        HGDIOBJ op = SelectObject(dc, p);
        Polyline(dc, v.data(), (int)v.size());
        SelectObject(dc, op);
        DeleteObject(p);
    }
    frac = std::clamp(frac, 0.0, 1.0);
    if (frac <= 0.005) return;
    const double end = a0 - sweep * frac;
    const double step = 6.0;
    for (double a = a0; a > end; a -= step) {
        const double b = std::max(end, a - step - 1.5);
        std::vector<POINT> v{at(a), at((a + b) / 2), at(b)};
        HPEN p = mkPen(solid != CLR_NONE ? solid : gaugeColor((a0 - (a + b) / 2) / sweep));
        HGDIOBJ op = SelectObject(dc, p);
        Polyline(dc, v.data(), (int)v.size());
        SelectObject(dc, op);
        DeleteObject(p);
    }
    const POINT e = at(end);   // end marker
    const int rr = std::max(2, thick / 2 - S(1));
    HBRUSH b = CreateSolidBrush(solid != CLR_NONE ? blend(solid, RGB(255, 255, 255), 0.45) : RGB(255, 214, 80));
    HPEN np = (HPEN)GetStockObject(NULL_PEN);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, np);
    Ellipse(dc, e.x - rr, e.y - rr, e.x + rr, e.y + rr);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(b);
}

// ---------------------------------------------------------------- misc helpers ----
std::wstring uptimeText() {
    const ULONGLONG s = GetTickCount64() / 1000;
    const unsigned d = (unsigned)(s / 86400), h = (unsigned)((s / 3600) % 24), m = (unsigned)((s / 60) % 60);
    return d ? wfmt(L"Uptime: %ud %uh", d, h) : wfmt(L"Uptime: %uh %um", h, m);
}
std::wstring clockLabel(double wallSec, bool withSec) {
    long s = (long)std::floor(wallSec) % 86400;
    if (s < 0) s += 86400;
    return withSec ? wfmt(L"%02d:%02d:%02d", (int)(s / 3600), (int)((s / 60) % 60), (int)(s % 60)) : wfmt(L"%02d:%02d", (int)(s / 3600), (int)((s / 60) % 60));
}
struct SysState { const wchar_t* text; COLORREF col; };
SysState sysState() {
    if (!g_running) return {L"MONITORING PAUSED", C_MUTED};
    if (!g_haveRes) return {L"STARTING", C_CYAN};
    bool crit = g_res.mem.valid && g_res.mem.level >= intel::PressureLevel::High, warn = false;
    for (auto& r : g_res.recs) { if (r.severity == intel::Severity::Critical) crit = true; else if (r.severity == intel::Severity::Warning) warn = true; }
    if (crit) return {L"ATTENTION NEEDED", C_RED};
    if (warn) return {L"SYSTEM BUSY", C_AMBER};
    return {L"SYSTEM HEALTHY", C_GREEN};
}
COLORREF pressureColor(intel::PressureLevel l) { return l >= intel::PressureLevel::High ? C_RED : l == intel::PressureLevel::Moderate ? C_AMBER : C_GREEN; }

void tag(HDC dc, RECT r, const wchar_t* label, COLORREF col) {
    fillRR(dc, r, S(8), blend(C_CARD, col, 0.16), blend(C_CARD, col, 0.45));
    text(dc, label, r.left, r.top, r.right - r.left, r.bottom - r.top, fSmall, col, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
}
void cardTitle(HDC dc, RECT c, Icon ic, COLORREF icol, const wchar_t* title) {
    drawIcon(dc, ic, c.left + S(16), c.top + S(14), S(22), icol);
    text(dc, title, c.left + S(46), c.top + S(11), c.right - c.left - S(60), S(28), fMid, C_TEXT);
}
void drawSwitch(HDC dc, RECT r, bool on, bool en) {
    const COLORREF track = !en ? RGB(30, 37, 50) : on ? C_ACC : RGB(46, 56, 74);
    fillRR(dc, r, r.bottom - r.top, track, track);
    const int d = r.bottom - r.top - S(6), x = on ? r.right - S(3) - d : r.left + S(3);
    HBRUSH b = CreateSolidBrush(en ? RGB(240, 246, 255) : RGB(110, 120, 140));
    HPEN np = (HPEN)GetStockObject(NULL_PEN);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, np);
    Ellipse(dc, x, r.top + S(3), x + d, r.top + S(3) + d);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(b);
}

// ---------------------------------------------------------------- settings actions ----
void setIntervalMs(HWND hwnd, int ms) {
    g_cfg.s.adaptiveInterval = false;
    g_cfg.s.intervalMs = ms;
    g_cfg.save();
    if (g_running) SetTimer(hwnd, TIMER_MAIN, (UINT)ms, nullptr);
    logInfo(wfmt(L"Interval set to %d ms by the user (adaptive interval off)", ms));
    InvalidateRect(hwnd, nullptr, FALSE);
}
void toggleAutoInterval(HWND hwnd) {
    g_cfg.s.adaptiveInterval = !g_cfg.s.adaptiveInterval;
    g_cfg.save();
    if (g_running) SetTimer(hwnd, TIMER_MAIN, (UINT)curInterval(), nullptr);
    logInfo(g_cfg.s.adaptiveInterval ? L"Adaptive interval switched ON by the user" : L"Adaptive interval switched OFF by the user");
    InvalidateRect(hwnd, nullptr, FALSE);
}
void toggleDebugLog(HWND hwnd) {
    g_cfg.s.debugLog = !g_cfg.s.debugLog;
    g_cfg.save();
    logInfo(g_cfg.s.debugLog ? L"Debug logging will be ON from the next start" : L"Debug logging will be OFF from the next start");
    InvalidateRect(hwnd, nullptr, FALSE);
}

// Dashboard "Build Plan": plan only the parts ticked in Recommended Plan, then open the Adaptive page to review + approve.
void dashBuildPlan(HWND hwnd) {
    if ((intel::TaskMode)g_cfg.s.taskMode == intel::TaskMode::Balanced) { MessageBoxW(hwnd, L"Balanced mode keeps normal Windows behaviour.\n\nPick Gaming, Coding, Video Editing or Heavy Task in Task Mode first.", L"QUADREST", MB_OK | MB_ICONINFORMATION); return; }
    if (!g_cfg.s.optIdle && !g_cfg.s.optRam) { MessageBoxW(hwnd, L"Tick \"Reduce idle background apps\" or \"Free memory\" first.\n\nThe Windows file cache is released from the Optimizer page (Optimize Now), because it asks for its own approval.", L"QUADREST", MB_OK | MB_ICONINFORMATION); return; }
    if (g_sessionRunning) { MessageBoxW(hwnd, L"A session is already active. Press Restore Defaults on the Adaptive or Optimizer page first.", L"QUADREST", MB_OK | MB_ICONINFORMATION); return; }
    if (!g_cfg.s.autoDetect) {
        if (MessageBoxW(hwnd, L"To plan changes QUADREST has to know which programs are running.\n\nTurn Task Detection ON now? (It reads program names locally only; nothing is stored or sent.)\n\nAfter a few seconds press Build Plan again.", L"QUADREST", MB_YESNO | MB_ICONQUESTION) == IDYES) toggleDetection(hwnd);
        return;
    }
    g_plan.actions.clear(); g_havePlan = false;
    buildPlan(hwnd);
    if (!g_havePlan) return;
    g_plan.actions.erase(std::remove_if(g_plan.actions.begin(), g_plan.actions.end(), [](const opt::PlannedAction& a) {
        return a.kind == opt::ActionKind::TrimMemory ? !g_cfg.s.optRam : !g_cfg.s.optIdle; }), g_plan.actions.end());
    if (g_plan.actions.empty()) {
        std::wstring why;
        for (auto& n : g_plan.notes) why += L"• " + fromUtf8(n) + L"\n";
        g_havePlan = false;
        MessageBoxW(hwnd, (L"Nothing worth changing right now.\n\n" + why).c_str(), L"QUADREST", MB_OK | MB_ICONINFORMATION);
    } else g_page = 2;   // review the proposed changes, untick any, then Apply Selected
    InvalidateRect(hwnd, nullptr, FALSE);
}

// ---------------------------------------------------------------- themes + backdrop + health ----
struct Theme { const wchar_t* name; COLORREF acc, sideTop, sideBot; };
const Theme kThemes[5] = {
    {L"Ocean", RGB(36, 178, 255), RGB(10, 16, 28), RGB(8, 46, 104)},
    {L"Neon", RGB(176, 104, 255), RGB(16, 10, 30), RGB(62, 20, 112)},
    {L"Emerald", RGB(34, 218, 140), RGB(8, 20, 22), RGB(8, 72, 62)},
    {L"Sunset", RGB(255, 142, 56), RGB(26, 13, 10), RGB(112, 48, 14)},
    {L"Rose", RGB(255, 88, 152), RGB(26, 10, 18), RGB(112, 18, 62)},
};
void applyTheme(int i) {
    const Theme& t = kThemes[std::clamp(i, 0, 4)];
    C_ACC = t.acc; C_SIDE_TOP = t.sideTop; C_SIDE_BOT = t.sideBot;
    C_SIDE_SEL = blend(t.sideTop, t.acc, 0.38);
}

void paintBackdrop(HDC dc, int W, int H, int SW) {
    for (int y = 0; y < H; y += 3) fillRect(dc, mk(0, y, W, y + 3), blend(RGB(7, 11, 19), RGB(11, 17, 28), (double)y / H));
    // two soft accent glows (concentric discs, each a hair brighter toward the centre)
    HPEN np = (HPEN)GetStockObject(NULL_PEN);
    HGDIOBJ op = SelectObject(dc, np);
    auto glow = [&](int cx, int cy, int rad, double maxA) {
        for (int k = 0; k < 14; ++k) {
            const int r = rad - rad * k / 15;
            HBRUSH b = CreateSolidBrush(blend(blend(RGB(7, 11, 19), RGB(11, 17, 28), (double)std::clamp(cy, 0, H) / H), C_ACC, maxA * (k + 1) / 14.0));
            HGDIOBJ ob = SelectObject(dc, b);
            Ellipse(dc, cx - r, cy - r, cx + r, cy + r);
            SelectObject(dc, ob);
            DeleteObject(b);
        }
    };
    glow(W - S(120), S(40), S(420), 0.10);
    glow(SW + S(260), H - S(60), S(360), 0.06);
    SelectObject(dc, op);
}

intel::HealthScore currentHealth() {
    intel::HealthInput in;
    if (g_have) {
        in.cpuPct = g_cur.cpuTotal; in.ramPct = g_cur.ramLoadPct;
        in.tempOk = g_cur.cpuTempOk || g_cur.gpuTempOk; in.tempC = g_cur.cpuTempOk ? g_cur.cpuTempC : g_cur.gpuTempC;
        in.diskOk = g_cur.diskOk; in.diskActivePct = g_cur.diskActivePct; in.diskLatencyMs = g_cur.diskLatencyMs;
    }
    if (g_haveRes && g_res.mem.valid) in.memPressureScore = g_res.mem.score;
    return intel::computeHealth(in);
}
COLORREF healthColor(int score) { return score >= 85 ? C_GREEN : score >= 70 ? C_CYAN : score >= 50 ? C_AMBER : C_RED; }

// ---------------------------------------------------------------- sidebar + header + status bar ----
void paintSidebar(HDC dc, int SW, int H) {
    for (int y = 0; y < H; y += 2) {
        const double t = (double)y / (double)H;
        fillRect(dc, mk(0, y, SW, y + 2), blend(C_SIDE_TOP, C_SIDE_BOT, t * t));
    }
    fillRect(dc, mk(SW - std::max(1, S(1)), 0, SW, H), blend(C_SIDE_BOT, C_ACC, 0.25));

    // logo: ring with a tail
    {
        const int lx = S(26), ly = S(26), ls = S(42), th = std::max(3, S(6));
        const double PI = 3.14159265358979;
        LOGBRUSH lbr{BS_SOLID, C_ACC, 0};
        HPEN p = ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_ENDCAP_ROUND | PS_JOIN_ROUND, (DWORD)th, &lbr, 0, nullptr);
        HGDIOBJ op = SelectObject(dc, p);
        std::vector<POINT> v;
        for (double a = 60; a <= 345; a += 6) { const double r = a * PI / 180.0; v.push_back({(LONG)(lx + ls / 2 + (ls / 2 - th) * std::cos(r)), (LONG)(ly + ls / 2 - (ls / 2 - th) * std::sin(r))}); }
        Polyline(dc, v.data(), (int)v.size());
        SelectObject(dc, op);
        DeleteObject(p);
        LOGBRUSH lb2{BS_SOLID, RGB(120, 215, 255), 0};
        HPEN p2 = ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_ENDCAP_ROUND, (DWORD)th, &lb2, 0, nullptr);
        op = SelectObject(dc, p2);
        MoveToEx(dc, lx + ls * 55 / 100, ly + ls * 55 / 100, nullptr);
        LineTo(dc, lx + ls - th, ly + ls - th);
        SelectObject(dc, op);
        DeleteObject(p2);
    }
    text(dc, L"QUADREST", S(80), S(20), SW - S(90), S(30), fLogo, C_TEXT);
    if (g_lic.effective != saas::Edition::Free) {
        std::wstring badge = W8(saas::planFor(g_lic.effective).name);
        for (auto& ch : badge) ch = (wchar_t)towupper(ch);
        const int bw = std::min(SW - S(10) - S(168), S(30) + (int)badge.size() * S(5));
        RECT pb = mk(S(168), S(24), S(168) + bw, S(42));
        fillRR(dc, pb, S(8), blend(C_ORANGE, C_CARD, 0.28), blend(C_ORANGE, C_CARD, 0.10));
        text(dc, badge, pb.left, pb.top, pb.right-pb.left, pb.bottom-pb.top, fSmall, RGB(255,220,120), DT_CENTER|DT_SINGLELINE|DT_VCENTER);
    }
    text(dc, L"Monitor \u2022 Optimize \u2022 Perform", S(80), S(48), SW - S(90), S(18), fSmall, C_MUTED);

    // navigation
    const Icon icons[kNavCount] = {IC_HOME, IC_BRAIN, IC_BOLT, IC_BARS, IC_ROCKET, IC_PHONE, IC_GEAR, IC_PULSE, IC_WIN, IC_SPARK, IC_DOC, IC_PULSE, IC_SHIELD, IC_CODE, IC_DOC, IC_CHECK, IC_BULB};
    int y = S(110);
    const int h = S(36), gap = S(2);
    for (int pos = 0; pos < kNavCount; ++pos) {
        const int i = kNavOrder[pos];
        if (i == 9) continue;   // removed Plans page
        RECT r = mk(S(10), y, SW - S(12), y + h);
        const bool sel = g_page == i, hot = g_hover == ID_NAV0 + i;
        if (sel) {
            gradRR(dc, r, S(14), blend(C_SIDE_SEL, C_ACC, 0.30), blend(C_SIDE_SEL, C_SIDE_BOT, 0.35), blend(C_SIDE_SEL, C_ACC, 0.55));
            fillRR(dc, mk(r.left + S(3), r.top + S(10), r.left + S(7), r.bottom - S(10)), S(4), C_ACC, C_ACC);
        } else if (hot) fillRR(dc, r, S(14), RGB(16, 30, 54), RGB(16, 30, 54));
        drawIcon(dc, icons[i], r.left + S(18), r.top + S(12), S(24), sel ? RGB(255, 255, 255) : (hot ? C_TEXT : RGB(170, 184, 208)));
        text(dc, kNavNames[i], r.left + S(56), r.top, r.right - r.left - S(60), h, fNav, sel || hot ? C_TEXT : RGB(190, 200, 218));
        hitArea(ID_NAV0 + i, r);
        y += h + gap;
    }

    // safety card
    RECT c = mk(S(14), H - S(116), SW - S(16), H - S(30));
    gradRR(dc, c, S(14), blend(C_SIDE_BOT, RGB(255, 255, 255), 0.07), blend(C_SIDE_TOP, C_SIDE_BOT, 0.5), blend(C_SIDE_BOT, C_ACC, 0.35));
    drawIcon(dc, IC_SHIELD, c.left + S(14), c.top + S(18), S(28), C_GREEN);
    text(dc, L"Safe & Reversible", c.left + S(54), c.top + S(14), c.right - c.left - S(60), S(22), fMid, C_TEXT);
    para(dc, L"Your system is always in control.", c.left + S(54), c.top + S(38), c.right - c.left - S(62), S(40), fSmall, C_MUTED);
}

void paintHeader(HDC dc, int SW, int W, int HH) {
    const int x0 = SW + S(24);
    const wchar_t* title = kPageTitles[std::clamp(g_page, 0, kNavCount - 1)];
    text(dc, title, x0, S(16), W - x0 - S(300), S(52), fTitle, C_TEXT);
    RECT cr{0, 0, 0, 0};
    SelectObject(dc, fTitle);
    DrawTextW(dc, title, -1, &cr, DT_CALCRECT | DT_SINGLELINE);
    // status pill
    const SysState st = sysState();
    RECT mr{0, 0, 0, 0};
    SelectObject(dc, fMid);
    DrawTextW(dc, st.text, -1, &mr, DT_CALCRECT | DT_SINGLELINE);
    RECT pill = mk(x0 + cr.right + S(18), S(24), x0 + cr.right + S(18) + (mr.right - mr.left) + S(62), S(60));
    if (pill.right < W - S(330)) {
        fillRR(dc, pill, S(36), blend(C_BG, st.col, 0.14), blend(C_BG, st.col, 0.7));
        HBRUSH b = CreateSolidBrush(st.col);
        HPEN np = (HPEN)GetStockObject(NULL_PEN);
        HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, np);
        Ellipse(dc, pill.left + S(10), pill.top + S(8), pill.left + S(30), pill.top + S(28));
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(b);
        drawIcon(dc, IC_CHECK, pill.left + S(13), pill.top + S(11), S(14), C_BG);
        text(dc, st.text, pill.left + S(40), pill.top, pill.right - pill.left - S(44), pill.bottom - pill.top, fMid, st.col);
    }
    if (pill.right + S(150) < W - S(330)) {   // health score badge (click -> Performance page)
        const intel::HealthScore hs = currentHealth();
        const COLORREF hc = g_have ? healthColor(hs.overall) : C_MUTED;
        RECT hb = mk(pill.right + S(12), S(24), pill.right + S(12) + S(132), S(60));
        const bool hot = g_hover == ID_NAV0 + 7;
        gradRR(dc, hb, S(36), blend(C_CARD, hc, hot ? 0.28 : 0.16), blend(C_CARD2, hc, 0.06), blend(C_BORDER, hc, 0.55));
        text(dc, g_have ? wfmt(L"Health  %d", hs.overall) : std::wstring(L"Health  --"), hb.left, hb.top, hb.right - hb.left, hb.bottom - hb.top, fMid, hc, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
        hitArea(ID_NAV0 + 7, hb);
    }
    // right: OS + uptime + live dot (click = start / stop monitoring)
    const int dotX = W - S(34);
    fillRect(dc, mk(dotX - S(26), S(24), dotX - S(25), S(62)), C_BORDER);
    {
        const COLORREF dc2 = g_running ? C_GREEN : C_AMBER;
        const int rr = g_hover == ID_MON_TOGGLE ? S(8) : S(6);
        HBRUSH b = CreateSolidBrush(dc2);
        HPEN np = (HPEN)GetStockObject(NULL_PEN);
        HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, np);
        Ellipse(dc, dotX - rr, S(43) - rr, dotX + rr, S(43) + rr);
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(b);
        hitArea(ID_MON_TOGGLE, mk(dotX - S(16), S(26), dotX + S(16), S(60)));
    }
    const int tx = dotX - S(26) - S(18), tw = S(280);
    {
        const platform::OsInfo& os = g_os;
        drawOsLogo(dc, os.logoKey, tx - tw - S(34), S(24), S(30));
        std::wstring line1 = fromUtf8(os.displayName());
        std::wstring line2 = fromUtf8(os.displayVersion());
        if (!os.arch.empty()) { if (!line2.empty() && line2 != L"Not available") line2 += L" | "; line2 += fromUtf8(os.arch); }
        if (line1.empty()) line1 = g_mon.hardware().os;
        text(dc, line1, tx - tw, S(18), tw, S(22), fBody, C_TEXT, DT_RIGHT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        text(dc, line2.empty() ? uptimeText() : (line2 + L"   " + uptimeText()), tx - tw, S(42), tw, S(20), fSmall, C_MUTED, DT_RIGHT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    }
    (void)HH;
}

void paintStatusBar(HDC dc, int SW, int W, int H, int SB) {
    const int y = H - SB;
    fillRect(dc, mk(SW, y, W, y + 1), RGB(26, 34, 50));
    const bool active = g_ctl && g_ctl->activeCount() > 0;
    const COLORREF col = g_running ? C_GREEN : C_AMBER;
    HPEN p = CreatePen(PS_SOLID, std::max(1, S(2)), col);
    HGDIOBJ op = SelectObject(dc, p), ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Ellipse(dc, SW + S(26), y + S(12), SW + S(42), y + S(28));
    SelectObject(dc, op);
    SelectObject(dc, ob);
    DeleteObject(p);
    std::wstring s = std::wstring(g_running ? L"Monitoring" : L"Paused") + L"   \u2022   " +
                     (active ? wfmt(L"%u reversible change(s) active", (unsigned)g_ctl->activeCount()) : std::wstring(L"No changes applied"));
    text(dc, s, SW + S(52), y, S(400), SB, fBody, C_TEXT);
    std::wstring r = wfmt(L"Mode: %ls%ls  \u2022  %d ms  \u2022  %u samples", wmode((intel::TaskMode)g_cfg.s.taskMode), forcedMode() ? L" (set by your organization)" : L"", curInterval(), g_samples);
    text(dc, r, SW + S(456), y, W - SW - S(456) - S(330), SB, fSmall, C_MUTED, DT_RIGHT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    drawIcon(dc, IC_SHIELD, W - S(300), y + S(10), S(20), C_ACC);
    text(dc, L"Your data stays on your device.", W - S(272), y, S(260), SB, fSmall, C_MUTED, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
}

// ---------------------------------------------------------------- Dashboard ----
void statCard(HDC dc, RECT r, Icon ic, COLORREF col, const wchar_t* label, const std::wstring& value, bool valueOk, const std::wstring& sub,
              const std::deque<double>& hist, double ymax, int goId, double t0, double t1) {
    const bool hot = g_hover == goId;
    fillCard(dc, r, S(16), hot ? blend(C_BORDER, col, 0.75) : blend(C_BORDER, col, 0.28), col, hot ? 0.20 : 0.11);
    if (valueOk) plotSeries(dc, mk(r.left + S(10), r.top + S(86), r.right - S(10), r.bottom - S(10)), hist, ymax, t0, t1, col, 0.34, blend(C_CARD, col, 0.07), std::max(1, S(2)));
    RECT badge = mk(r.left + S(16), r.top + S(16), r.left + S(60), r.top + S(60));   // icon in a tinted tile
    gradRR(dc, badge, S(14), blend(C_CARD, col, 0.34), blend(C_CARD, col, 0.14), blend(C_CARD, col, 0.55));
    drawIcon(dc, ic, badge.left + S(10), badge.top + S(10), S(24), col);
    text(dc, label, r.left + S(72), r.top + S(14), r.right - r.left - S(84), S(22), fBody, C_TEXT);
    text(dc, sub, r.left + S(72) + S(52), r.top + S(14), r.right - r.left - S(72) - S(52) - S(12), S(22), fSmall, C_MUTED, DT_RIGHT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    text(dc, value, r.left + S(72), r.top + S(34), r.right - r.left - S(84), S(48), fBig, valueOk ? C_TEXT : C_MUTED);
    hitArea(goId, r);
}

void paintLive(HDC dc, RECT c, double now) {
    fillCard(dc, c, S(16), C_BORDER);
    cardTitle(dc, c, IC_PULSE, C_ACC, L"Live Performance");
    // range tabs
    const wchar_t* rn[4] = {L"1m", L"5m", L"15m", L"1h"};
    int tx = c.right - S(16) - 4 * S(48);
    for (int i = 0; i < 4; ++i) {
        RECT t = mk(tx + i * S(48), c.top + S(12), tx + i * S(48) + S(44), c.top + S(40));
        const bool sel = g_range == i, hot = g_hover == ID_RANGE0 + i;
        if (sel) fillRR(dc, t, S(8), C_ACC, C_ACC); else if (hot) fillRR(dc, t, S(8), RGB(24, 33, 50), RGB(24, 33, 50));
        text(dc, rn[i], t.left, t.top, t.right - t.left, t.bottom - t.top, fSmall, sel ? RGB(5, 18, 32) : C_TEXT, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
        hitArea(ID_RANGE0 + i, t);
    }
    // legend
    const struct { const wchar_t* n; COLORREF col; } lg[3] = {{L"CPU", C_BLUE}, {L"RAM", C_GREEN}, {L"GPU", C_PURPLE}};
    int lx = c.left + (c.right - c.left) / 2 - S(110);
    for (auto& l : lg) {
        HBRUSH b = CreateSolidBrush(l.col);
        HPEN np = (HPEN)GetStockObject(NULL_PEN);
        HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, np);
        Ellipse(dc, lx, c.top + S(52), lx + S(10), c.top + S(62));
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(b);
        text(dc, l.n, lx + S(16), c.top + S(46), S(50), S(22), fSmall, C_TEXT);
        lx += S(80);
    }
    // plot area
    RECT pa = mk(c.left + S(56), c.top + S(76), c.right - S(18), c.bottom - S(36));
    if (pa.bottom - pa.top < S(40)) return;
    const double R = kRangeSec[g_range];
    const double t1 = now, t0 = now - R;
    for (int i = 0; i <= 4; ++i) {   // horizontal grid + labels
        const int y = pa.bottom - (pa.bottom - pa.top) * i / 4;
        fillRect(dc, mk(pa.left, y, pa.right, y + 1), RGB(30, 38, 54));
        text(dc, wfmt(L"%d%%", i * 25), c.left + S(10), y - S(10), S(42), S(20), fSmall, C_MUTED, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
    }
    SYSTEMTIME st; GetLocalTime(&st);
    const double wallNow = st.wHour * 3600.0 + st.wMinute * 60.0 + st.wSecond;
    for (int i = 0; i <= 4; ++i) {   // vertical grid + clock labels
        const int x = pa.left + (pa.right - pa.left) * i / 4;
        fillRect(dc, mk(x, pa.top, x + 1, pa.bottom), RGB(26, 33, 48));
        const double tt = t0 + R * i / 4.0, wall = wallNow - (nowSec() - tt);
        text(dc, clockLabel(wall, R <= 60), x - S(40), pa.bottom + S(6), S(80), S(20), fSmall, C_MUTED, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
    }
    if (hTime.size() < 2) { text(dc, L"Collecting samples...", pa.left, pa.top, pa.right - pa.left, pa.bottom - pa.top, fBody, C_MUTED, DT_CENTER | DT_SINGLELINE | DT_VCENTER); return; }
    plotSeries(dc, pa, hGpu, 100, t0, t1, C_PURPLE, 0.0, C_CARD, std::max(1, S(2)), true);
    plotSeries(dc, pa, hCpu, 100, t0, t1, C_BLUE, 0.20, C_CARD, std::max(1, S(2)), true);
    plotSeries(dc, pa, hRam, 100, t0, t1, C_GREEN, 0.18, C_CARD, std::max(1, S(2)), true);
}

void paintTaskMode(HDC dc, RECT c) {
    fillCard(dc, c, S(16), C_BORDER);
    cardTitle(dc, c, IC_BOLT, C_ACC, L"Task Mode");
    const struct { int mode; Icon ic; const wchar_t* n; } rows[5] = {{1, IC_GAMEPAD, L"Gaming"}, {2, IC_CODE, L"Coding"}, {3, IC_FILM, L"Video Editing"}, {4, IC_MONITOR, L"Heavy Task"}, {0, IC_SCALE, L"Balanced"}};
    const int top = c.top + S(52), gap = S(6), avail = c.bottom - S(14) - top;
    const int rh = std::clamp((avail - 4 * gap) / 5, S(28), S(50));
    for (int i = 0; i < 5; ++i) {
        RECT r = mk(c.left + S(14), top + i * (rh + gap), c.right - S(14), top + i * (rh + gap) + rh);
        const bool sel = g_cfg.s.taskMode == rows[i].mode, hot = g_hover == ID_TASK0 + rows[i].mode;
        fillRR(dc, r, S(10), sel ? blend(C_CARD, C_ACC, 0.12) : (hot ? RGB(22, 30, 44) : C_CARD2), sel ? C_ACC : C_BORDER);
        drawIcon(dc, rows[i].ic, r.left + S(14), r.top + (rh - S(22)) / 2, S(22), sel ? C_ACC : RGB(160, 172, 195));
        text(dc, rows[i].n, r.left + S(50), r.top, r.right - r.left - S(90), rh, fBody, sel ? C_ACC : C_TEXT);
        if (sel) drawIcon(dc, IC_CHECK, r.right - S(34), r.top + (rh - S(16)) / 2, S(18), C_ACC);
        hitArea(ID_TASK0 + rows[i].mode, r, !forcedMode());
    }
}

void paintMemoryCard(HDC dc, RECT c) {
    fillCard(dc, c, S(16), g_hover == ID_GOTO0 + 1 ? blend(C_BORDER, C_GREEN, 0.5) : C_BORDER);
    cardTitle(dc, c, IC_RAM, C_GREEN, L"Memory Pressure");
    const intel::MemoryAssessment& a = g_res.mem;
    const bool ok = g_haveRes && a.valid;
    const int innerTop = c.top + S(50), innerH = c.bottom - S(12) - innerTop;
    const int thick = std::max(6, S(12));
    const int gw = (c.right - c.left) * 46 / 100;
    const int rad = std::max(S(30), std::min(std::clamp((int)((innerH - thick) / 1.5), S(40), S(84)), (gw - S(28)) / 2 - thick / 2));
    const int cx = c.left + gw / 2 + S(6), cy = innerTop + thick / 2 + rad + S(2);
    drawGauge(dc, cx, cy, rad, thick, ok ? a.score / 100.0 : 0.0);
    const COLORREF lc = ok ? pressureColor(a.level) : C_MUTED;
    text(dc, ok ? W8(intel::pressureName(a.level)) : std::wstring(L"--"), cx - rad, cy - S(18), rad * 2, S(34), fMid, lc, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
    if (ok) text(dc, wfmt(L"score %.0f", a.score), cx - rad, cy + S(12), rad * 2, S(18), fSmall, C_MUTED, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
    // divider + insight
    const int dx = c.left + gw + S(10);
    fillRect(dc, mk(dx, innerTop + S(12), dx + 1, c.bottom - S(18)), C_BORDER);
    drawIcon(dc, IC_BULB, dx + S(18), innerTop + S(14), S(20), C_AMBER);
    text(dc, L"Insight", dx + S(46), innerTop + S(12), S(120), S(24), fBody, C_AMBER);
    std::wstring msg;
    if (!ok) msg = g_running ? L"Collecting memory data..." : L"Start monitoring to see live memory pressure.";
    else if (a.level < intel::PressureLevel::Moderate) msg = L"Memory relief available only when pressure is elevated.";
    else msg = (a.reasons.empty() ? std::wstring() : fromUtf8(a.reasons[0]) + L" ") + L"Memory relief is available.";
    para(dc, msg, dx + S(18), innerTop + S(46), c.right - dx - S(32), c.bottom - innerTop - S(60), fSmall, C_TEXT);
    hitArea(ID_GOTO0 + 1, c);
}

void paintPlanCard(HDC dc, RECT c) {
    fillCard(dc, c, S(16), C_BORDER);
    drawIcon(dc, IC_SPARK, c.left + S(16), c.top + S(14), S(24), C_ACC);
    text(dc, L"Recommended Plan", c.left + S(52), c.top + S(10), c.right - c.left - S(70), S(24), fMid, C_TEXT);
    text(dc, L"Safe recommendations to keep your system running smoothly.", c.left + S(52), c.top + S(33), c.right - c.left - S(70), S(18), fSmall, C_MUTED);
    const bool cacheOk = g_pol.allowCacheTrim && !g_pol.monitorOnly;
    const struct { int id; bool on; bool en; const wchar_t* n; const wchar_t* d; const wchar_t* t; COLORREF tc; } rows[3] = {
        {ID_OPT_IDLE, g_cfg.s.optIdle, !g_pol.monitorOnly, L"Reduce idle background apps", L"Lower priority of idle apps.", L"Low Impact", C_GREEN},
        {ID_OPT_RAM, g_cfg.s.optRam, g_pol.allowMemoryTrim, L"Free memory (if needed)", L"Trim idle memory when needed.", L"Medium Impact", C_ACC},
        {ID_OPT_CACHE, g_cfg.s.optCache && cacheOk, cacheOk, L"Free file cache (manual approval)", cacheOk ? L"Release the Windows file cache." : L"Needs administrator.", L"Medium Impact", C_PURPLE}};
    const int top = c.top + S(60);
    const int bh = S(38), bTop = c.bottom - S(14) - bh;
    const int rh = std::clamp((bTop - S(10) - top) / 3, S(26), S(40));
    const int cw = c.right - c.left;
    for (int i = 0; i < 3; ++i) {
        RECT r = mk(c.left + S(16), top + i * rh, c.right - S(16), top + (i + 1) * rh);
        fillRect(dc, mk(r.left, r.bottom - 1, r.right, r.bottom), RGB(28, 36, 52));
        RECT cb = mk(r.left + S(2), r.top + (rh - S(20)) / 2, r.left + S(22), r.top + (rh - S(20)) / 2 + S(20));
        fillRR(dc, cb, S(5), rows[i].on ? C_ACC : C_CARD2, rows[i].on ? C_ACC : (rows[i].en ? RGB(120, 132, 156) : C_BORDER));
        if (rows[i].on) drawIcon(dc, IC_CHECK, cb.left + S(3), cb.top + S(3), S(14), RGB(5, 18, 32));
        const COLORREF fg = rows[i].en ? C_TEXT : C_MUTED;
        text(dc, rows[i].n, r.left + S(34), r.top, cw * 36 / 100, rh, fBody, fg);
        text(dc, rows[i].d, r.left + S(34) + cw * 36 / 100, r.top, r.right - r.left - S(34) - cw * 36 / 100 - S(112), rh, fSmall, C_MUTED);
        tag(dc, mk(r.right - S(104), r.top + (rh - S(24)) / 2, r.right, r.top + (rh - S(24)) / 2 + S(24)), rows[i].t, rows[i].en ? rows[i].tc : C_MUTED);
        hitArea(rows[i].id, r, rows[i].en);
    }
    const int bw = (c.right - c.left - S(32) - S(12)) * 56 / 100;
    RECT b1 = mk(c.left + S(16), bTop, c.left + S(16) + bw, bTop + bh);
    RECT b2 = mk(b1.right + S(12), bTop, c.right - S(16), bTop + bh);
    pushBtn(ID_DBUILD, b1, L"      Build Plan", true, true, 0);
    pushBtn(ID_DREPORT, b2, L"      View Report", true, false, 1);
    drawOneBtn(dc, g_btns[g_btns.size() - 2]);
    drawOneBtn(dc, g_btns.back());
    drawIcon(dc, IC_WAND, b1.left + (b1.right - b1.left) / 2 - S(64), b1.top + (bh - S(18)) / 2, S(18), RGB(5, 18, 32));
    drawIcon(dc, IC_DOC, b2.left + (b2.right - b2.left) / 2 - S(64), b2.top + (bh - S(18)) / 2, S(18), C_TEXT);
}

void paintDashPage(HDC dc, int SW, int W, int H, int HH, int SB) {
    const int m = S(24), gap = S(14);
    const int x0 = SW + m, x1 = W - m, cw4 = (x1 - x0 - 3 * gap) / 4;
    const int y0 = HH, bottom = H - SB - S(14);
    const int h1 = S(132);
    const int avail = bottom - y0 - h1 - 2 * gap;
    const int h3 = std::clamp((int)(avail * 0.44), S(212), S(300)), h2 = avail - h3;
    const Snapshot& s = g_cur;
    const HardwareInfo& hw = g_mon.hardware();
    const double now = hTime.empty() ? nowSec() : hTime.back();
    const double t0 = now - 120.0;

    // row 1: four stat cards
    RECT c0 = mk(x0, y0, x0 + cw4, y0 + h1), c1 = mk(c0.right + gap, y0, c0.right + gap + cw4, y0 + h1), c2 = mk(c1.right + gap, y0, c1.right + gap + cw4, y0 + h1), c3 = mk(c2.right + gap, y0, x1, y0 + h1);
    statCard(dc, c0, IC_CPU, C_BLUE, L"CPU", g_have ? wfmt(L"%.0f%%", s.cpuTotal) : std::wstring(L"--"), g_have,
             s.cpuClockOk ? wfmt(L"%.2f GHz", s.cpuMhz / 1000.0) : wfmt(L"%uC / %uT", hw.physicalCores, hw.logicalCores), hCpu, 100, ID_GOTO0, t0, now);
    statCard(dc, c1, IC_RAM, C_GREEN, L"RAM", g_have ? wfmt(L"%.0f%%", s.ramLoadPct) : std::wstring(L"--"), g_have,
             g_have ? wfmt(L"%.1f / %.0f GB", (double)(s.ramTotal - s.ramAvail) / 1073741824.0, (double)s.ramTotal / 1073741824.0) : std::wstring(), hRam, 100, ID_GOTO0 + 1, t0, now);
    {
        std::wstring sub;
        if (s.gpuLoadOk) {
            const uint64_t tot = g_mon.gpuVramTotal();
            if (s.gpuVramOk && tot > 0 && s.gpuVramUsed <= tot) sub = wfmt(L"%.1f / %.0f GB", (double)s.gpuVramUsed / 1073741824.0, (double)tot / 1073741824.0);
            else if (s.gpuSharedOk) sub = wfmt(L"shared %.1f GB", (double)s.gpuSharedUsed / 1073741824.0);
        }
        statCard(dc, c2, IC_GPU, C_PURPLE, L"GPU", s.gpuLoadOk ? wfmt(L"%.0f%%", s.gpuLoadPct) : std::wstring(g_have ? L"N/A" : L"--"), s.gpuLoadOk, sub, hGpu, 100, ID_GOTO0 + 2, t0, now);
    }
    {
        const bool ok = g_have && (s.cpuTempOk || s.gpuTempOk);
        const double tv = s.cpuTempOk ? s.cpuTempC : s.gpuTempC;
        statCard(dc, c3, IC_THERMO, C_ORANGE, L"Temperature", ok ? wfmt(L"%.0f\u00B0C", tv) : std::wstring(g_have ? L"N/A" : L"--"), ok,
                 ok ? std::wstring(s.cpuTempOk ? L"CPU" : L"GPU") : std::wstring(g_have ? L"not exposed" : L""), hTemp, 100, ID_GOTO0 + 3, t0, now);
    }

    // row 2: live chart + task mode
    const int y2 = y0 + h1 + gap, wl = (x1 - x0 - gap) * 68 / 100;
    paintLive(dc, mk(x0, y2, x0 + wl, y2 + h2), now);
    paintTaskMode(dc, mk(x0 + wl + gap, y2, x1, y2 + h2));

    // row 3: memory pressure + recommended plan
    const int y3 = y2 + h2 + gap, w3 = (x1 - x0 - gap) * 38 / 100;
    paintMemoryCard(dc, mk(x0, y3, x0 + w3, y3 + h3));
    paintPlanCard(dc, mk(x0 + w3 + gap, y3, x1, y3 + h3));
}

// ---------------------------------------------------------------- Intelligence page button row ----
void layoutIntelButtons(int W) {
    (void)W;
    const int m = S(20), gap = S(8), w = S(170), h = S(36), y = S(112);
    struct B { int id; std::wstring label; bool en; bool on; };
    std::vector<B> v = {
        {ID_DETECT, g_cfg.s.autoDetect ? L"Detection: ON" : L"Detection: OFF", true, g_cfg.s.autoDetect},
        {ID_MODE, std::wstring(L"Mode: ") + wmode((intel::TaskMode)g_cfg.s.taskMode), !forcedMode(), false},
        {ID_EXPORT_ANALYSIS, L"Export Analysis", true, false},
    };
    int x = m;
    for (auto& b : v) { pushBtn(b.id, mk(x, y, x + w, y + h), b.label, b.en, b.on); x += w + gap; }
}

// ---------------------------------------------------------------- Settings page ----
void settingRow(HDC dc, int cx0, int cx1, int y, const wchar_t* name, const wchar_t* desc, int id, bool on, bool en) {
    text(dc, name, cx0, y, cx1 - cx0 - S(64), S(22), fBody, en ? C_TEXT : C_MUTED);
    text(dc, desc, cx0, y + S(22), cx1 - cx0 - S(64), S(18), fSmall, C_MUTED, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    RECT sw = mk(cx1 - S(48), y + S(6), cx1, y + S(6) + S(26));
    drawSwitch(dc, sw, on, en);
    hitArea(id, mk(cx0 - S(6), y - S(4), cx1 + S(6), y + S(42)), en);
}

void paintSettingsPage(HDC dc, int SW, int W, int H, int HH, int SB) {
    const int m = S(24), gap = S(14), pad = S(18);
    const int x0 = SW + m, x1 = W - m, y0 = HH, bottom = H - SB - S(14);
    const int cw3 = (x1 - x0 - 2 * gap) / 3, hT = S(258);
    RECT ca = mk(x0, y0, x0 + cw3, y0 + hT), cb = mk(ca.right + gap, y0, ca.right + gap + cw3, y0 + hT), cc = mk(cb.right + gap, y0, x1, y0 + hT);

    {   // monitoring
        fillCard(dc, ca, S(16), C_BORDER);
        cardTitle(dc, ca, IC_PULSE, C_ACC, L"Monitoring");
        const int l = ca.left + pad, r = ca.right - pad;
        int y = ca.top + S(52);
        settingRow(dc, l, r, y, L"Live monitoring", L"Sample CPU, RAM, GPU and disk", ID_MON_TOGGLE, g_running, true);
        y += S(54);
        settingRow(dc, l, r, y, L"Adaptive interval", L"Auto-picks speed for this PC", ID_SET_AUTOINT, g_cfg.s.adaptiveInterval, true);
        y += S(54);
        text(dc, wfmt(L"Sampling interval  (now %d ms)", curInterval()), l, y, r - l, S(20), fSmall, C_MUTED);
        const int sw = (r - l - 3 * S(6)) / 4;
        for (int i = 0; i < 4; ++i) {
            RECT b = mk(l + i * (sw + S(6)), y + S(24), l + i * (sw + S(6)) + sw, y + S(24) + S(32));
            const bool sel = !g_cfg.s.adaptiveInterval && g_cfg.s.intervalMs == kIntervals[i];
            pushBtn(ID_SET_INT0 + i, b, kIntervals[i] >= 1000 ? wfmt(L"%d s", kIntervals[i] / 1000) : wfmt(L"%d ms", kIntervals[i]), true, sel);
            drawOneBtn(dc, g_btns.back());
        }
    }
    {   // privacy + automation
        fillCard(dc, cb, S(16), C_BORDER);
        cardTitle(dc, cb, IC_SHIELD, C_GREEN, L"Privacy & Automation");
        const int l = cb.left + pad, r = cb.right - pad;
        int y = cb.top + S(52);
        settingRow(dc, l, r, y, L"Task Detection", L"Suggests a mode, locally", ID_DETECT, g_cfg.s.autoDetect, !saas::featureDisabledByFleet(g_fleet, "auto_detect"));
        y += S(54);
        settingRow(dc, l, r, y, L"Auto RAM relief", L"Trim idle memory under pressure", ID_AUTORELIEF, g_cfg.s.autoRelief, true);
        y += S(54);
        settingRow(dc, l, r, y, L"Debug logging", L"Verbose log (next start)", ID_SET_DEBUG, g_cfg.s.debugLog, true);
        para(dc, wfmt(L"Cloud sync: %ls - no cloud service exists in this build; nothing is uploaded.", W8(saas::consentName((saas::SyncConsent)g_cfg.s.syncConsent)).c_str()), l, y + S(52), r - l, S(36), fSmall, C_MUTED);
    }
    {   // data + about
        fillCard(dc, cc, S(16), C_BORDER);
        cardTitle(dc, cc, IC_DOC, C_ORANGE, L"Data & Export");
        const int l = cc.left + pad, r = cc.right - pad, bw = (r - l - S(8)) / 2, bh = S(34);
        struct B { int id; const wchar_t* t; bool en; };
        const B bs[6] = {{ID_EXPORT, L"Export CSV", true}, {ID_EXPORT_JSON, L"Export JSON", true}, {ID_EXPORT_ANALYSIS, L"Export Analysis", true}, {ID_LOG, L"Open Log Folder", true},
                         {ID_RESTORE, L"Restore Defaults", true}, {ID_RESET_SAFE, L"Reset Safe Mode", g_ctl && g_ctl->safeMode()}};
        for (int i = 0; i < 6; ++i) {
            RECT b = mk(l + (i % 2) * (bw + S(8)), cc.top + S(52) + (i / 2) * (bh + S(8)), l + (i % 2) * (bw + S(8)) + bw, cc.top + S(52) + (i / 2) * (bh + S(8)) + bh);
            pushBtn(bs[i].id, b, bs[i].t, bs[i].en, false, 1);
            drawOneBtn(dc, g_btns.back());
        }
        const int actY = cc.top + S(52) + 3 * (bh + S(8));
std::wstring ab = wfmt(L"QUADREST %hs  \u2022  Made by Yuvraj and Mrityunjay\nConfig: %ls", kAppVersion, g_base.wstring().c_str());
        para(dc, ab, l, actY + S(38), r - l, cc.bottom - (actY + S(38)) - S(6), fSmall, C_MUTED);
    }

    // bottom row: hardware + top memory / storage
    const int y2 = y0 + hT + gap, wl = (x1 - x0 - gap) * 58 / 100;
    const Snapshot& s = g_cur;
    const HardwareInfo& hw = g_mon.hardware();
    {
        RECT c = mk(x0, y2, x0 + wl, bottom);
        fillCard(dc, c, S(16), C_BORDER);
        cardTitle(dc, c, IC_CPU, C_BLUE, L"Hardware & Telemetry");
        std::vector<std::wstring> lines;
        lines.push_back(L"OS:  " + hw.os);
        lines.push_back(wfmt(L"CPU:  %ls  -  %u cores / %u threads", hw.cpuName.c_str(), hw.physicalCores, hw.logicalCores));
        lines.push_back(L"RAM:  " + gb(hw.ramTotal) + L" installed");
        if (hw.gpus.empty()) lines.push_back(L"GPU:  none detected");
        for (size_t i = 0; i < hw.gpus.size(); ++i) {
            const GpuAdapterInfo& ga = hw.gpus[i];
            std::wstring g = wfmt(L"GPU %u%ls:  %ls  (%ls, %ls dedicated%ls)", (unsigned)i, (int)i == s.primaryGpu ? L" [primary]" : L"", ga.name.c_str(), ga.vendor.c_str(), gb(ga.dedicatedVram).c_str(),
                                  ga.integratedLikely ? L", likely integrated" : L"");
            if (i < s.gpus.size()) {
                const GpuSample& gs = s.gpus[i];
                g += L"  -  ";
                g += gs.utilOk ? wfmt(L"load %.0f%%", gs.utilPct) : std::wstring(L"load N/A");
                g += gs.tempOk ? wfmt(L"  |  %.0f \u00B0C", gs.tempC) : std::wstring(L"  |  temp N/A");
                if (gs.powerOk) g += wfmt(L"  |  %.0f W", gs.powerW);
                if (gs.vramOk) g += wfmt(L"  |  VRAM %ls", gb(gs.vramUsed).c_str());
                else if (gs.sharedOk) g += wfmt(L"  |  shared RAM %ls", gb(gs.sharedUsed).c_str());
                g += wfmt(L"  |  src: %ls", gs.source);
            }
            lines.push_back(g);
        }
        std::wstring d = L"Storage:  ";
        for (size_t i = 0; i < hw.drives.size(); ++i)
            d += (i ? L"   |   " : L"") + hw.drives[i].root.substr(0, 2) + L" " + hw.drives[i].kind + L" " + gb(hw.drives[i].total) + L" (" + gb(hw.drives[i].freeBytes) + L" free)";
        lines.push_back(d);
        lines.push_back(wfmt(L"Telemetry:  CPU load %ls  |  per-core %ls  |  clock %ls  |  temp %ls  |  GPU load %ls  |  VRAM %ls  |  disk %ls", g_have ? L"yes" : L"...", s.perCore.empty() ? L"no" : L"yes",
                             s.cpuClockOk ? L"yes" : L"no", s.cpuTempOk ? s.cpuTempSrc : L"no", s.gpuLoadOk ? L"yes" : L"no", s.gpuVramOk ? L"yes" : L"no", s.diskOk ? L"yes" : L"no"));
        lines.push_back(g_mon.providerSummary());
        int ly = c.top + S(48);
        for (auto& l : lines) {
            if (ly + S(22) > c.bottom - S(4)) break;
            text(dc, l, c.left + S(18), ly, c.right - c.left - S(36), S(22), fSmall, C_TEXT);
            ly += S(23);
        }
    }
    {   // appearance + startup
        RECT c = mk(x0 + wl + gap, y2, x1, bottom);
        fillCard(dc, c, S(16), C_BORDER);
        cardTitle(dc, c, IC_SPARK, C_ACC, L"Appearance & Startup");
        const int l = c.left + pad, r = c.right - pad;
        int y = c.top + S(50);
        text(dc, L"Theme", l, y, S(80), S(20), fSmall, C_MUTED);
        const bool premThemes = hasFeature(saas::Feature::CustomPolicies); // premium perk: extra themes
        for (int i = 0; i < 5; ++i) {
            const bool locked = (i >= 2) && !premThemes; // 0,1 free; 2,3,4 premium
            const int d = S(30), gx = l + S(56) + i * (d + S(12));
            const bool sel = g_cfg.s.theme == i, hot = g_hover == ID_THEME0 + i;
            RECT cr = mk(gx, y - S(4), gx + d, y - S(4) + d);
            if (sel || hot) { HPEN rp = CreatePen(PS_SOLID, std::max(1, S(2)), sel ? RGB(255, 255, 255) : C_MUTED); HGDIOBJ op = SelectObject(dc, rp), ob = SelectObject(dc, GetStockObject(NULL_BRUSH)); Ellipse(dc, cr.left - S(4), cr.top - S(4), cr.right + S(4), cr.bottom + S(4)); SelectObject(dc, op); SelectObject(dc, ob); DeleteObject(rp); }
            COLORREF swc = locked ? blend(kThemes[i].acc, C_MUTED, 0.55) : kThemes[i].acc;
            HBRUSH sb = CreateSolidBrush(swc);
            HPEN np = (HPEN)GetStockObject(NULL_PEN);
            HGDIOBJ ob = SelectObject(dc, sb), op = SelectObject(dc, np);
            Ellipse(dc, cr.left, cr.top, cr.right, cr.bottom);
            SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(sb);
            if (locked) { drawIcon(dc, IC_SHIELD, cr.left + S(8), cr.top + S(8), S(14), RGB(255, 220, 120)); }
            hitArea(ID_THEME0 + i, mk(cr.left - S(4), cr.top - S(4), cr.right + S(4), cr.bottom + S(4)));
        }
        if (!premThemes) text(dc, L"(2 free, 3 premium)", l + S(56) + 5 * (S(30) + S(12)), y + S(2), S(160), S(20), fSmall, C_MUTED);
        y += S(40);
        settingRow(dc, l, r, y, L"Always on", L"Start hidden, keep watching, warn me", ID_SET_ALWAYS, alwaysOn(), true);
        y += S(52);
        settingRow(dc, l, r, y, L"Start with Windows", L"Launch hidden in the tray at sign-in", ID_SET_STARTUP, g_startup, true);
        y += S(52);
        settingRow(dc, l, r, y, L"Problem alerts", L"CPU, memory, heat, disk, battery, uptime", ID_SET_ALERTS, g_cfg.s.alerts, true);
        y += S(52);
        settingRow(dc, l, r, y, L"Close button hides to tray", L"Keep monitoring in the background", ID_SET_TRAY, g_cfg.s.trayClose, true);
    }
}

// ---------------------------------------------------------------- top level ----
void paintDashboard(HDC dc, int W, int H) {
    g_btns.clear();
    paintBackdrop(dc, W, H, S(240));
    SetBkMode(dc, TRANSPARENT);
    const int SW = S(240), HH = S(84), SB = S(40);

    paintSidebar(dc, SW, H);
    paintHeader(dc, SW, W, HH);

    if (g_page == 0) paintDashPage(dc, SW, W, H, HH, SB);
    else if (g_page == 5) paintRemotePage(dc, SW, W, H, HH, SB);
    else if (g_page == 6) paintSettingsPage(dc, SW, W, H, HH, SB);
    else if (g_page == 7) paintPerfPage(dc, SW, W, H, HH, SB);
    else if (g_page == 8) paintProcessPage(dc, SW, W, H, HH, SB);
    else if (g_page == 10) paintStoragePage(dc, SW, W, H, HH, SB);
    else if (g_page == 11) paintNetworkPage(dc, SW, W, H, HH, SB);
    else if (g_page == 12) paintSecurityPage(dc, SW, W, H, HH, SB);
    else if (g_page == 13) paintSoftwarePage(dc, SW, W, H, HH, SB);
    else if (g_page == 14) paintReportPage(dc, SW, W, H, HH, SB);
    else if (g_page == 15) paintHealthPage(dc, SW, W, H, HH, SB);
    else if (g_page == 16) paintSearchPage(dc, SW, W, H, HH, SB);
    else {
        // Intelligence / Adaptive / Insights / Optimizer keep their own layout code; it is drawn in a shifted coordinate system
        // (origin at the content area, y shifted so their first row sits right under the header), then their hit areas are moved to client coordinates.
        const int ox = SW, oy = HH - S(112), Wl = W - SW, Hl = H - SB - oy;
        const size_t b0 = g_btns.size();
        SetViewportOrgEx(dc, ox, oy, nullptr);
        const bool insightsLocked = (g_page == 3 && !hasFeature(saas::Feature::PredictiveAnalysis));
        if (g_page == 1) layoutIntelButtons(Wl);
        else if (g_page == 2) layoutAdaptiveButtons(Wl);
        else if (g_page == 3 && !insightsLocked) layoutInsightsButtons(Wl);
        else if (g_page == 4) layoutOptimizerButtons(Wl);
        drawButtonsFrom(dc, b0);
        if (g_page == 1) paintIntelligence(dc, Wl, Hl);
        else if (g_page == 2) paintAdaptive(dc, Wl, Hl);
        else if (g_page == 3) paintInsights(dc, Wl, Hl);
        else paintOptimizer(dc, Wl, Hl);
        SetViewportOrgEx(dc, 0, 0, nullptr);
        shiftBtns(b0, ox, oy);
    }
    paintStatusBar(dc, SW, W, H, SB);
}
