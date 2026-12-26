#pragma once
// QUADREST Phase 3 - converts the Windows-side Snapshot / Settings into the OS-neutral types of the intelligence layer.
#include "core/config.h"
#include "intelligence/process_catalog.h"
#include "intelligence/types.h"
#include "telemetry/monitor.h"
#include <windows.h>

namespace quadrest {

class TelemetryAdapter {
public:
    explicit TelemetryAdapter(const HardwareInfo& hw) : hw_(hw) {}
    intel::TelemetryPoint convert(const Snapshot& s);
private:
    void refreshDrives();
    const HardwareInfo& hw_;
    ULONGLONG lastDriveMs_ = 0;
    bool driveOk_ = false;
    double minFreePct_ = 100;
    uint64_t minFreeBytes_ = 0;
};

intel::UserLists userListsFrom(const Settings& s);

} // namespace quadrest
