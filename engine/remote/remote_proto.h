#pragma once
// QUADREST 0.6.0 - Phone Remote: the OS-independent part (HTTP parsing, PIN pairing, rate limiting, routing).
// The Windows side (sockets, thread) lives in desktop/remote_server.inc and only moves bytes in and out of this code.
//
// Security model (LAN only, off by default):
//  * connections from non-private addresses are refused; the Host header must be an IP literal (blocks DNS rebinding);
//  * a 6-digit PIN pairs a phone; 5 wrong PINs from one address lock that address out for 5 minutes;
//  * after pairing the phone holds a random 128-bit token sent in a custom header (a cross-site page cannot send it);
//  * the phone can only do three things: switch the task mode, pause / resume monitoring, restore defaults.
//    It can NOT apply optimizations - those still need the on-PC approval, exactly like before;
//  * everything is plain HTTP, so it is meant for your home / office Wi-Fi, not for public hotspots.
#include <algorithm>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace quadrest::remote {

// ---------------------------------------------------------------- helpers ----
inline bool parseIPv4(const std::string& s, uint32_t& out) {
    uint32_t v = 0; int parts = 0; size_t i = 0;
    while (i <= s.size()) {
        size_t j = i; unsigned n = 0; int digits = 0;
        while (j < s.size() && s[j] >= '0' && s[j] <= '9') { n = n * 10 + (unsigned)(s[j] - '0'); ++j; if (++digits > 3) return false; }
        if (digits == 0 || n > 255) return false;
        v = (v << 8) | n; ++parts;
        if (j == s.size()) break;
        if (s[j] != '.') return false;
        i = j + 1;
        if (i == s.size()) return false;
    }
    if (parts != 4) return false;
    out = v;
    return true;
}
// RFC 1918 + loopback + link-local. Anything else (a public address) is refused.
inline bool isPrivatePeer(const std::string& ip) {
    uint32_t v;
    if (!parseIPv4(ip, v)) return false;
    const unsigned a = v >> 24, b = (v >> 16) & 255;
    return a == 10 || a == 127 || (a == 172 && b >= 16 && b <= 31) || (a == 192 && b == 168) || (a == 169 && b == 254);
}
// Host header must be "<ipv4>[:port]" or "localhost[:port]" - never a DNS name an attacker could point at this PC.
inline bool hostHeaderOk(std::string h) {
    if (h.empty()) return false;
    const size_t c = h.rfind(':');
    if (c != std::string::npos) h = h.substr(0, c);
    uint32_t v;
    return h == "localhost" || parseIPv4(h, v);
}
inline bool constantTimeEq(const std::string& a, const std::string& b) {
    unsigned d = (unsigned)(a.size() ^ b.size());
    const size_t n = std::min(a.size(), b.size());
    for (size_t i = 0; i < n; ++i) d |= (unsigned)((unsigned char)a[i] ^ (unsigned char)b[i]);
    return d == 0;
}
inline std::string jsonEscape(const std::string& s) {
    std::string o;
    for (unsigned char c : s) {
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
                else o += (char)c;
        }
    }
    return o;
}
inline std::string lower(std::string s) { for (auto& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c + 32); return s; }
inline std::string formValue(const std::string& body, const std::string& key) {   // application/x-www-form-urlencoded, digits/letters only
    size_t p = 0;
    while (p < body.size()) {
        size_t e = body.find('&', p); if (e == std::string::npos) e = body.size();
        const size_t eq = body.find('=', p);
        if (eq != std::string::npos && eq < e && body.substr(p, eq - p) == key) return body.substr(eq + 1, e - eq - 1);
        p = e + 1;
    }
    return {};
}
inline bool onlyDigits(const std::string& s, size_t minLen, size_t maxLen) {
    if (s.size() < minLen || s.size() > maxLen) return false;
    for (char c : s) if (c < '0' || c > '9') return false;
    return true;
}

// ---------------------------------------------------------------- HTTP ----
struct Request { std::string method, path, body; std::map<std::string, std::string> h; };
enum class Parse { Incomplete, Ok, Bad, TooBig };
constexpr size_t kMaxRequest = 8192;

