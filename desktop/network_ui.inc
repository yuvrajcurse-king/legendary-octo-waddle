// Network page: adapter details (local reads) and a connectivity test that only runs when the user clicks it.
struct NetAdapter { std::wstring name, type, ip, gateway, dns, mac; bool up; };
std::vector<NetAdapter> g_nets;
std::atomic<bool> g_netBusy{false};
std::mutex g_netLock;
std::wstring g_netResult = L"Press Run test. It pings 1.1.1.1 and looks up example.com.";

std::wstring addrText(const SOCKET_ADDRESS& a) {
    wchar_t host[NI_MAXHOST]{};
    GetNameInfoW(a.lpSockaddr, a.iSockaddrLength, host, NI_MAXHOST, nullptr, 0, NI_NUMERICHOST);
    return host;
}
void netRefresh() {
    ULONG size = 32 * 1024;
    std::vector<unsigned char> buf;
    ULONG rc;
    do {
        buf.resize(size);
        rc = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()), &size);
    } while (rc == ERROR_BUFFER_OVERFLOW);
    g_nets.clear();
    if (rc != NO_ERROR) return;
    for (auto* a = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data()); a; a = a->Next) {
        if (a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        NetAdapter n;
        n.name = a->FriendlyName;
        n.up = a->OperStatus == IfOperStatusUp;
        n.type = a->IfType == IF_TYPE_IEEE80211 ? L"Wi-Fi" : a->IfType == IF_TYPE_ETHERNET_CSMACD ? L"Ethernet" : L"Other";
        auto add = [](std::wstring& s, const std::wstring& v) { if (!v.empty()) s += (s.empty() ? L"" : L", ") + v; };
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next) if (u->Address.lpSockaddr->sa_family == AF_INET) add(n.ip, addrText(u->Address));
        for (auto* g = a->FirstGatewayAddress; g; g = g->Next) add(n.gateway, addrText(g->Address));
        for (auto* d = a->FirstDnsServerAddress; d; d = d->Next) if (d->Address.lpSockaddr->sa_family == AF_INET) add(n.dns, addrText(d->Address));
        for (ULONG i = 0; i < a->PhysicalAddressLength; ++i) n.mac += (i ? L":" : L"") + (i < 3 ? wfmt(L"%02X", a->PhysicalAddress[i]) : std::wstring(L"XX"));   // device part hidden for privacy
        g_nets.push_back(n);
    }
    std::stable_sort(g_nets.begin(), g_nets.end(), [](const NetAdapter& a, const NetAdapter& b) { return a.up > b.up; });
}
void netTest(HWND hwnd) {
    if (g_netBusy.exchange(true)) return;
    std::thread([] {
        unsigned got = 0, total = 0;
        HANDLE icmp = IcmpCreateFile();
        if (icmp != INVALID_HANDLE_VALUE) {
            char data[32]{};
            unsigned char reply[sizeof(ICMP_ECHO_REPLY) + 64]{};
            for (int i = 0; i < 5; ++i) {
                if (IcmpSendEcho(icmp, inet_addr("1.1.1.1"), data, sizeof data, nullptr, reply, sizeof reply, 1500)) {
                    const auto* r = reinterpret_cast<ICMP_ECHO_REPLY*>(reply);
                    if (r->Status == IP_SUCCESS) { ++got; total += r->RoundTripTime; }
                }
            }
            IcmpCloseHandle(icmp);
        }
        bool dns = false;
        WSADATA w{};
        if (WSAStartup(MAKEWORD(2, 2), &w) == 0) {
            ADDRINFOW* res = nullptr;
            dns = GetAddrInfoW(L"example.com", nullptr, nullptr, &res) == 0;
            if (res) FreeAddrInfoW(res);
            WSACleanup();
        }
        std::wstring out = std::wstring(L"DNS lookup: ") + (dns ? L"OK" : L"failed");
        if (got) out += wfmt(L"   |   Latency: %u ms   |   Packet loss: %u%%", total / got, (5 - got) * 20);
        else out += L"   |   No ping reply (offline, or ping is blocked)";
        { std::lock_guard<std::mutex> l(g_netLock); g_netResult = out; }
        g_netBusy = false;
        InvalidateRect(g_hwnd, nullptr, FALSE);
    }).detach();
    InvalidateRect(hwnd, nullptr, FALSE);
}
void paintNetworkPage(HDC dc, int SW, int W, int H, int HH, int SB) {
    static ULONGLONG last = 0;
    if (!last || GetTickCount64() - last > 5000) { netRefresh(); last = GetTickCount64(); }
    const int x = SW + S(24), w = W - x - S(24);
    int y = HH + S(12);
    pushBtn(ID_NET_TEST, mk(x, y, x + S(130), y + S(38)), L"Run test", !g_netBusy);
    drawButtonsFrom(dc, g_btns.size() - 1);
    std::wstring result;
    { std::lock_guard<std::mutex> l(g_netLock); result = g_netBusy ? L"Testing..." : g_netResult; }
    text(dc, result, x + S(148), y, w - S(148), S(38), fSmall, C_TEXT, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    y += S(52);
    for (auto& n : g_nets) {
        if (y + S(104) > H - SB) break;   // only whole cards, so nothing overlaps the status bar
        fillCard(dc, mk(x, y, x + w, y + S(104)), S(14), C_BORDER);
        text(dc, n.name + L"  -  " + n.type + (n.up ? L"  -  Connected" : L"  -  Disconnected"), x + S(14), y + S(8), w - S(28), S(24), fHead, n.up ? C_TEXT : C_MUTED, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        auto line = [&](int row, const std::wstring& t) { text(dc, t, x + S(14), y + S(36) + row * S(21), w - S(28), S(20), fSmall, C_MUTED, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS); };
        auto val = [](const std::wstring& v) { return v.empty() ? std::wstring(L"Not available") : v; };
        line(0, L"IPv4: " + val(n.ip) + L"     Gateway: " + val(n.gateway));
        line(1, L"DNS: " + val(n.dns));
        line(2, L"MAC: " + val(n.mac));
        y += S(116);
    }
}
