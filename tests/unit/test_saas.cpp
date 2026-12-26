// QUADREST Phase 4 - tests for editions, licenses, fleet policy and the consent-gated outbox (OS independent):
//   g++ -std=c++20 -Iengine tests/unit/test_saas.cpp -o test_saas && ./test_saas
// The signature check itself (Windows CNG ECDSA P-256) is exercised on Windows; here a MOCK verifier stands in for it.
#include "adaptive/policy.h"
#include "saas/fleet_policy.h"
#include "saas/license.h"
#include "saas/outbox.h"
#include "test_support.h"
#include <cstring>

using namespace quadrest;
using namespace quadrest::saas;

// MOCK (tests only): "signature" = 64 bytes derived from the message with a secret, so tampering is detected.
struct MockVerifier : ISignatureVerifier {
    bool configured = true;
    static std::string sign(const std::string& m) { std::string s(64, '\0'); uint32_t h = 2166136261u; for (char c : m) h = (h ^ (uint8_t)c) * 16777619u; for (int i = 0; i < 64; ++i) { h = h * 1664525u + 1013904223u; s[(size_t)i] = (char)(h >> 24); } return s; }
    bool verify(const std::string& m, const std::string& sig) override { return configured && sig == sign(m); }
};
static std::string mint(const char* prefix, const std::string& payloadJson) {
    const std::string head = std::string(prefix) + "." + b64urlEncode(payloadJson);
    return head + "." + b64urlEncode(MockVerifier::sign(head));
}

static void testBase64AndJson() {
    for (std::string s : {std::string(""), std::string("a"), std::string("ab"), std::string("abc"), std::string("hello world \xff\x00\x01", 14)}) {
        std::string d; CHECK(b64urlDecode(b64urlEncode(s), d) && d == s);
    }
    std::string d;
    CHECK(!b64urlDecode("ab+/", d) && !b64urlDecode("ab=", d) && !b64urlDecode("a b", d) && !b64urlDecode("a", d));   // strict: standard alphabet / padding / spaces rejected
    FlatJson j("{ \"a\": \"x\\\"y\", \"n\": 42.5, \"t\": true, \"f\" : false, \"arr\": [\"p\", \"q\"], \"neg\":-3 }");
    CHECK(j.str("a") == std::string("x\"y") && j.num("n") == 42.5 && j.boolean("t") == true && j.boolean("f") == false && j.num("neg") == -3.0);
    CHECK(j.strArray("arr").size() == 2 && j.strArray("arr")[1] == "q" && !j.str("missing") && !j.num("a"));
}

static void testEntitlements() {
    CHECK(entitled(Edition::Free, Feature::SafetyRollback) && entitled(Edition::Free, Feature::Monitoring) && entitled(Edition::Free, Feature::Dashboard));
    CHECK(minEdition(Feature::ManualOptimization) == Edition::Free && minEdition(Feature::AutoTaskDetection) == Edition::Pro && minEdition(Feature::FleetPolicy) == Edition::Team);
    CHECK(minEdition(Feature::AuditExport) == Edition::Enterprise);
    CHECK(isSafetyCritical(Feature::SafetyRollback));
    // Premium is enforced: Free cannot use the paid features, Pro can, and safety features are never locked
    CHECK(kEnforceEditions && !entitled(Edition::Free, Feature::PredictiveAnalysis) && !entitled(Edition::Free, Feature::PhoneRemote) && entitled(Edition::Pro, Feature::PhoneRemote));
    CHECK(minEdition(Feature::PhoneRemote) == Edition::Pro && entitled(Edition::Free, Feature::SafetyRollback) && entitled(Edition::Free, Feature::ManualOptimization));
    // the matrix itself (what WOULD apply once enforcement is switched on)
    CHECK((int)Edition::Pro >= (int)minEdition(Feature::AdvancedReports) && (int)Edition::Free < (int)minEdition(Feature::AdvancedReports));
}

