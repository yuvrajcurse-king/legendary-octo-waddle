#pragma once
// QUADREST Phase 4 - editions, entitlements and offline-verifiable licenses.
//
// Token format (JWT-like, but with a fixed algorithm so there is nothing to downgrade):
//     <PREFIX>.<base64url(payload JSON)>.<base64url(64-byte ECDSA P-256 signature r||s over the ASCII text "<PREFIX>.<payload b64>")>
// PREFIX is "QL1" for licenses and "QP1" for fleet policies, so a license can never be replayed as a policy or vice versa.
//
// Principles:
//  * Safety is never a paid feature: rollback, restore defaults, the Safety Manager and monitoring are free forever.
//  * An expired / missing / invalid license falls back to Free; it never disables monitoring or safety and never locks the user out.
//  * Verification is offline (public key in the binary); there is no phone-home. A future cloud portal only ISSUES tokens.
//  * Since 0.6.0 editions are enforced: Free keeps everything that matters for safety; Premium (Pro) adds Phone Remote, advanced reports and predictive analysis.
#include "saas/codec.h"
#include <algorithm>
#include <cstdint>
#include <string>

namespace quadrest::saas {

constexpr bool kEnforceEditions = true;       // paid Premium (Pro) edition is live; Free = monitoring + safety + manual optimization

enum class Edition { Free = 0, Pro, Team, Enterprise };
inline const char* editionName(Edition e) { switch (e) { case Edition::Pro: return "Pro"; case Edition::Team: return "Team"; case Edition::Enterprise: return "Enterprise"; default: return "Free"; } }
inline bool parseEdition(const std::string& s, Edition& e) {
    if (s == "free") e = Edition::Free; else if (s == "pro") e = Edition::Pro; else if (s == "team") e = Edition::Team; else if (s == "enterprise") e = Edition::Enterprise; else return false;
    return true;
}

// Monthly subscription catalog (INR). Free is limited; each paid tier is a 30-day renewable license.
// The tier ladder matches Feature::minEdition below, so entitlement is enforced by the existing offline license check.
struct Plan {
    const char* id;             // token "plan" field / vendor CLI --plan
    const char* name;           // UI name
    unsigned priceInr;          // per month
    unsigned days;              // license validity (0 = unlimited)
    Edition edition;            // entitlement granted
    const char* tagline;
};
inline constexpr Plan kPlans[4] = {
    {"free",       "Free",       0,    0,  Edition::Free,       "Limited: monitoring, safety and manual optimization"},
    {"starter",    "Starter",    30,   30, Edition::Pro,        "Phone Remote, Smart Insights and advanced reports"},
    {"pro",        "Pro",        300,  30, Edition::Team,       "Starter + fleet policy and central reporting"},
    {"enterprise", "Enterprise", 3000, 30, Edition::Enterprise, "Pro + audit export, full enterprise entitlement"},
};
inline const Plan& planFor(Edition e) { return kPlans[(int)std::clamp((int)e, 0, 3)]; }
inline const Plan* findPlan(const std::string& id) {
    for (const auto& p : kPlans) if (id == p.id) return &p;
    return nullptr;
}
inline bool planIsPaid(Edition e) { return e != Edition::Free; }

enum class Feature {
    Dashboard, Monitoring, BasicProfiles, BasicRecommendations, ManualOptimization, SafetyRollback,   // Free
    AdvancedProfiles, AutoTaskDetection, PredictiveAnalysis, AdvancedReports, CustomPolicies, PhoneRemote,   // Pro (Premium)
    FleetPolicy, CentralReporting,                                                                    // Team
    AuditExport                                                                                       // Enterprise
};
inline Edition minEdition(Feature f) {
    switch (f) {
        case Feature::Dashboard: case Feature::Monitoring: case Feature::BasicProfiles: case Feature::BasicRecommendations: case Feature::ManualOptimization: case Feature::SafetyRollback: return Edition::Free;
        case Feature::AdvancedProfiles: case Feature::AutoTaskDetection: case Feature::PredictiveAnalysis: case Feature::AdvancedReports: case Feature::CustomPolicies: case Feature::PhoneRemote: return Edition::Pro;
        case Feature::FleetPolicy: case Feature::CentralReporting: return Edition::Team;
        default: return Edition::Enterprise;
    }
}
inline const char* featureName(Feature f) {
    switch (f) {
        case Feature::Dashboard: return "Dashboard"; case Feature::Monitoring: return "Resource monitoring"; case Feature::BasicProfiles: return "Basic task profiles";
        case Feature::BasicRecommendations: return "Basic recommendations"; case Feature::ManualOptimization: return "Manual optimization"; case Feature::SafetyRollback: return "Safety + rollback";
        case Feature::AdvancedProfiles: return "Advanced profiles"; case Feature::AutoTaskDetection: return "Automatic task detection"; case Feature::PredictiveAnalysis: return "Predictive analysis";
        case Feature::AdvancedReports: return "Advanced reports"; case Feature::CustomPolicies: return "Custom workload policies"; case Feature::PhoneRemote: return "Phone remote"; case Feature::FleetPolicy: return "Fleet policy";
        case Feature::CentralReporting: return "Central reporting"; default: return "Audit export";
    }
}
inline bool isSafetyCritical(Feature f) { return f == Feature::SafetyRollback || f == Feature::Monitoring || f == Feature::Dashboard; }
inline bool entitled(Edition e, Feature f) {
    if (isSafetyCritical(f)) return true;                    // never gated, whatever the edition or license state
    if (!kEnforceEditions) return true;                      // beta: everything unlocked
    return (int)e >= (int)minEdition(f);
}

class ISignatureVerifier {
public:
    virtual ~ISignatureVerifier() = default;
    // `message` is the signed ASCII text, `sig` the raw 64-byte signature. Must return false when no vendor key is configured.
    virtual bool verify(const std::string& message, const std::string& sig) = 0;
};

// Splits "<prefix>.<b64payload>.<b64sig>", verifies the signature and returns the decoded payload.
enum class TokenStatus { Ok, Empty, Malformed, WrongType, BadSignature };
inline TokenStatus openToken(const std::string& raw, const char* prefix, ISignatureVerifier& v, std::string& payload) {
    size_t a = raw.find_first_not_of(" \t\r\n"), z = raw.find_last_not_of(" \t\r\n");
    if (a == std::string::npos) return TokenStatus::Empty;
    const std::string tok = raw.substr(a, z - a + 1);
    const size_t d1 = tok.find('.'), d2 = d1 == std::string::npos ? d1 : tok.find('.', d1 + 1);
    if (d1 == std::string::npos || d2 == std::string::npos || tok.find('.', d2 + 1) != std::string::npos) return TokenStatus::Malformed;
    if (tok.substr(0, d1) != prefix) return TokenStatus::WrongType;
    std::string sig;
    if (!b64urlDecode(tok.substr(d2 + 1), sig) || sig.size() != 64) return TokenStatus::Malformed;
    if (!v.verify(tok.substr(0, d2), sig)) return TokenStatus::BadSignature;
    if (!b64urlDecode(tok.substr(d1 + 1, d2 - d1 - 1), payload)) return TokenStatus::Malformed;
    return TokenStatus::Ok;
}

enum class LicenseState { None, Valid, ValidGrace, Expired, NotYetValid, Invalid, WrongDevice, ClockTampered };
inline const char* licenseStateName(LicenseState s) {
    switch (s) {
        case LicenseState::Valid: return "valid"; case LicenseState::ValidGrace: return "expired - grace period"; case LicenseState::Expired: return "expired";
        case LicenseState::NotYetValid: return "not valid yet"; case LicenseState::Invalid: return "invalid"; case LicenseState::WrongDevice: return "issued for another device";
        case LicenseState::ClockTampered: return "system clock moved backwards"; default: return "none";
    }
}

struct LicenseInfo {
    LicenseState state = LicenseState::None;
    Edition licensed = Edition::Free;      // what the token says
    Edition effective = Edition::Free;     // what applies now (Free unless Valid / ValidGrace)
    std::string id, org, plan;             // plan = signed plan id ("starter"/"pro"/"enterprise"), falls back to edition name
    int64_t notBefore = 0, expires = 0;    // unix seconds
    unsigned seats = 1;
    int graceDaysLeft = 0;
};

constexpr int64_t kGraceSeconds = 14ll * 86400ll;

// now / lastSeen: unix seconds. lastSeen = the latest time QUADREST has ever observed (persisted); a clock moved back by more
// than a day is treated as tampering and the license is not honoured until the clock is right again.
inline LicenseInfo evaluateLicense(const std::string& rawToken, ISignatureVerifier& v, int64_t now, int64_t lastSeen, const std::string& deviceHash) {
    LicenseInfo L;
    std::string payload;
    switch (openToken(rawToken, "QL1", v, payload)) {
        case TokenStatus::Ok: break;
        case TokenStatus::Empty: return L;
        default: L.state = LicenseState::Invalid; return L;
    }
    FlatJson j(payload);
    auto ed = j.str("ed");
    if (!ed || !parseEdition(*ed, L.licensed) || !j.num("exp") || j.num("v").value_or(0) != 1) { L.state = LicenseState::Invalid; L.licensed = Edition::Free; return L; }
    L.id = j.str("lic").value_or(""); L.org = j.str("org").value_or("");
    L.plan = j.str("plan").value_or(planFor(L.licensed).id);
    L.notBefore = (int64_t)j.num("nbf").value_or(0); L.expires = (int64_t)*j.num("exp");
    L.seats = (unsigned)std::max(1.0, j.num("seats").value_or(1));
    if (auto dev = j.str("dev"); dev && !dev->empty() && *dev != deviceHash) { L.state = LicenseState::WrongDevice; return L; }
    if (lastSeen > 0 && now + 86400 < lastSeen) { L.state = LicenseState::ClockTampered; return L; }
    if (now < L.notBefore) { L.state = LicenseState::NotYetValid; return L; }
    if (now <= L.expires) { L.state = LicenseState::Valid; L.effective = L.licensed; return L; }
    if (now <= L.expires + kGraceSeconds) { L.state = LicenseState::ValidGrace; L.effective = L.licensed; L.graceDaysLeft = (int)((L.expires + kGraceSeconds - now + 86399) / 86400); return L; }
    L.state = LicenseState::Expired;
    return L;
}

} // namespace quadrest::saas