inline Parse parseRequest(const std::string& buf, Request& r) {
    if (buf.size() > kMaxRequest) return Parse::TooBig;
    const size_t he = buf.find("\r\n\r\n");
    if (he == std::string::npos) return Parse::Incomplete;
    const size_t le = buf.find("\r\n");
    const std::string line = buf.substr(0, le);
    const size_t s1 = line.find(' '), s2 = s1 == std::string::npos ? s1 : line.find(' ', s1 + 1);
    if (s1 == std::string::npos || s2 == std::string::npos) return Parse::Bad;
    r.method = line.substr(0, s1);
    r.path = line.substr(s1 + 1, s2 - s1 - 1);
    if (line.compare(s2 + 1, 5, "HTTP/") != 0) return Parse::Bad;
    r.h.clear();
    size_t p = le + 2;
    while (p < he) {
        size_t e = buf.find("\r\n", p); if (e == std::string::npos || e > he) e = he;
        const size_t c = buf.find(':', p);
        if (c != std::string::npos && c < e) {
            std::string k = lower(buf.substr(p, c - p)), v = buf.substr(c + 1, e - c - 1);
            const size_t a = v.find_first_not_of(" \t"); v = a == std::string::npos ? "" : v.substr(a);
            while (!v.empty() && (v.back() == ' ' || v.back() == '\t')) v.pop_back();
            r.h[k] = v;
        }
        p = e + 2;
    }
    size_t clen = 0;
    auto it = r.h.find("content-length");
    if (it != r.h.end()) {
        if (!onlyDigits(it->second, 1, 4)) return Parse::Bad;
        clen = (size_t)std::atoi(it->second.c_str());
        if (clen > 512) return Parse::TooBig;
    }
    if (buf.size() < he + 4 + clen) return Parse::Incomplete;
    r.body = buf.substr(he + 4, clen);
    return Parse::Ok;
}

struct Response { int status = 200; std::string ctype = "text/plain; charset=utf-8"; std::string body; };
inline std::string serialize(const Response& r) {
    const char* reason = r.status == 200 ? "OK" : r.status == 400 ? "Bad Request" : r.status == 401 ? "Unauthorized" : r.status == 403 ? "Forbidden" : r.status == 404 ? "Not Found" :
                         r.status == 405 ? "Method Not Allowed" : r.status == 413 ? "Payload Too Large" : r.status == 429 ? "Too Many Requests" : "Error";
    std::string o = "HTTP/1.1 " + std::to_string(r.status) + " " + reason + "\r\nContent-Type: " + r.ctype + "\r\nContent-Length: " + std::to_string(r.body.size()) +
                    "\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\nReferrer-Policy: no-referrer\r\n"
                    "Content-Security-Policy: default-src 'self'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; img-src data:; connect-src 'self'\r\nConnection: close\r\n\r\n";
    return o + r.body;
}

// ---------------------------------------------------------------- the app side ----
enum Cmd { CmdMode = 1, CmdMonitor = 2, CmdRestore = 3 };
class Backend {
public:
    virtual ~Backend() = default;
    virtual std::string pageHtml() = 0;
    virtual std::string stateJson() = 0;            // latest snapshot, built on the UI thread
    virtual bool controlAllowed() = 0;              // the user's "allow control from phone" switch
    virtual void command(int cmd, int arg) = 0;     // executed on the UI thread (posted)
    virtual std::string randomToken() = 0;          // 32 hex chars from a CSPRNG
    virtual int64_t nowMs() = 0;
    virtual void audit(const std::string& line) = 0;
};

class Gate {
public:
    explicit Gate(Backend& b) : b_(b) {}
    void setPin(const std::string& pin) { std::lock_guard<std::mutex> g(m_); pin_ = pin; tokens_.clear(); }
    void revokeAll() { std::lock_guard<std::mutex> g(m_); tokens_.clear(); }
    size_t pairedCount() { std::lock_guard<std::mutex> g(m_); return tokens_.size(); }