static void testPlans() {
    // Free limited + 3 monthly paid plans (INR 30 / 300 / 3000), each mapped to its entitlement edition
    CHECK(kPlans[0].priceInr == 0 && kPlans[0].edition == Edition::Free && kPlans[0].days == 0);
    CHECK(kPlans[1].priceInr == 30 && kPlans[1].edition == Edition::Pro && kPlans[1].days == 30);
    CHECK(kPlans[2].priceInr == 300 && kPlans[2].edition == Edition::Team && kPlans[2].days == 30);
    CHECK(kPlans[3].priceInr == 3000 && kPlans[3].edition == Edition::Enterprise && kPlans[3].days == 30);
    CHECK(findPlan("starter") && findPlan("starter")->priceInr == 30);
    CHECK(findPlan("pro") && findPlan("pro")->priceInr == 300);
    CHECK(findPlan("enterprise") && findPlan("enterprise")->priceInr == 3000);
    CHECK(!findPlan("unknown") && !planIsPaid(Edition::Free) && planIsPaid(Edition::Pro));
    CHECK(std::strcmp(planFor(Edition::Team).id, "pro") == 0);
    // Free is limited, but safety / monitoring / manual optimization stay free on every tier
    const Feature freeOnly[] = {Feature::Dashboard, Feature::Monitoring, Feature::BasicProfiles, Feature::BasicRecommendations, Feature::ManualOptimization, Feature::SafetyRollback};
    for (auto f : freeOnly) CHECK(entitled(Edition::Free, f));
    const Feature paid[] = {Feature::PhoneRemote, Feature::PredictiveAnalysis, Feature::AdvancedReports, Feature::AutoTaskDetection, Feature::AdvancedProfiles, Feature::CustomPolicies};
    for (auto f : paid) CHECK(!entitled(Edition::Free, f) && entitled(kPlans[1].edition, f));
    CHECK(!entitled(kPlans[1].edition, Feature::FleetPolicy) && entitled(kPlans[2].edition, Feature::FleetPolicy));
    CHECK(!entitled(kPlans[2].edition, Feature::AuditExport) && entitled(kPlans[3].edition, Feature::AuditExport));
    // monthly license carries the signed plan id, and expires after the paid month (plus grace)
    MockVerifier v; const int64_t now = 1'800'000'000;
    const std::string month = "{\"v\":1,\"lic\":\"pay_123\",\"ed\":\"pro\",\"plan\":\"starter\",\"price_inr\":30,\"period\":\"monthly\",\"org\":\"Buyer\",\"nbf\":1799996400,\"exp\":1802592000}";
    auto L = evaluateLicense(mint("QL1", month), v, now, 0, "");
    CHECK(L.state == LicenseState::Valid && L.effective == Edition::Pro && L.plan == "starter" && L.org == "Buyer");
    CHECK(evaluateLicense(mint("QL1", month), v, 1802592000 + 3600, 0, "").state == LicenseState::ValidGrace);
    CHECK(evaluateLicense(mint("QL1", month), v, 1802592000 + 15 * 86400, 0, "").effective == Edition::Free);
}

