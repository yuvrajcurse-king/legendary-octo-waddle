// QUADREST 0.8.0 - Phone Remote (free), Windows side. Included INSIDE the anonymous namespace of main.cpp (after shell_ui.inc).
// The protocol / security rules are in engine/remote/remote_proto.h (unit-tested on Linux); this file only does sockets, threads and
// builds the JSON snapshot from the UI thread's data. The server thread never touches UI data: it reads one pre-built string and posts
// WM_REMOTE messages that the UI thread executes.

// ---------------------------------------------------------------- helpers ----
void startMonitoring(HWND hwnd);   // main.cpp (below)
void stopMonitoring(HWND hwnd);

void remoteStop(bool revoke = true);   // below
void remoteApply(HWND hwnd);   // below

void setClipboardText(HWND hwnd, const std::wstring& t) {
    if (!OpenClipboard(hwnd)) return;
    EmptyClipboard();
    if (HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (t.size() + 1) * sizeof(wchar_t))) {
        if (void* p = GlobalLock(h)) { memcpy(p, t.c_str(), (t.size() + 1) * sizeof(wchar_t)); GlobalUnlock(h); SetClipboardData(CF_UNICODETEXT, h); }
        else GlobalFree(h);
    }
    CloseClipboard();
}

// ---------------------------------------------------------------- phone remote server ----
constexpr UINT WM_REMOTE = WM_APP + 20;

struct RemoteBackend : remote::Backend {
    std::mutex mu;
    std::string json = "{}";
    std::vector<std::wstring> events;
    std::atomic<bool> ctl{true};
    std::string pageHtml() override { return remote::pageHtml(); }
    std::string stateJson() override { std::lock_guard<std::mutex> g(mu); return json; }
    bool controlAllowed() override { return ctl.load(); }
    void command(int c, int a) override { PostMessageW(g_hwnd, WM_REMOTE, (WPARAM)c, (LPARAM)a); }
    std::string randomToken() override {
        uint8_t b[16] = {0};
        saas::fillRandom(b, sizeof b);
        static const char* hx = "0123456789abcdef";
        std::string s;
        for (uint8_t v : b) { s += hx[v >> 4]; s += hx[v & 15]; }
        return s;
    }
    int64_t nowMs() override { return (int64_t)GetTickCount64(); }
    void audit(const std::string& l) override { std::lock_guard<std::mutex> g(mu); if (events.size() < 64) events.push_back(fromUtf8(l)); }
};
RemoteBackend g_rb;
remote::Gate g_gate(g_rb);
std::string g_gatePin;   // PIN currently installed in the gate; setPin() clears pairings, so only call it when it really changes

void remotePinChanged() {
    g_gatePin = toUtf8(g_cfg.s.remotePin);
    g_gate.setPin(g_gatePin);
}

struct RemoteServer {
    std::atomic<bool> running{false};
    std::atomic<int> live{0};
    SOCKET ls = INVALID_SOCKET;
    std::thread th;
    int port = 0;
    std::wstring error;
    std::mutex devMu;
    struct Dev { std::string ip; ULONGLONG tick = 0; };
    std::vector<Dev> devs;       // phones seen since the server started (most recent first)
} g_rs;
std::deque<std::wstring> g_remoteLog;   // UI thread only: what phones did (also written to the QUADREST log)

void remoteNoteDevice(const std::string& ip) {
    std::lock_guard<std::mutex> g(g_rs.devMu);
    for (auto it = g_rs.devs.begin(); it != g_rs.devs.end(); ++it) if (it->ip == ip) { g_rs.devs.erase(it); break; }
    g_rs.devs.insert(g_rs.devs.begin(), RemoteServer::Dev{ip, GetTickCount64()});
    if (g_rs.devs.size() > 6) g_rs.devs.pop_back();
}

void remoteClient(SOCKET c, std::string ip) {
    DWORD to = 3000;
    setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&to), sizeof to);
    setsockopt(c, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&to), sizeof to);
    std::string buf;
    remote::Request rq;
    remote::Parse ps = remote::Parse::Incomplete;
    char tmp[1024];
    while (ps == remote::Parse::Incomplete) {
        const int n = recv(c, tmp, sizeof tmp, 0);
        if (n <= 0) break;
        buf.append(tmp, (size_t)n);
        ps = remote::parseRequest(buf, rq);
    }
    remote::Response rs;
    if (ps == remote::Parse::Ok) {
        rs = g_gate.handle(rq, ip);
        if (rs.status == 200 && rq.path.rfind("/api/", 0) == 0 && rq.path != "/api/login") remoteNoteDevice(ip);
    } else if (ps == remote::Parse::TooBig) { rs.status = 413; rs.body = "too big"; }
    else if (ps == remote::Parse::Bad) { rs.status = 400; rs.body = "bad request"; }
    else { closesocket(c); --g_rs.live; return; }
    const std::string out = remote::serialize(rs);
    size_t sent = 0;
    while (sent < out.size()) {
        const int n = send(c, out.data() + sent, (int)std::min<size_t>(out.size() - sent, 16384), 0);
        if (n <= 0) break;
        sent += (size_t)n;
    }
    shutdown(c, SD_SEND);
    closesocket(c);
    --g_rs.live;
}

