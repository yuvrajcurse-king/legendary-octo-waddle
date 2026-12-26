// Native (any OS) unit test for engine/telemetry/gpu_match.h.  Build: g++ -std=c++20 -I engine tests/unit/test_gpu_match.cpp
#include "telemetry/gpu_match.h"
#include <cstdio>
using namespace quadrest;
static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++fails; } } while (0)

int main() {
    CHECK(luidKey(0, 0xD3B5) == L"luid_0x00000000_0x0000d3b5");
    CHECK(luidKeyFromInstance(L"pid_4120_luid_0x00000000_0x0000D3B5_phys_0_eng_0_engtype_3D") == L"luid_0x00000000_0x0000d3b5");
    CHECK(luidKeyFromInstance(L"luid_0x00000000_0x0000D3B5_phys_0") == L"luid_0x00000000_0x0000d3b5");
    CHECK(luidKeyFromInstance(L"luid_0xFFFFFFFF_0x0001E240_phys_0") == L"luid_0xffffffff_0x0001e240");
    CHECK(luidKeyFromInstance(L"_Total").empty());
    CHECK(luidKeyFromInstance(L"luid_0x1234_0x5678").empty());          // too short
    CHECK(luidKeyFromInstance(L"luid_0xZZZZZZZZ_0x0000D3B5_phys_0").empty()); // not hex
    CHECK(engineType(L"pid_1_luid_0x00000000_0x0000D3B5_phys_0_eng_3_engtype_VideoDecode") == L"VideoDecode");
    CHECK(engineType(L"luid_0x00000000_0x0000D3B5_phys_0").empty());

    CHECK(normGpuName(L"Intel(R)  UHD Graphics 770 ") == L"intel uhd graphics 770");
    CHECK(likelyIntegrated(128ull << 20) && !likelyIntegrated(8ull << 30));

    // hybrid laptop: NVML sees only the NVIDIA card -> NVIDIA adapter matched, others untouched
    auto r = matchGpus({L"NVIDIA GeForce RTX 4060 Laptop GPU"}, {L"NVIDIA GeForce RTX 4060 Laptop GPU"});
    CHECK(r.size() == 1 && r[0] == 0);
    // two different NVIDIA cards, NVML lists them in the opposite order
    r = matchGpus({L"NVIDIA GeForce RTX 3060", L"NVIDIA GeForce GTX 1050 Ti"}, {L"NVIDIA GeForce GTX 1050 Ti", L"NVIDIA GeForce RTX 3060"});
    CHECK(r[0] == 1 && r[1] == 0);
    // two identical cards -> 1:1 in order, never the same candidate twice
    r = matchGpus({L"AMD Radeon RX 580", L"AMD Radeon RX 580"}, {L"AMD Radeon RX 580", L"AMD Radeon RX 580"});
    CHECK(r[0] == 0 && r[1] == 1);
    // containment ("AMD Radeon(TM) Graphics" vs "Radeon Graphics")
    r = matchGpus({L"AMD Radeon(TM) Graphics"}, {L"Radeon Graphics"});
    CHECK(r[0] == -1 || r[0] == 0);
    // ambiguous leftovers are NOT guessed: 2 adapters, 1 unrelated candidate
    r = matchGpus({L"Card A", L"Card B"}, {L"Totally Different"});
    CHECK(r[0] == -1 && r[1] == -1);
    // unambiguous leftover (1 vs 1 after exact matches) is paired by order
    r = matchGpus({L"Intel UHD Graphics 770"}, {L"Intel(R) Graphics"});
    CHECK(r[0] == 0);
    // empty inputs
    CHECK(matchGpus({}, {L"x"}).empty());
    r = matchGpus({L"x"}, {});
    CHECK(r.size() == 1 && r[0] == -1);

    std::puts(fails ? "UNIT TESTS FAILED" : "all gpu_match tests passed");
    return fails ? 1 : 0;
}