static void testLicense() {
    MockVerifier v; const int64_t now = 1'800'000'000;
    const std::string pay = "{\"v\":1,\"lic\":\"L-1\",\"ed\":\"pro\",\"org\":\"Acme\",\"nbf\":1700000000,\"exp\":1900000000,\"seats\":5}";
    auto L = evaluateLicense(mint("QL1", pay), v, now, 0, "dev");
    CHECK(L.state == LicenseState::Valid && L.effective == Edition::Pro && L.seats == 5 && L.org == "Acme");
    CHECK(evaluateLicense("", v, now, 0, "d").state == LicenseState::None);
    CHECK(evaluateLicense("   \n", v, now, 0, "d").effective == Edition::Free);
    // tamper: change edition in the payload without re-signing
    { std::string t = mint("QL1", pay); const size_t d1 = t.find('.'), d2 = t.find('.', d1 + 1);
      std::string forged = "QL1." + b64urlEncode("{\"v\":1,\"lic\":\"L-1\",\"ed\":\"enterprise\",\"nbf\":1700000000,\"exp\":1900000000}") + t.substr(d2);
      auto F = evaluateLicense(forged, v, now, 0, "d");
      CHECK(F.state == LicenseState::Invalid && F.effective == Edition::Free); }
    // a policy token is not a license
    CHECK(evaluateLicense(mint("QP1", pay), v, now, 0, "d").state == LicenseState::Invalid);
    // no vendor key configured in the binary -> every license is invalid, user stays on Free
    { MockVerifier nokey; nokey.configured = false; CHECK(evaluateLicense(mint("QL1", pay), nokey, now, 0, "d").effective == Edition::Free); }
    // expiry, grace period, not yet valid
    CHECK(evaluateLicense(mint("QL1", pay), v, 1900000000 + 3600, 0, "d").state == LicenseState::ValidGrace);
    { auto g = evaluateLicense(mint("QL1", pay), v, 1900000000 + 3600, 0, "d"); CHECK(g.effective == Edition::Pro && g.graceDaysLeft >= 13 && g.graceDaysLeft <= 14); }
    { auto e = evaluateLicense(mint("QL1", pay), v, 1900000000 + 15ll * 86400, 0, "d"); CHECK(e.state == LicenseState::Expired && e.effective == Edition::Free); }
    CHECK(evaluateLicense(mint("QL1", pay), v, 1600000000, 0, "d").state == LicenseState::NotYetValid);
    // device binding
    const std::string bound = "{\"v\":1,\"ed\":\"team\",\"exp\":1900000000,\"dev\":\"abc123\"}";
    CHECK(evaluateLicense(mint("QL1", bound), v, now, 0, "abc123").state == LicenseState::Valid);
    CHECK(evaluateLicense(mint("QL1", bound), v, now, 0, "other").state == LicenseState::WrongDevice);
    // clock rolled back by more than a day relative to the latest time ever seen
    CHECK(evaluateLicense(mint("QL1", pay), v, now - 10 * 86400, now, "d").state == LicenseState::ClockTampered);
    CHECK(evaluateLicense(mint("QL1", pay), v, now - 3600, now, "d").state == LicenseState::Valid);   // small drift (DST, NTP) is fine
    // malformed
    for (const char* bad : {"QL1.abc", "QL1.a.b.c", "QL1..", "garbage", "QL1.e30.AAAA"}) CHECK(evaluateLicense(bad, v, now, 0, "d").state == LicenseState::Invalid);
    // missing / wrong fields
    CHECK(evaluateLicense(mint("QL1", "{\"v\":1,\"ed\":\"platinum\",\"exp\":1900000000}"), v, now, 0, "d").state == LicenseState::Invalid);
    CHECK(evaluateLicense(mint("QL1", "{\"v\":2,\"ed\":\"pro\",\"exp\":1900000000}"), v, now, 0, "d").state == LicenseState::Invalid);
}

static void testFleetPolicy() {
    MockVerifier v; const int64_t now = 1'800'000'000;
    FleetPolicy f;
    CHECK(loadFleetPolicy("", v, now, f) == FleetStatus::None && !f.present);
    const std::string pay = "{\"v\":1,\"org\":\"Acme IT\",\"pol\":\"P7\",\"allow_affinity\":false,\"max_actions\":4,\"session_max_minutes\":30,\"force_mode\":2,\"disabled_features\":[\"auto_detect\"],\"allow_cloud_sync\":false,\"exp\":1900000000}";
    CHECK(loadFleetPolicy(mint("QP1", pay), v, now, f) == FleetStatus::Applied && f.present && !f.allowAffinity && f.maxActions == 4 && f.forceMode == 2 && !f.allowCloudSync);
    CHECK(featureDisabledByFleet(f, "auto_detect") && !featureDisabledByFleet(f, "other"));
    CHECK(loadFleetPolicy(mint("QL1", pay), v, now, f) == FleetStatus::Invalid && !f.present);               // a license is not a policy
    CHECK(loadFleetPolicy(mint("QP1", pay), v, 1900000000 + 1, f) == FleetStatus::Expired && !f.present);
    { std::string t = mint("QP1", pay); t[t.size() - 3] ^= 1; CHECK(loadFleetPolicy(t, v, now, f) == FleetStatus::Invalid); }   // flipped signature bit
    // MONOTONIC: no fleet policy can ever make the adaptive policy more permissive than the hardware-derived one
    adapt::PowerContext ac;
    const adapt::HardwareProfile pcs[] = {fake::pc(2, 2, 4, adapt::StorageKind::Hdd), fake::pc(8, 2, 16, adapt::StorageKind::Nvme), fake::pc(16, 2, 32, adapt::StorageKind::Nvme, true, 8), fake::pc(24, 2, 128, adapt::StorageKind::Nvme)};
    for (const auto& hw : pcs) {
        for (int mask = 0; mask < 64; ++mask) {
            FleetPolicy fp; fp.present = true;
            fp.monitorOnly = mask & 1; fp.allowPriority = !(mask & 2); fp.allowEcoQos = !(mask & 4); fp.allowAffinity = !(mask & 8);
            fp.maxActions = (mask & 16) ? 2 : 0; fp.sessionMaxMinutes = (mask & 32) ? 15 : 0;
            auto base = adapt::deriveAdaptivePolicy(hw, ac);
            auto p = base;
            applyFleetPolicy(p, fp);
            CHECK(p.managedByFleet);
            CHECK(!(p.allowPriority && !base.allowPriority) && !(p.allowEcoQos && !base.allowEcoQos) && !(p.allowAffinity && !base.allowAffinity));
            CHECK(p.maxActions <= base.maxActions && p.sessionMaxMinutes <= base.sessionMaxMinutes && (!base.monitorOnly || p.monitorOnly));
            if (fp.monitorOnly) CHECK(p.monitorOnly && !p.allowPriority && !p.allowEcoQos && !p.allowAffinity && p.maxActions == 0);
            if (!p.allowAffinity) CHECK(p.backgroundLogicalBudget == 0);
        }
    }
    // not present -> untouched
    { auto base = adapt::deriveAdaptivePolicy(pcs[1], ac), p = base; applyFleetPolicy(p, FleetPolicy{}); CHECK(p.maxActions == base.maxActions && !p.managedByFleet); }
}

