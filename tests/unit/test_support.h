#pragma once
// Shared by the Phase 4 tests: tiny check macro + fake PCs.
#include "adaptive/hardware_profile.h"
#include <cstdio>
#include <string>

static int g_fail = 0, g_run = 0;
#define CHECK(c) do { ++g_run; if (!(c)) { ++g_fail; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_EQ_STR(a, b) do { ++g_run; std::string _a = (a), _b = (b); if (_a != _b) { ++g_fail; std::printf("FAIL %s:%d  \"%s\" != \"%s\"\n", __FILE__, __LINE__, _a.c_str(), _b.c_str()); } } while (0)

namespace fake {
using namespace quadrest;
// Builds a topology: `phys` cores, `tpc` threads per core, optional hybrid (last `eCores` physical cores are efficiency cores, one thread each) and `l3` cache domains.
inline intel::CpuTopology topo(unsigned phys, unsigned tpc, unsigned eCores = 0, unsigned l3 = 1, unsigned groupSize = 64) {
    intel::CpuTopology t; t.detected = true;
    const unsigned pCores = phys - eCores;
    unsigned idx = 0;
    for (unsigned c = 0; c < phys; ++c) {
        const bool e = c >= pCores;
        const unsigned threads = e ? 1 : tpc;
        for (unsigned k = 0; k < threads; ++k) {
            intel::CpuTopology::Logical l; l.physical = c; l.efficiencyClass = e ? 0 : (eCores ? 1 : 0);
            l.l3 = (c * l3) / phys; l.group = idx / groupSize; ++idx;
            t.logical.push_back(l);
        }
    }
    return t;
}
inline adapt::HardwareProfile pc(unsigned phys, unsigned tpc, double ramGb, adapt::StorageKind st, bool laptop = false, unsigned eCores = 0, unsigned l3 = 1) {
    adapt::HardwareProfile h;
    adapt::applyTopology(h, topo(phys, tpc, eCores, l3));
    h.cpuVendor = adapt::CpuVendor::Intel; h.ramBytes = (uint64_t)(ramGb * 1073741824.0);
    h.systemStorage = st; h.windowsBuild = 22631; h.form = laptop ? adapt::FormFactor::Laptop : adapt::FormFactor::Desktop; h.batteryPresent = laptop;
    h.tel.cpuTemp = true; h.tel.gpuUtil = true; h.tel.gpuTemp = true; h.tel.diskLatency = true;
    return h;
}
}
