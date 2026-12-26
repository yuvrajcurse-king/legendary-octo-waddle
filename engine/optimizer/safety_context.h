// One place that turns policy + plan facts into the SafetyContext, shared by the Win32 UI and (next) the engine DLL.
#pragma once
#include "safety/safety_manager.h"

namespace quadrest::opt {
template <class Policy, class Lists>
SafetyContext makeSafetyContext(const Policy& p, const Lists& lists, bool antiCheat, uint32_t selfPid) {
    SafetyContext c;
    c.consentGiven = true;
    c.monitorOnly = p.monitorOnly; c.allowPriority = p.allowPriority; c.allowEcoQos = p.allowEcoQos;
    c.allowAffinity = p.allowAffinity; c.allowMemoryTrim = p.allowMemoryTrim;
    c.antiCheatActive = antiCheat; c.selfPid = selfPid; c.maxActions = p.maxActions; c.lists = lists;
    return c;
}
}  // namespace quadrest::opt
