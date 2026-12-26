#pragma once
// QUADREST Phase 4 - the data model of an optimization action. Every action carries the metadata the product principles
// demand: description, expected effect, risk, permission, reversibility and a validation result.
#include "intelligence/recommendations.h"   // Risk
#include "intelligence/types.h"
#include <cstdint>
#include <string>
#include <vector>

namespace quadrest::opt {

// Windows priority-class constants, duplicated here so that the controller stays OS-independent and testable.
constexpr uint32_t kPrioIdle = 0x00000040, kPrioBelowNormal = 0x00004000, kPrioNormal = 0x00000020, kPrioAboveNormal = 0x00008000,
                   kPrioHigh = 0x00000080, kPrioRealtime = 0x00000100;

// TrimMemory is a one-shot action: it asks Windows to move the idle pages of a background program out of RAM. There is nothing to
// undo (Windows pages them back in by itself when the program needs them), so it is never written to the undo journal.
enum class ActionKind { LowerPriority = 0, EcoQos, RestrictAffinity, TrimMemory };
inline const char* actionKindName(ActionKind k) { return k == ActionKind::LowerPriority ? "priority" : k == ActionKind::EcoQos ? "efficiency_mode" : k == ActionKind::RestrictAffinity ? "affinity" : "memory_trim"; }

struct Validation {
    bool ok = false;
    std::vector<std::string> reasons;   // why it was rejected (empty when ok)
    std::vector<std::string> codes;     // machine-readable, safe to export
};

struct PlannedAction {
    uint32_t pid = 0;
    uint64_t created = 0;               // process creation time: identity of the process instance
    std::string exe;                    // lower-case executable name (local display only, never exported)
    intel::AppCategory category = intel::AppCategory::Unknown;
    ActionKind kind = ActionKind::LowerPriority;
    uint64_t value = 0;                 // affinity mask for RestrictAffinity (group 0); unused otherwise
    uint64_t sizeBytes = 0;             // TrimMemory: working set of the process when the plan was made (what could be freed at most)
    std::string description, expectedEffect;
    intel::Risk risk = intel::Risk::Low;
    std::string permission = "Needs your approval. No administrator rights are needed for your own programs.";
    bool reversible = true;
    bool selected = true;               // the user can untick individual actions before applying
    Validation validation;
};

// What was changed and how to put it back (also the content of the crash-recovery journal).
struct UndoRecord {
    uint32_t pid = 0;
    uint64_t created = 0;
    std::string exe;
    ActionKind kind = ActionKind::LowerPriority;
    uint64_t original = 0;              // priority class / affinity mask before the change
    uint64_t applied = 0;               // value that was set
    double t = 0;                       // when (monotonic seconds)
};

} // namespace quadrest::opt
