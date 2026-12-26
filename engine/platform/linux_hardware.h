#pragma once
// Linux system information discovery (no external commands required; /proc + /sys).
#include "telemetry/monitor.h"
#include "platform/os_info.h"
#include <cstdint>
#include <string>
#include <vector>

namespace quadrest::platform {

struct LinuxDriveInfo { std::wstring mount; std::wstring device; std::wstring kind; std::wstring fsType; uint64_t total=0; uint64_t freeBytes=0; };
struct LinuxGpuInfo { std::wstring name; std::wstring vendor; uint32_t vendorId=0; uint32_t deviceId=0; uint64_t dedicatedVram=0; bool integratedLikely=false; std::wstring key; };

struct LinuxSystemInfo {
    OsInfo os;
    std::string cpuName;
    unsigned physicalCores = 0;
    unsigned logicalCores = 0;
    uint64_t ramTotal = 0;
    std::vector<LinuxGpuInfo> gpus;
    std::vector<LinuxDriveInfo> drives;
    uint64_t uptimeSeconds = 0;
};

LinuxSystemInfo detectLinuxSystemInfo();

} // namespace quadrest::platform