    Response handle(const Request& q, const std::string& peerIp) {
        if (!isPrivatePeer(peerIp)) return err(403, "local network only");
        auto host = q.h.find("host");
        if (host == q.h.end() || !hostHeaderOk(host->second)) return err(403, "bad host");
        if (q.method != "GET" && q.method != "POST") return err(405, "method");
        const std::string path = q.path.substr(0, q.path.find('?'));
        if (q.method == "GET" && (path == "/" || path == "/index.html")) { Response r; r.ctype = "text/html; charset=utf-8"; r.body = b_.pageHtml(); return r; }
        if (q.method == "GET" && path == "/favicon.ico") { Response r; r.status = 404; return r; }
        if (q.method == "POST" && path == "/api/login") return login(q, peerIp);
        if (!authed(q)) return err(401, "pair first");
        if (q.method == "GET" && path == "/api/state") { Response r; r.ctype = "application/json"; r.body = b_.stateJson(); return r; }
        if (q.method == "POST" && (path == "/api/mode" || path == "/api/monitor" || path == "/api/restore")) {
            if (!b_.controlAllowed()) return err(403, "control from phone is switched off on the PC");
            Response ok; ok.ctype = "application/json"; ok.body = "{\"ok\":true}";
            if (path == "/api/mode") {
                const std::string m = formValue(q.body, "mode");
                if (!onlyDigits(m, 1, 1) || m[0] > '4') return err(400, "mode 0-4");
                b_.command(CmdMode, m[0] - '0'); b_.audit(peerIp + " set task mode " + m);
            } else if (path == "/api/monitor") {
                const std::string on = formValue(q.body, "on");
                if (on != "0" && on != "1") return err(400, "on=0|1");
                b_.command(CmdMonitor, on == "1" ? 1 : 0); b_.audit(peerIp + (on == "1" ? " resumed monitoring" : " paused monitoring"));
            } else { b_.command(CmdRestore, 0); b_.audit(peerIp + " pressed Restore Defaults"); }
            return ok;
        }
        return err(404, "not found");
    }

private:
    struct Fail { std::string ip; int n = 0; int64_t until = 0; int64_t first = 0; };
    static Response err(int code, const char* msg) { Response r; r.status = code; r.ctype = "application/json"; r.body = std::string("{\"error\":\"") + msg + "\"}"; return r; }
    bool authed(const Request& q) {
        auto it = q.h.find("x-token");
        if (it == q.h.end() || it->second.size() != 32) return false;
        std::lock_guard<std::mutex> g(m_);
        bool ok = false;
        for (auto& t : tokens_) ok |= constantTimeEq(t, it->second);   // no early exit
        return ok;
    }
    Response login(const Request& q, const std::string& ip) {
        const int64_t now = b_.nowMs();
        std::lock_guard<std::mutex> g(m_);
        Fail* f = nullptr;
        for (auto& x : fails_) if (x.ip == ip) f = &x;
        if (!f) { if (fails_.size() >= 64) fails_.erase(fails_.begin()); fails_.push_back(Fail{ip, 0, 0, now}); f = &fails_.back(); }
        if (f->until > now) return err(429, "too many wrong PINs - wait a few minutes");
        const std::string pin = formValue(q.body, "pin");
        if (pin_.size() == 6 && onlyDigits(pin, 6, 6) && constantTimeEq(pin, pin_)) {
            f->n = 0;
            if (tokens_.size() >= 8) tokens_.erase(tokens_.begin());
            const std::string t = b_.randomToken();
            tokens_.push_back(t);
            b_.audit(ip + " paired a phone");
            Response r; r.ctype = "application/json"; r.body = "{\"token\":\"" + t + "\"}";
            return r;
        }
        if (now - f->first > 300000) { f->n = 0; f->first = now; }
        if (++f->n >= 5) { f->until = now + 300000; f->n = 0; b_.audit(ip + " locked out for 5 minutes after 5 wrong PINs"); }
        return err(401, "wrong PIN");
    }
    Backend& b_;
    std::mutex m_;
    std::string pin_;
    std::vector<std::string> tokens_;
    std::vector<Fail> fails_;
};

} // namespace quadrest::remote
