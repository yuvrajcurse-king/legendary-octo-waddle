#pragma once
// QUADREST Phase 4 - the Windows implementation of IProcessBackend. Uses only documented Win32 APIs:
//   OpenProcess, GetPriorityClass / SetPriorityClass, GetProcessAffinityMask / SetProcessAffinityMask,
//   GetProcessInformation / SetProcessInformation(ProcessPowerThrottling), GetProcessTimes.
// A process is only opened with the minimum rights (PROCESS_SET_INFORMATION | PROCESS_QUERY_LIMITED_INFORMATION). No debugging,
// no injection, no memory access, no termination, no suspension. Processes of other users / protected processes simply refuse
// to open and are reported as AccessDenied.
#include "optimizer/backend.h"
#include <windows.h>

namespace quadrest::opt {

class WinProcessBackend : public IProcessBackend {
public:
    BackendStatus query(uint32_t pid, ProcState& out) override;
    BackendStatus setPriority(uint32_t pid, uint64_t created, uint32_t priorityClass) override;
    BackendStatus setAffinity(uint32_t pid, uint64_t created, uint64_t mask) override;
    BackendStatus setEcoQos(uint32_t pid, uint64_t created, bool on) override;
    BackendStatus resetEcoQos(uint32_t pid, uint64_t created) override;
    BackendStatus trimWorkingSet(uint32_t pid, uint64_t created) override;
    BackendStatus trimSystemCache(uint64_t& before, uint64_t& after) override;
};

} // namespace quadrest::opt
