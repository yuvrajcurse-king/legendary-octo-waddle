#pragma once
// QUADREST Phase 4 - abstraction of "the thing that really changes a process". The Windows implementation
// (optimizer/win_backend.cpp) calls the documented Win32 APIs; tests use an in-memory fake. This is what keeps the
// controller logic (consent, identity checks, rollback, crash recovery) testable without Windows.
#include <cstdint>
#include <string>

namespace quadrest::opt {

enum class BackendStatus { Ok, AccessDenied, Gone, Unsupported, Failed };

struct ProcState {
    bool alive = false;
    uint64_t created = 0;             // creation time of the instance behind this pid
    uint32_t priorityClass = 0;
    uint64_t affinityMask = 0, systemMask = 0;     // group 0
    uint64_t workingSet = 0;          // physical memory currently used by the process (0 = unknown)
    bool ecoQosControlled = false;    // an EcoQoS setting (on or off) already exists for this process: not the system default
    bool ecoQosOn = false;
};

class IProcessBackend {
public:
    virtual ~IProcessBackend() = default;
    virtual BackendStatus query(uint32_t pid, ProcState& out) = 0;
    // `created` guards against pid reuse: the backend must refuse (Gone) if the process behind `pid` is a different instance.
    virtual BackendStatus setPriority(uint32_t pid, uint64_t created, uint32_t priorityClass) = 0;
    virtual BackendStatus setAffinity(uint32_t pid, uint64_t created, uint64_t mask) = 0;
    virtual BackendStatus setEcoQos(uint32_t pid, uint64_t created, bool on) = 0;
    virtual BackendStatus resetEcoQos(uint32_t pid, uint64_t created) = 0;   // back to "system managed"
    // Asks Windows to move the idle pages of the process out of RAM (nothing is closed or lost; pages return on demand).
    virtual BackendStatus trimWorkingSet(uint32_t pid, uint64_t created) = 0;
    // System-wide: asks Windows to release the file-system cache working set (SetSystemFileCacheSize). Needs administrator rights
    // (AccessDenied otherwise). Returns the cache size in bytes before and after. Nothing is deleted: Windows refills it on demand.
    virtual BackendStatus trimSystemCache(uint64_t& before, uint64_t& after) = 0;
};

// Persistent storage for the undo journal (write-ahead log). Atomic replace semantics are the implementation's job.
class IJournalStore {
public:
    virtual ~IJournalStore() = default;
    virtual bool load(std::string& out) = 0;     // false = nothing stored
    virtual bool save(const std::string& data) = 0;
    virtual bool clear() = 0;
};

} // namespace quadrest::opt
