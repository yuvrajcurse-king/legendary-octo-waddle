// QUADREST 0.6.0 - Phone Remote protocol tests (pure logic: parsing, pairing, rate limit, authorization). Runs on any OS.
#include "remote/remote_proto.h"
#include "test_support.h"

using namespace quadrest::remote;

struct FakeBackend : Backend {
    bool ctl = true; int64_t t = 1000; int nTok = 0; int lastCmd = 0, lastArg = -1, cmds = 0; std::vector<std::string> log;
    std::string pageHtml() override { return "<html>page</html>"; }
    std::string stateJson() override { return "{\"cpu\":1}"; }
    bool controlAllowed() override { return ctl; }
    void command(int c, int a) override { lastCmd = c; lastArg = a; ++cmds; }
    std::string randomToken() override { char b[40]; snprintf(b, sizeof b, "%032d", ++nTok); return b; }
    int64_t nowMs() override { return t; }
    void audit(const std::string& l) override { log.push_back(l); }
};

static Request req(const std::string& m, const std::string& p, const std::string& body = "", const std::string& token = "", const std::string& host = "192.168.1.5:8765") {
    std::string raw = m + " " + p + " HTTP/1.1\r\nHost: " + host + "\r\n";
    if (!token.empty()) raw += "X-Token: " + token + "\r\n";
    if (!body.empty()) raw += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    raw += "\r\n" + body;
    Request r; CHECK(parseRequest(raw, r) == Parse::Ok); return r;
}

static void testHelpers() {
    CHECK(isPrivatePeer("192.168.0.10") && isPrivatePeer("10.1.2.3") && isPrivatePeer("172.16.0.1") && isPrivatePeer("172.31.255.255") && isPrivatePeer("127.0.0.1") && isPrivatePeer("169.254.3.4"));
    CHECK(!isPrivatePeer("8.8.8.8") && !isPrivatePeer("172.32.0.1") && !isPrivatePeer("172.15.0.1") && !isPrivatePeer("192.169.0.1") && !isPrivatePeer("") && !isPrivatePeer("abc") && !isPrivatePeer("1.2.3") && !isPrivatePeer("1.2.3.4.5") && !isPrivatePeer("300.1.1.1"));
    CHECK(hostHeaderOk("192.168.1.5:8765") && hostHeaderOk("localhost:8765") && hostHeaderOk("10.0.0.2"));
    CHECK(!hostHeaderOk("evil.example.com") && !hostHeaderOk("evil.example.com:8765") && !hostHeaderOk("") && !hostHeaderOk("192.168.1.5.evil.com"));
    CHECK(constantTimeEq("123456", "123456") && !constantTimeEq("123456", "123457") && !constantTimeEq("123456", "12345") && constantTimeEq("", ""));
    CHECK(jsonEscape("a\"b\\c\nd") == "a\\\"b\\\\c\\nd" && jsonEscape(std::string("x\x01y")) == "x\\u0001y");
    CHECK(formValue("pin=123456&x=1", "pin") == "123456" && formValue("a=1&mode=3", "mode") == "3" && formValue("a=1", "mode").empty() && formValue("pinx=9&pin=1", "pin") == "1");
}

static void testParse() {
    Request r;
    CHECK(parseRequest("GET / HTTP/1.1\r\nHost: a", r) == Parse::Incomplete);
    CHECK(parseRequest("GARBAGE\r\n\r\n", r) == Parse::Bad);
    CHECK(parseRequest("POST /x HTTP/1.1\r\nContent-Length: 5\r\n\r\nab", r) == Parse::Incomplete);
    CHECK(parseRequest("POST /x HTTP/1.1\r\nContent-Length: 5\r\n\r\nabcde", r) == Parse::Ok && r.body == "abcde" && r.method == "POST");
    CHECK(parseRequest("POST /x HTTP/1.1\r\nContent-Length: 99999\r\n\r\n", r) == Parse::Bad || parseRequest("POST /x HTTP/1.1\r\nContent-Length: 99999\r\n\r\n", r) == Parse::TooBig);
    CHECK(parseRequest("POST /x HTTP/1.1\r\nContent-Length: abc\r\n\r\n", r) == Parse::Bad);
    CHECK(parseRequest(std::string(9000, 'a'), r) == Parse::TooBig);
    CHECK(parseRequest("GET /a HTTP/1.1\r\nHOST:   h  \r\nX-Token: t\r\n\r\n", r) == Parse::Ok && r.h["host"] == "h" && r.h["x-token"] == "t");
    CHECK(serialize(Response{}).find("HTTP/1.1 200 OK") == 0);
}

