#include "providers/nvml_provider.h"
#include "core/logger.h"
#include "core/util.h"

namespace quadrest {
namespace {

// Signatures from NVIDIA's public nvml.h. nvmlReturn_t == int, 0 == NVML_SUCCESS.
struct NvmlUtil { unsigned gpu, memory; };
struct NvmlMem { unsigned long long total, free, used; };
using FnInit = int (*)();
using FnShutdown = int (*)();
using FnCount = int (*)(unsigned*);
using FnHandle = int (*)(unsigned, void**);
using FnName = int (*)(void*, char*, unsigned);
using FnTemp = int (*)(void*, int, unsigned*);
using FnUtil = int (*)(void*, NvmlUtil*);
using FnMem = int (*)(void*, NvmlMem*);
using FnU32 = int (*)(void*, unsigned*);
using FnClock = int (*)(void*, int, unsigned*);

FnShutdown pShutdown;
FnTemp pTemp;
FnUtil pUtil;
FnMem pMem;
FnU32 pPower, pFan;
FnClock pClock;

template <class T> T sym(HMODULE h, const char* n) {
    return reinterpret_cast<T>(reinterpret_cast<void*>(GetProcAddress(h, n)));
}

} // namespace

NvmlProvider::~NvmlProvider() {
    if (inited_ && pShutdown) pShutdown();
    if (dll_) FreeLibrary(dll_);
}

bool NvmlProvider::init() {
    // Search System32 only first (avoids DLL planting), then the standard NVIDIA install folder by full path.
    dll_ = LoadLibraryExW(L"nvml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll_) {
        wchar_t pf[MAX_PATH];
        DWORD n = GetEnvironmentVariableW(L"ProgramFiles", pf, MAX_PATH);
        if (n > 0 && n < MAX_PATH) {
            std::wstring p = std::wstring(pf) + L"\\NVIDIA Corporation\\NVSMI\\nvml.dll";
            dll_ = LoadLibraryExW(p.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        }
    }
    if (!dll_) {
        logInfo(L"NVML not found (no NVIDIA driver) - NVIDIA provider disabled");
        return false;
    }
    auto init = sym<FnInit>(dll_, "nvmlInit_v2");
    auto count = sym<FnCount>(dll_, "nvmlDeviceGetCount_v2");
    auto handle = sym<FnHandle>(dll_, "nvmlDeviceGetHandleByIndex_v2");
    auto name = sym<FnName>(dll_, "nvmlDeviceGetName");
    pShutdown = sym<FnShutdown>(dll_, "nvmlShutdown");
    pTemp = sym<FnTemp>(dll_, "nvmlDeviceGetTemperature");
    pUtil = sym<FnUtil>(dll_, "nvmlDeviceGetUtilizationRates");
    pMem = sym<FnMem>(dll_, "nvmlDeviceGetMemoryInfo");
    pPower = sym<FnU32>(dll_, "nvmlDeviceGetPowerUsage");
    pFan = sym<FnU32>(dll_, "nvmlDeviceGetFanSpeed");
    pClock = sym<FnClock>(dll_, "nvmlDeviceGetClockInfo");
    if (!init || !count || !handle || !name) {
        logWarn(L"NVML loaded but core functions missing");
        return false;
    }
    if (init() != 0) {
        logWarn(L"nvmlInit_v2 failed");
        return false;
    }
    inited_ = true;
    unsigned n = 0;
    if (count(&n) != 0 || n == 0) {
        logInfo(L"NVML initialised but reports no devices");
        return false;
    }
    for (unsigned i = 0; i < n && i < 32; ++i) {
        void* d = nullptr;
        if (handle(i, &d) != 0 || !d) continue;
        char nb[128] = {};
        std::wstring nm = L"NVIDIA GPU";
        if (name(d, nb, sizeof nb) == 0) {
            wchar_t wb[128] = {};
            MultiByteToWideChar(CP_UTF8, 0, nb, -1, wb, 127);
            nm = wb;
        }
        devs_.push_back(d);
        names_.push_back(nm);
        logInfo(L"NVML device " + std::to_wstring(devs_.size() - 1) + L": " + nm);
    }
    return !devs_.empty();
}

bool NvmlProvider::readDevice(size_t index, GpuReading& o) {
    o = GpuReading{};
    if (!inited_ || index >= devs_.size()) return false;
    void* dev = devs_[index];
    o.name = names_[index];
    unsigned v = 0;
    if (pTemp && pTemp(dev, 0 /*NVML_TEMPERATURE_GPU*/, &v) == 0) { o.tempOk = true; o.tempC = v; }
    NvmlUtil u{};
    if (pUtil && pUtil(dev, &u) == 0) { o.utilOk = true; o.utilPct = u.gpu; }
    NvmlMem m{};
    if (pMem && pMem(dev, &m) == 0) { o.memOk = true; o.memUsed = m.used; o.memTotal = m.total; }
    if (pPower && pPower(dev, &v) == 0) { o.powerOk = true; o.powerW = v / 1000.0; } // milliwatts
    if (pClock && pClock(dev, 0 /*NVML_CLOCK_GRAPHICS*/, &v) == 0) { o.clockOk = true; o.clockMhz = v; }
    if (pFan && pFan(dev, &v) == 0) { o.fanOk = true; o.fanPct = v; }
    o.ok = o.utilOk || o.tempOk || o.memOk;
    return o.ok;
}

} // namespace quadrest