static void testOutbox() {
    Outbox o;
    const std::string good = "{\"schema\":\"quadrest.optsession/1\",\"tier\":\"Mainstream\",\"changes\":{\"applied\":3}}";
    CHECK(o.enqueue("quadrest.optsession/1", good) == Outbox::Result::ConsentOff && o.size() == 0);               // default: nothing is even queued
    o.setForbidden({"Yuvraj", "DESKTOP-ABC123"});
    o.setConsent(SyncConsent::Diagnostics);
    CHECK(o.enqueue("quadrest.optsession/1", good) == Outbox::Result::Queued && o.size() == 1);
    CHECK(o.enqueue("quadrest.analysis/1", good) == Outbox::Result::SchemaNotAllowed);                            // analysis only with the analytics level
    CHECK(o.enqueue("quadrest.session/1", good) == Outbox::Result::SchemaNotAllowed);                             // raw telemetry sessions are never allowed
    CHECK(o.enqueue("quadrest.optsession/1", "{\"app\":\"chrome.exe\"}") == Outbox::Result::NotAnonymous);
    CHECK(o.enqueue("quadrest.optsession/1", "{\"p\":\"C:\\\\Users\\\\x\"}") == Outbox::Result::NotAnonymous);
    CHECK(o.enqueue("quadrest.optsession/1", "{\"u\":\"me@example.com\"}") == Outbox::Result::NotAnonymous);
    CHECK(o.enqueue("quadrest.optsession/1", "{\"u\":\"yuvraj\"}") == Outbox::Result::NotAnonymous);              // user name, case-insensitive
    CHECK(o.enqueue("quadrest.optsession/1", "{\"h\":\"desktop-abc123\"}") == Outbox::Result::NotAnonymous);      // computer name
    o.setConsent(SyncConsent::Analytics);
    CHECK(o.enqueue("quadrest.analysis/1", good) == Outbox::Result::Queued && o.size() == 2);
    NullTransport nt; std::string err;
    CHECK(o.drain(nt, err) == 0 && o.size() == 2 && !err.empty());                                                // the shipped transport sends nothing
    struct Ok : ITransport { int n = 0; bool send(const OutboxItem&, std::string&) override { ++n; return true; } } okT;
    CHECK(o.drain(okT, err) == 2 && okT.n == 2 && o.size() == 0);
    o.enqueue("quadrest.optsession/1", good);
    o.setConsent(SyncConsent::Off);                                                                               // withdrawing consent discards the queue
    CHECK(o.size() == 0);
    // device id: random, 32 hex chars, derived from nothing else
    uint8_t r[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 255};
    CHECK(newDeviceId(r) == "000102030405060708090a0b0c0d0eff");
    // queue is bounded
    Outbox small(3); small.setConsent(SyncConsent::Diagnostics);
    for (int i = 0; i < 10; ++i) small.enqueue("quadrest.optsession/1", good);
    CHECK(small.size() == 3);
}

int main() {
    testBase64AndJson();
    testEntitlements();
    testPlans();
    testLicense();
    testFleetPolicy();
    testOutbox();
    std::printf("%s: %d checks, %d failed\n", g_fail ? "FAILED" : "OK", g_run, g_fail);
    return g_fail ? 1 : 0;
}