void remoteAcceptLoop() {
    while (g_rs.running) {
        fd_set fds; FD_ZERO(&fds); FD_SET(g_rs.ls, &fds);
        timeval tv{0, 400000};
        if (select(0, &fds, nullptr, nullptr, &tv) <= 0) continue;
        sockaddr_in pa{}; int pl = sizeof pa;
        SOCKET c = accept(g_rs.ls, reinterpret_cast<sockaddr*>(&pa), &pl);
        if (c == INVALID_SOCKET) continue;
        char ipb[32] = {0};
        InetNtopA(AF_INET, &pa.sin_addr, ipb, sizeof ipb);
        if (g_rs.live >= 8) { closesocket(c); continue; }
        ++g_rs.live;
        try { std::thread(remoteClient, c, std::string(ipb)).detach(); } catch (...) { --g_rs.live; closesocket(c); }
    }
}

std::vector<std::string> lanAddresses() {
    std::vector<std::string> out;
    ULONG sz = 16384;
    std::vector<BYTE> buf(sz);
    ULONG rc = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()), &sz);
    if (rc == ERROR_BUFFER_OVERFLOW) { buf.resize(sz); rc = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()), &sz); }
    if (rc != NO_ERROR) return out;
    for (auto* a = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()); a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
            if (!u->Address.lpSockaddr || u->Address.lpSockaddr->sa_family != AF_INET) continue;
            char b[32] = {0};
            InetNtopA(AF_INET, &reinterpret_cast<sockaddr_in*>(u->Address.lpSockaddr)->sin_addr, b, sizeof b);
            const std::string s(b);
            if (s.rfind("169.254.", 0) == 0 || !remote::isPrivatePeer(s)) continue;
            if (s.rfind("192.168.", 0) == 0) out.insert(out.begin(), s); else out.push_back(s);   // home routers first
        }
    }
    return out;
}
std::wstring remoteUrl() {
    const auto a = lanAddresses();
    return L"http://" + fromUtf8(a.empty() ? std::string("127.0.0.1") : a[0]) + L":" + std::to_wstring(g_cfg.s.remotePort);
}

std::wstring newPin() {
    uint32_t v = 0;
    saas::fillRandom(reinterpret_cast<uint8_t*>(&v), sizeof v);
    wchar_t b[8];
    swprintf(b, 8, L"%06u", (unsigned)(v % 1000000u));
    return b;
}

bool remoteWsa() {
    static bool ok = false;
    if (ok) return true;
    WSADATA w;
    if (WSAStartup(MAKEWORD(2, 2), &w) != 0) return false;
    ok = true;
    return true;
}

bool remotePortFree(int port) {
    if (!remoteWsa()) return false;
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return false;
    BOOL ex = TRUE;
    setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&ex), sizeof ex);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons((u_short)port);
    const bool ok = bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0;
    closesocket(s);
    return ok;
}

int remoteFindFreePort() {
    if (!remoteWsa()) return 0;
    for (int p = 8765; p <= 8799; ++p) if (remotePortFree(p)) return p;
    for (int p = 8800; p <= 65535; ++p) if (remotePortFree(p)) return p;
    return 0;
}

void remoteStop(bool revoke) {
    if (!g_rs.running.exchange(false)) return;
    if (g_rs.ls != INVALID_SOCKET) { closesocket(g_rs.ls); g_rs.ls = INVALID_SOCKET; }
    if (g_rs.th.joinable()) g_rs.th.join();
    for (int i = 0; i < 20 && g_rs.live > 0; ++i) Sleep(50);
    if (revoke) g_gate.revokeAll();
    logInfo(L"Phone Remote stopped");
}

