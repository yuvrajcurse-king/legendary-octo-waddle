#include "cpu/topology.h"
#include "core/logger.h"
#include "core/util.h"

#include <map>
#include <utility>
#include <vector>

namespace quadrest {

intel::CpuTopology detectCpuTopology() {
    intel::CpuTopology topo;
    DWORD len = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &len);
    if (len == 0) { logWarn(L"CPU topology not available"); return topo; }
    std::vector<BYTE> buf(len);
    if (!GetLogicalProcessorInformationEx(RelationProcessorCore, reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data()), &len)) {
        logWarn(L"CPU topology query failed");
        return topo;
    }
    std::map<std::pair<unsigned, unsigned>, intel::CpuTopology::Logical> byProc;   // (group, processor number) -> info
    unsigned physical = 0;
    for (DWORD off = 0; off < len;) {
        auto* p = reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data() + off);
        if (p->Relationship == RelationProcessorCore) {
            // EfficiencyClass is the byte right after Flags in PROCESSOR_RELATIONSHIP (documented layout). Older MinGW headers do not
            // name the member, so it is read by offset to build with every toolchain.
            const unsigned effClass = reinterpret_cast<const BYTE*>(&p->Processor.Flags)[1];
            for (WORD g = 0; g < p->Processor.GroupCount; ++g) {
                const GROUP_AFFINITY& ga = p->Processor.GroupMask[g];
                for (unsigned bit = 0; bit < 64; ++bit)
                    if (((unsigned long long)ga.Mask >> bit) & 1ull) {
                        intel::CpuTopology::Logical l;
                        l.physical = physical;
                        l.efficiencyClass = effClass;
                        byProc[{ga.Group, bit}] = l;
                    }
            }
            ++physical;
        }
        off += p->Size;
    }
    // L3 cache domains (CCX/CCD on multi-die Ryzen, one ring on most Intel desktop chips). Best effort: if the query fails every
    // logical processor stays in domain 0, which simply means "no cache-domain information".
    {
        DWORD clen = 0;
        GetLogicalProcessorInformationEx(RelationCache, nullptr, &clen);
        if (clen > 0) {
            std::vector<BYTE> cbuf(clen);
            if (GetLogicalProcessorInformationEx(RelationCache, reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(cbuf.data()), &clen)) {
                unsigned domain = 0;
                for (DWORD off = 0; off < clen;) {
                    auto* p = reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(cbuf.data() + off);
                    if (p->Relationship == RelationCache && p->Cache.Level == 3 && (p->Cache.Type == CacheUnified || p->Cache.Type == CacheData)) {
                        const GROUP_AFFINITY& ga = p->Cache.GroupMask;
                        for (unsigned bit = 0; bit < 64; ++bit)
                            if (((unsigned long long)ga.Mask >> bit) & 1ull) {
                                auto it = byProc.find({ga.Group, bit});
                                if (it != byProc.end()) it->second.l3 = domain;
                            }
                        ++domain;
                    }
                    off += p->Size;
                }
            }
        }
    }
    for (auto& kv : byProc) { kv.second.group = kv.first.first; topo.logical.push_back(kv.second); }
    topo.detected = !topo.logical.empty();
    logInfo(wfmt(L"CPU topology: %u physical cores, %u logical processors, %u L3 cache domain(s), %u processor group(s)%ls", physical, (unsigned)topo.logical.size(), topo.l3Domains(), topo.processorGroups(), topo.hybrid() ? L" (hybrid: multiple efficiency classes)" : L""));
    return topo;
}

} // namespace quadrest