static void testPairingAndAuth() {
    FakeBackend b; Gate g(b); g.setPin("123456");
    const std::string peer = "192.168.1.9";
    CHECK(g.handle(req("GET", "/"), peer).body == "<html>page</html>");                    // the page itself needs no token
    CHECK(g.handle(req("GET", "/api/state"), peer).status == 401);                            // data does
    CHECK(g.handle(req("GET", "/api/state", "", "0123456789abcdef0123456789abcdef"), peer).status == 401);
    CHECK(g.handle(req("POST", "/api/login", "pin=000000"), peer).status == 401);
    auto ok = g.handle(req("POST", "/api/login", "pin=123456"), peer);
    CHECK(ok.status == 200 && ok.body.find("\"token\":\"00000000000000000000000000000001\"") != std::string::npos);
    const std::string tok = "00000000000000000000000000000001";
    CHECK(g.handle(req("GET", "/api/state", "", tok), peer).body == "{\"cpu\":1}");
    CHECK(g.handle(req("GET", "/nothing", "", tok), peer).status == 404);
    CHECK(g.pairedCount() == 1);
    g.setPin("654321");                                                                         // new PIN revokes every paired phone
    CHECK(g.handle(req("GET", "/api/state", "", tok), peer).status == 401 && g.pairedCount() == 0);
    CHECK(g.handle(req("POST", "/api/login", "pin=123456"), peer).status == 401 && g.handle(req("POST", "/api/login", "pin=654321"), peer).status == 200);
}

static void testNetworkRules() {
    FakeBackend b; Gate g(b); g.setPin("111111");
    CHECK(g.handle(req("GET", "/"), "8.8.8.8").status == 403);                                  // public address
    CHECK(g.handle(req("GET", "/", "", "", "evil.example.com"), "192.168.1.9").status == 403);   // DNS-rebinding style Host
    CHECK(g.handle(req("PUT", "/"), "192.168.1.9").status == 405);
    CHECK(g.handle(req("POST", "/api/login", "pin=111111"), "8.8.8.8").status == 403);
}

static void testRateLimit() {
    FakeBackend b; Gate g(b); g.setPin("111111");
    const std::string a = "192.168.1.20", other = "192.168.1.21";
    for (int i = 0; i < 4; ++i) { b.t += 1000; CHECK(g.handle(req("POST", "/api/login", "pin=999999"), a).status == 401); }
    b.t += 1000; CHECK(g.handle(req("POST", "/api/login", "pin=999999"), a).status == 401);   // 5th wrong PIN -> lock starts
    b.t += 1000; CHECK(g.handle(req("POST", "/api/login", "pin=111111"), a).status == 429);   // even the right PIN is refused while locked
    CHECK(g.handle(req("POST", "/api/login", "pin=111111"), other).status == 200);             // another phone is unaffected
    b.t += 301000; CHECK(g.handle(req("POST", "/api/login", "pin=111111"), a).status == 200);  // lock expires
}

static void testCommands() {
    FakeBackend b; Gate g(b); g.setPin("222222");
    const std::string peer = "10.0.0.5";
    g.handle(req("POST", "/api/login", "pin=222222"), peer);
    const std::string tok = "00000000000000000000000000000001";
    CHECK(g.handle(req("POST", "/api/mode", "mode=2", tok), peer).status == 200 && b.lastCmd == CmdMode && b.lastArg == 2);
    CHECK(g.handle(req("POST", "/api/mode", "mode=9", tok), peer).status == 400 && g.handle(req("POST", "/api/mode", "mode=x", tok), peer).status == 400 && g.handle(req("POST", "/api/mode", "", tok), peer).status == 400);
    CHECK(g.handle(req("POST", "/api/monitor", "on=0", tok), peer).status == 200 && b.lastCmd == CmdMonitor && b.lastArg == 0);
    CHECK(g.handle(req("POST", "/api/monitor", "on=1", tok), peer).status == 200 && b.lastArg == 1 && g.handle(req("POST", "/api/monitor", "on=7", tok), peer).status == 400);
    CHECK(g.handle(req("POST", "/api/restore", "", tok), peer).status == 200 && b.lastCmd == CmdRestore);
    CHECK(g.handle(req("POST", "/api/mode", "mode=1"), peer).status == 401);                   // no token, no command
    const int before = b.cmds; b.ctl = false;                                                   // user switched control off on the PC
    CHECK(g.handle(req("POST", "/api/mode", "mode=1", tok), peer).status == 403 && g.handle(req("POST", "/api/restore", "", tok), peer).status == 403 && b.cmds == before);
    CHECK(g.handle(req("GET", "/api/state", "", tok), peer).status == 200);                    // read-only still works
    CHECK(!b.log.empty());
}

int main() {
    testHelpers(); testParse(); testPairingAndAuth(); testNetworkRules(); testRateLimit(); testCommands();
    std::printf("remote: %d checks, %d failed\n", g_run, g_fail);
    return g_fail ? 1 : 0;
}