bool remoteStart() {
    if (!remoteWsa()) { g_rs.error = L"Windows networking (Winsock) could not start."; return false; }
    if (g_cfg.s.remotePin.size() != 6) { g_cfg.s.remotePin = newPin(); g_cfg.save(); }
    const std::string pin = toUtf8(g_cfg.s.remotePin);
    if (pin != g_gatePin) { g_gate.setPin(pin); g_gatePin = pin; }
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) { g_rs.error = L"Could not create a network socket."; return false; }
    BOOL ex = TRUE;
    setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&ex), sizeof ex);   // nobody else can share / hijack the port
    sockaddr_in a{};
    a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_ANY); a.sin_port = htons((u_short)g_cfg.s.remotePort);
    if (bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0 || listen(s, 8) != 0) {
        g_rs.error = wfmt(L"Port %d is busy or blocked. Use 'Change port' or 'Find free port' on this page.", g_cfg.s.remotePort);
        closesocket(s);
        return false;
    }
    g_rs.ls = s; g_rs.port = g_cfg.s.remotePort; g_rs.error.clear(); g_rs.running = true;
    g_rs.th = std::thread(remoteAcceptLoop);
    logInfo(wfmt(L"Phone Remote listening on port %d (LAN only, PIN pairing, control %ls)", g_cfg.s.remotePort, g_cfg.s.remoteControl ? L"allowed" : L"view-only"));
    return true;
}

// ---------------------------------------------------------------- JSON snapshot (UI thread) ----
std::string remoteJson() {
    using remote::jsonEscape;
    static std::string host;
    if (host.empty()) { wchar_t n[MAX_COMPUTERNAME_LENGTH + 2]; DWORD l = (DWORD)(sizeof(n) / sizeof(n[0])); host = GetComputerNameW(n, &l) ? toUtf8(std::wstring(n, l)) : std::string("This PC"); }
    const Snapshot& s = g_cur;
    const SysState st = sysState();
    const char sc = st.col == C_GREEN ? 'g' : st.col == C_AMBER ? 'a' : st.col == C_RED ? 'r' : 'm';
    char b[160];
    std::string o = "{\"v\":1,\"host\":\"" + jsonEscape(host) + "\",\"os\":\"" + jsonEscape(toUtf8(g_mon.hardware().os)) + "\"";
    snprintf(b, sizeof b, ",\"up\":%llu,\"mon\":%s,\"mode\":%d,\"forced\":%s,\"ctl\":%s", (unsigned long long)(GetTickCount64() / 1000), g_running ? "true" : "false", g_cfg.s.taskMode,
             forcedMode() ? "true" : "false", g_cfg.s.remoteControl ? "true" : "false");
    o += b;
    o += ",\"st\":\"" + jsonEscape(toUtf8(st.text)) + "\",\"sc\":\"" + std::string(1, sc) + "\"";
    const bool h = g_have;
    snprintf(b, sizeof b, ",\"cpu\":%.1f,\"ram\":%.1f,\"ramu\":%.2f,\"ramt\":%.1f,\"gpu\":%.1f", h ? s.cpuTotal : 0.0, h ? s.ramLoadPct : 0.0,
             h ? (double)(s.ramTotal - s.ramAvail) / 1073741824.0 : 0.0, h ? (double)s.ramTotal / 1073741824.0 : 0.0, h && s.gpuLoadOk ? s.gpuLoadPct : -1.0);
    o += b;
    const bool tOk = h && (s.cpuTempOk || s.gpuTempOk);
    snprintf(b, sizeof b, ",\"temp\":%.1f,\"ts\":\"%s\",\"clk\":\"", tOk ? (s.cpuTempOk ? s.cpuTempC : s.gpuTempC) : -1.0, s.cpuTempOk ? "CPU" : "GPU");
    o += b;
    if (h && s.cpuClockOk) { snprintf(b, sizeof b, "%.2f GHz", s.cpuMhz / 1000.0); o += b; }
    o += "\"";
    o += ",\"mem\":\"" + jsonEscape(g_haveRes && g_res.mem.valid ? std::string(intel::pressureName(g_res.mem.level)) : std::string("--")) + "\"";
    { const intel::HealthScore hs = currentHealth(); snprintf(b, sizeof b, ",\"hs\":%d,\"hv\":\"%s\"", hs.overall, hs.verdict); o += b; }
    o += ",\"al\":[";
    for (size_t i = 0; i < g_alerts.size() && i < 3; ++i) o += (i ? "," : "") + std::string("\"") + jsonEscape(toUtf8(g_alerts[i])) + "\"";
    o += "]";
    o += ",\"chg\":" + std::to_string(g_ctl ? (unsigned)g_ctl->activeCount() : 0u) + ",\"ver\":\"" + kAppVersion + "\"";
    o += ",\"top\":[";
    const auto& tm = g_mon.topMemory();
    for (size_t i = 0; i < tm.size() && i < 5; ++i) o += (i ? "," : "") + std::string("{\"n\":\"") + jsonEscape(toUtf8(tm[i].name)) + "\",\"mb\":" + std::to_string(tm[i].bytes / 1048576) + "}";
    o += "],\"recs\":[";
    if (g_haveRes) { size_t k = 0; for (auto& r : g_res.recs) { if (k >= 4) break; o += (k++ ? "," : "") + std::string("\"") + jsonEscape(r.title) + "\""; } }
    o += "],\"h\":{";
    auto arr = [&](const char* key, const std::deque<double>& d, bool last) {
        o += std::string("\"") + key + "\":[";
        const size_t n = std::min<size_t>(d.size(), 60);
        for (size_t i = d.size() - n; i < d.size(); ++i) o += (i > d.size() - n ? "," : "") + std::to_string((int)std::lround(d[i]));
        o += last ? "]" : "],";
    };
    arr("c", hCpu, false); arr("r", hRam, false); arr("g", hGpu, true);
    o += "}}";
    return o;
}
void remotePublish() {
    if (!g_rs.running) return;
    std::string j = remoteJson();
    std::lock_guard<std::mutex> g(g_rb.mu);
    g_rb.json = std::move(j);
}
void remoteFlushEvents() {   // phone activity -> the QUADREST log + the Phone Remote page
    std::vector<std::wstring> ev;
    { std::lock_guard<std::mutex> g(g_rb.mu); ev.swap(g_rb.events); }
    for (auto& e : ev) { logInfo(L"[phone] " + e); g_remoteLog.push_front(e); }
    while (g_remoteLog.size() > 8) g_remoteLog.pop_back();
}

