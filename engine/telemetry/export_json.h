#pragma once
// QUADREST - session export in a stable, versioned JSON schema ("quadrest.session/1").
// Designed to be GPU-vendor-neutral: every adapter is an element of "gpus", unavailable values are JSON null (never 0).
// No LUIDs, serial numbers, usernames or paths are written - only hardware model names the user can already see.
#include "telemetry/monitor.h"
#include <string>
#include <vector>

namespace quadrest {
std::string sessionToJson(const HardwareInfo& hw, const std::vector<Snapshot>& samples, const std::string& appVersion);
}
