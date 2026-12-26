#pragma once
// QUADREST Phase 4 - fills the OS-neutral HardwareProfile / PowerContext from Windows (read-only queries).
#include "adaptive/hardware_profile.h"
#include "telemetry/monitor.h"

namespace quadrest {

adapt::HardwareProfile detectHardwareProfile(const HardwareInfo& hw, const intel::CpuTopology& topo);
// Refreshes which telemetry is actually delivering data (call every few samples; the sources can appear later, e.g. when the
// user starts LibreHardwareMonitor). Returns true if anything changed.
bool updateTelemetryCaps(adapt::HardwareProfile& hp, const Snapshot& s);
adapt::PowerContext readPowerContext();

} // namespace quadrest