void remoteApply(HWND hwnd) {
    (void)hwnd;
    g_rb.ctl = g_cfg.s.remoteControl;
    if (g_cfg.s.remoteEnabled && !hasFeature(saas::Feature::PhoneRemote)) { g_cfg.s.remoteEnabled = false; g_cfg.save(); }
    const bool want = g_cfg.s.remoteEnabled;
    if (want && !g_rs.running) { if (remoteStart()) remotePublish(); }
    else if (!want && g_rs.running) remoteStop();
    if (!want) g_rs.error.clear();
    if (g_rs.running) remotePublish();
}

bool remoteSetPort(HWND hwnd, int port) {
    if (port < 1024 || port > 65535) {
        MessageBoxW(hwnd, L"Enter a port between 1024 and 65535.", L"QUADREST Phone Remote", MB_OK | MB_ICONWARNING);
        return false;
    }
    if (port == g_cfg.s.remotePort && g_rs.running) return true;
    if (!remotePortFree(port)) {
        MessageBoxW(hwnd, wfmt(L"Port %d is busy or blocked. Pick another port, or use 'Find free port'.", port).c_str(), L"QUADREST Phone Remote", MB_OK | MB_ICONWARNING);
        return false;
    }
    const int old = g_cfg.s.remotePort;
    const bool wasRunning = g_rs.running;
    if (wasRunning) remoteStop(false);   // keep phone pairing; only the address changes
    g_cfg.s.remotePort = port;
    g_cfg.save();
    remoteApply(hwnd);
    logInfo(wfmt(L"Phone Remote port changed from %d to %d; open the new address on your phone", old, port));
    InvalidateRect(hwnd, nullptr, FALSE);
    return true;
}

void remoteAutoPort(HWND hwnd) {
    const int p = remoteFindFreePort();
    if (!p) { MessageBoxW(hwnd, L"QUADREST could not find a free port. Close some other program and try again.", L"QUADREST Phone Remote", MB_OK | MB_ICONWARNING); return; }
    remoteSetPort(hwnd, p);
}

void remoteExecute(HWND hwnd, int cmd, int arg) {
    if (!g_rs.running || !g_cfg.s.remoteControl) return;
    switch (cmd) {
        case remote::CmdMode: if (!forcedMode()) { logInfo(L"Phone changed the task mode"); setMode(hwnd, arg); } break;
        case remote::CmdMonitor: if (arg && !g_running) startMonitoring(hwnd); else if (!arg && g_running) stopMonitoring(hwnd); break;
        case remote::CmdRestore: logInfo(L"Phone pressed Restore Defaults"); restoreDefaults(hwnd, "restore requested from the phone", true); break;
        default: break;
    }
    remotePublish();
    InvalidateRect(hwnd, nullptr, FALSE);
}
