#pragma once
// QUADREST Phase 4 - fleet policy for Team / Enterprise: an administrator signs a small policy that RESTRICTS what QUADREST may
// do on managed PCs (deployed as a file by GPO / Intune / any software-distribution tool; a future cloud console only produces it).
//
// Monotonic by construction: applyFleetPolicy() can only switch capabilities OFF or lower limits. It can never enable something
// the hardware, the Safety Manager or the user's own consent does not already allow. A tampered or unsigned policy is ignored.
#include "adaptive/policy.h"
#include "saas/license.h"
#include <algorithm>
#include <string>
#include <vector>

namespace quadrest::saas {

struct FleetPolicy {
    bool present = false;
    std::string org, id;
    bool monitorOnly = false;            // "this fleet only monitors"
    bool allowPriority = true, allowEcoQos = true, allowAffinity = true, allowMemoryTrim = true;
    unsigned maxActions = 0;             // 0 = no extra cap
    unsigned sessionMaxMinutes = 0;      // 0 = no extra cap
    bool allowCloudSync = true;          // false = the sync consent can never be turned on
    int forceMode = -1;                  // -1 = user chooses; 0..4 = TaskMode locked by the administrator
    std::vector<std::string> disabledFeatures;
    int64_t expires = 0;                 // 0 = never
};

enum class FleetStatus { None, Applied, Invalid, Expired };

inline FleetStatus loadFleetPolicy(const std::string& raw, ISignatureVerifier& v, int64_t now, FleetPolicy& out) {
    out = FleetPolicy{};
    std::string payload;
    switch (openToken(raw, "QP1", v, payload)) {
        case TokenStatus::Ok: break;
        case TokenStatus::Empty: return FleetStatus::None;
        default: return FleetStatus::Invalid;
    }
    FlatJson j(payload);
    if (j.num("v").value_or(0) != 1) return FleetStatus::Invalid;
    out.org = j.str("org").value_or(""); out.id = j.str("pol").value_or("");
    out.expires = (int64_t)j.num("exp").value_or(0);
    if (out.expires > 0 && now > out.expires) { out = FleetPolicy{}; return FleetStatus::Expired; }
    out.monitorOnly = j.boolean("monitor_only").value_or(false);
    out.allowPriority = j.boolean("allow_priority").value_or(true);
    out.allowEcoQos = j.boolean("allow_ecoqos").value_or(true);
    out.allowAffinity = j.boolean("allow_affinity").value_or(true);
    out.allowMemoryTrim = j.boolean("allow_memory_trim").value_or(true);
    out.allowCloudSync = j.boolean("allow_cloud_sync").value_or(true);
    out.maxActions = (unsigned)std::max(0.0, j.num("max_actions").value_or(0));
    out.sessionMaxMinutes = (unsigned)std::max(0.0, j.num("session_max_minutes").value_or(0));
    out.forceMode = (int)std::clamp(j.num("force_mode").value_or(-1), -1.0, 4.0);
    out.disabledFeatures = j.strArray("disabled_features");
    out.present = true;
    return FleetStatus::Applied;
}

inline void applyFleetPolicy(adapt::AdaptivePolicy& p, const FleetPolicy& f) {
    if (!f.present) return;
    p.managedByFleet = true;
    if (f.monitorOnly && !p.monitorOnly) { p.monitorOnly = true; p.monitorOnlyReason = "Managed by your organization: monitoring only."; }
    p.allowPriority = p.allowPriority && f.allowPriority && !f.monitorOnly;
    p.allowEcoQos = p.allowEcoQos && f.allowEcoQos && !f.monitorOnly;
    p.allowAffinity = p.allowAffinity && f.allowAffinity && !f.monitorOnly;
    p.allowMemoryTrim = p.allowMemoryTrim && f.allowMemoryTrim && !f.monitorOnly;
    p.allowCacheTrim = p.allowCacheTrim && f.allowMemoryTrim && !f.monitorOnly;
    if (!p.allowAffinity) p.backgroundLogicalBudget = 0;
    if (f.maxActions > 0) p.maxActions = std::min(p.maxActions, f.maxActions);
    if (f.sessionMaxMinutes > 0) p.sessionMaxMinutes = std::min(p.sessionMaxMinutes, f.sessionMaxMinutes);
    if (p.monitorOnly) p.maxActions = 0;
    p.rationale.push_back("Managed by " + (f.org.empty() ? std::string("your organization") : f.org) + ": the administrator's policy can only restrict, never extend, what QUADREST does.");
}

inline bool featureDisabledByFleet(const FleetPolicy& f, const std::string& featureId) {
    return f.present && std::find(f.disabledFeatures.begin(), f.disabledFeatures.end(), featureId) != f.disabledFeatures.end();
}

} // namespace quadrest::saas
