#include "providers/amd_adl_provider.h"
#include "core/logger.h"
#include "core/util.h"

#include <cstring>
#include <set>
#include <vector>

namespace quadrest {
namespace {

// ADL's AdapterInfo (sizeof == 1572), field order from AMD's public adl_structures.h.
struct AdlAdapterInfo {
    int iSize, iAdapterIndex;
    char strUDID[256];
    int iBusNumber, iDeviceNumber, iFunctionNumber, iVendorID;
    char strAdapterName[256];
    char strDisplayName[256];
    int iPresent, iExist;
    char strDriverPath[256];
    char strDriverPathExt[256];
    char strPNPString[256];
    int iOSDisplayIndex;
};
static_assert(sizeof(AdlAdapterInfo) == 1572, "AdapterInfo layout");

constexpr int ADL_OK = 0;
constexpr int AMD_VENDOR = 1002; // iVendorID is reported in decimal (0x1002)... compared below as either form
constexpr int AMD_VENDOR_HEX = 0x1002;

using FnAlloc = void* (WINAPI*)(int);
using FnCreate = int (*)(FnAlloc, int);
using FnCreate2 = int (*)(FnAlloc, int, void**);
using FnDestroy = int (*)();
using FnDestroy2 = int (*)(void*);
using FnNum = int (*)(int*);
using FnInfo = int (*)(AdlAdapterInfo*, int);
using FnOd5 = int (*)(int, int, void*);          // (adapter, controller, out)
using FnOd5Act = int (*)(int, void*);            // (adapter, out)
using FnOdN = int (*)(void*, int, void*);        // ADL2 (ctx, adapter, out)
using FnOdNTemp = int (*)(void*, int, int, int*);// ADL2 (ctx, adapter, type, out)

FnDestroy pDestroy;
FnDestroy2 pDestroy2;
FnOd5 pTemp5, pFan5;
FnOd5Act pAct5;
FnOdN pPerfN;
FnOdNTemp pTempN;

void* WINAPI adlAlloc(int size) { return size > 0 ? malloc((size_t)size) : nullptr; }

template <class T> T sym(HMODULE h, const char* n) {
    return reinterpret_cast<T>(reinterpret_cast<void*>(GetProcAddress(h, n)));
}

struct Buf { alignas(8) int v[128]; Buf() { memset(v, 0, sizeof v); } };

double plausibleTemp(int raw) {
    double t = raw > 1000 ? raw / 1000.0 : (double)raw; // ADL reports millidegrees on most paths
    return (t > 1.0 && t < 150.0) ? t : -1.0;
}

} // namespace

AmdAdlProvider::~AmdAdlProvider() {
    if (inited_) {
        if (ctx_ && pDestroy2) pDestroy2(ctx_);
        if (pDestroy) pDestroy();
    }
    if (dll_) FreeLibrary(dll_);
}

bool AmdAdlProvider::init() {
    dll_ = LoadLibraryExW(L"atiadlxx.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll_) dll_ = LoadLibraryExW(L"atiadlxy.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll_) {
        logInfo(L"ADL not found (no AMD driver) - AMD provider disabled");
        return false;
    }
    auto create = sym<FnCreate>(dll_, "ADL_Main_Control_Create");
    auto create2 = sym<FnCreate2>(dll_, "ADL2_Main_Control_Create");
    auto num = sym<FnNum>(dll_, "ADL_Adapter_NumberOfAdapters_Get");
    auto info = sym<FnInfo>(dll_, "ADL_Adapter_AdapterInfo_Get");
    pDestroy = sym<FnDestroy>(dll_, "ADL_Main_Control_Destroy");
    pDestroy2 = sym<FnDestroy2>(dll_, "ADL2_Main_Control_Destroy");
    pTemp5 = sym<FnOd5>(dll_, "ADL_Overdrive5_Temperature_Get");
    pFan5 = sym<FnOd5>(dll_, "ADL_Overdrive5_FanSpeed_Get");
    pAct5 = sym<FnOd5Act>(dll_, "ADL_Overdrive5_CurrentActivity_Get");
    pPerfN = sym<FnOdN>(dll_, "ADL2_OverdriveN_PerformanceStatus_Get");
    pTempN = sym<FnOdNTemp>(dll_, "ADL2_OverdriveN_Temperature_Get");
    if (!create || !num || !info) {
        logWarn(L"ADL loaded but core functions missing");
        return false;
    }
    if (create(adlAlloc, 1) != ADL_OK) {
        logWarn(L"ADL_Main_Control_Create failed");
        return false;
    }
    inited_ = true;
    if (create2) create2(adlAlloc, 1, &ctx_); // optional; ctx_ stays null on failure

    int n = 0;
    if (num(&n) != ADL_OK || n <= 0 || n > 64) {
        logInfo(L"ADL reports no usable adapters");
        return false;
    }
    std::vector<AdlAdapterInfo> list((size_t)n);
    memset(list.data(), 0, list.size() * sizeof(AdlAdapterInfo));
    if (info(list.data(), (int)(list.size() * sizeof(AdlAdapterInfo))) != ADL_OK) {
        logWarn(L"ADL_Adapter_AdapterInfo_Get failed");
        return false;
    }
    // Collect every present AMD adapter once (ADL lists one entry per attached display on the same adapter).
    std::set<int> seenBus;
    for (auto& a : list) {
        if (!a.iPresent || (a.iVendorID != AMD_VENDOR && a.iVendorID != AMD_VENDOR_HEX)) continue;
        if (!seenBus.insert(a.iBusNumber).second) continue;
        wchar_t wb[256] = {};
        MultiByteToWideChar(CP_ACP, 0, a.strAdapterName, -1, wb, 255);
        adlIdx_.push_back(a.iAdapterIndex);
        names_.push_back(wb);
        logInfo(L"ADL adapter " + std::to_wstring(a.iAdapterIndex) + L" (bus " + std::to_wstring(a.iBusNumber) + L"): " + wb);
    }
    if (adlIdx_.empty()) logInfo(L"ADL present but lists no AMD adapters");
    return !adlIdx_.empty();
}

bool AmdAdlProvider::readAdapter(int idx, GpuReading& o) {
    o = GpuReading{};
    // --- Overdrive5 (older cards) ---
    if (pTemp5) {
        Buf b;
        b.v[0] = 8; // ADLTemperature.iSize
        if (pTemp5(idx, 0, b.v) == ADL_OK) {
            double t = plausibleTemp(b.v[1]);
            if (t > 0) { o.tempOk = true; o.tempC = t; }
        }
    }
    if (pAct5) {
        Buf b;
        b.v[0] = 40; // ADLPMActivity.iSize
        if (pAct5(idx, b.v) == ADL_OK) {
            double clk = b.v[1] / 100.0; // 10 kHz units -> MHz
            int act = b.v[4];
            if (act >= 0 && act <= 100 && clk > 0 && clk < 6000) {
                o.utilOk = true; o.utilPct = act;
                o.clockOk = true; o.clockMhz = clk;
            }
        }
    }
    if (pFan5) {
        Buf b;
        b.v[0] = 16;  // ADLFanSpeedValue.iSize
        b.v[1] = 1;   // ADL_DL_FANCTRL_SPEED_TYPE_PERCENT
        if (pFan5(idx, 0, b.v) == ADL_OK && b.v[2] >= 0 && b.v[2] <= 100) { o.fanOk = true; o.fanPct = b.v[2]; }
    }
    // --- OverdriveN (newer cards), only for what Overdrive5 did not give ---
    if (ctx_ && pPerfN && !o.utilOk) {
        Buf b;
        if (pPerfN(ctx_, idx, b.v) == ADL_OK) {
            int act = b.v[6];
            double clk = b.v[0] / 100.0;
            if (act >= 0 && act <= 100) { o.utilOk = true; o.utilPct = act; }
            if (clk > 0 && clk < 6000) { o.clockOk = true; o.clockMhz = clk; }
        }
    }
    if (ctx_ && pTempN && !o.tempOk) {
        int raw = 0;
        if (pTempN(ctx_, idx, 1 /* edge/core */, &raw) == ADL_OK) {
            double t = plausibleTemp(raw);
            if (t > 0) { o.tempOk = true; o.tempC = t; }
        }
    }
    o.ok = o.utilOk || o.tempOk;
    return o.ok;
}

bool AmdAdlProvider::readDevice(size_t index, GpuReading& out) {
    out = GpuReading{};
    if (!inited_ || index >= adlIdx_.size()) return false;
    bool ok = readAdapter(adlIdx_[index], out);
    out.name = names_[index];
    return ok;
}

} // namespace quadrest
