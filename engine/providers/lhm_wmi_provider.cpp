#include "providers/lhm_wmi_provider.h"
#include "core/logger.h"
#include "core/util.h"

#include <algorithm>
#include <cwctype>
#include <limits>

#ifdef _MSC_VER
#pragma comment(lib, "wbemuuid.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#endif

namespace quadrest {

LhmWmiProvider::LhmWmiProvider() {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    comOk_ = SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE;
    if (comOk_) CoInitializeSecurity(nullptr, -1, nullptr, nullptr, RPC_C_AUTHN_LEVEL_DEFAULT, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE, nullptr);
}

LhmWmiProvider::~LhmWmiProvider() {
    drop();
    if (comOk_) CoUninitialize();
}

void LhmWmiProvider::drop() {
    if (svc_) { svc_->Release(); svc_ = nullptr; }
    hwNames_.clear();
    gpus_.clear();
    attempt_ = 1; // retry in ~30 samples
}

bool LhmWmiProvider::connect() {
    if (!comOk_) return false;
    IWbemLocator* loc = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_IWbemLocator, reinterpret_cast<void**>(&loc))) || !loc) return false;
    const wchar_t* spaces[] = {L"ROOT\\LibreHardwareMonitor", L"ROOT\\OpenHardwareMonitor"};
    for (auto ns : spaces) {
        BSTR b = SysAllocString(ns);
        IWbemServices* s = nullptr;
        HRESULT hr = loc->ConnectServer(b, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &s);
        SysFreeString(b);
        if (SUCCEEDED(hr) && s) {
            CoSetProxyBlanket(s, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
            svc_ = s;
            logInfo(std::wstring(L"Connected to sensor WMI namespace ") + ns);
            break;
        }
    }
    loc->Release();
    return svc_ != nullptr;
}

namespace {
std::wstring lower(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t ch) { return (wchar_t)std::towlower(ch); });
    return s;
}
std::wstring bstrProp(IWbemClassObject* o, const wchar_t* n) {
    VARIANT v;
    VariantInit(&v);
    std::wstring r;
    if (SUCCEEDED(o->Get(n, 0, &v, nullptr, nullptr)) && v.vt == VT_BSTR && v.bstrVal) r = v.bstrVal;
    VariantClear(&v);
    return r;
}
// "/gpu-nvidia/0/temperature/0" -> "/gpu-nvidia/0"  (hardware part = first two path segments)
std::wstring hardwareOf(const std::wstring& sensorId) {
    size_t p = 0;
    for (int i = 0; i < 3; ++i) {
        p = sensorId.find(L'/', p == 0 ? 1 : p + 1);
        if (p == std::wstring::npos) return sensorId;
    }
    return sensorId.substr(0, p);
}
bool isGpuId(const std::wstring& idLower) { return idLower.find(L"gpu") != std::wstring::npos; }
unsigned vendorFromId(const std::wstring& idLower) {
    if (idLower.find(L"nvidia") != std::wstring::npos) return 0x10DE;
    if (idLower.find(L"intel") != std::wstring::npos) return 0x8086;
    if (idLower.find(L"amd") != std::wstring::npos || idLower.find(L"ati") != std::wstring::npos) return 0x1002;
    return 0;
}
struct Best { int score = 0; double v = 0; };
void keep(Best& b, int score, double v) {
    if (score > b.score || (score == b.score && v > b.v)) { b.score = score; b.v = v; }
}
struct GpuAcc { Best temp, load, power, clock; };
} // namespace

void LhmWmiProvider::loadHardwareNames() {
    if (!svc_ || !hwNames_.empty()) return;
    BSTR lang = SysAllocString(L"WQL");
    BSTR q = SysAllocString(L"SELECT Identifier, Name FROM Hardware");
    IEnumWbemClassObject* en = nullptr;
    HRESULT hr = svc_->ExecQuery(lang, q, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en);
    SysFreeString(lang);
    SysFreeString(q);
    if (FAILED(hr) || !en) return;
    for (;;) {
        IWbemClassObject* o = nullptr;
        ULONG n = 0;
        if (en->Next(2000, 1, &o, &n) != S_OK || n == 0) break;
        hwNames_[lower(bstrProp(o, L"Identifier"))] = bstrProp(o, L"Name");
        o->Release();
    }
    en->Release();
}

bool LhmWmiProvider::read(CpuTempReading& out) {
    out = CpuTempReading{};
    if (!svc_) {
        if ((attempt_++ % 30) != 0) return false;
        if (!connect()) return false;
    }
    BSTR lang = SysAllocString(L"WQL");
    BSTR q = SysAllocString(L"SELECT Name, Value, Identifier, SensorType FROM Sensor WHERE SensorType='Temperature' OR SensorType='Load' OR SensorType='Clock' OR SensorType='Power'");
    IEnumWbemClassObject* en = nullptr;
    HRESULT hr = svc_->ExecQuery(lang, q, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en);
    SysFreeString(lang);
    SysFreeString(q);
    if (FAILED(hr) || !en) { // monitor program closed -> namespace gone
        logInfo(L"Sensor WMI query failed; will retry later");
        drop();
        return false;
    }
    loadHardwareNames();
    int bestScore = 0;
    double bestVal = 0;
    std::wstring bestName;
    std::map<std::wstring, GpuAcc> acc;
    gpus_.clear();
    for (;;) {
        IWbemClassObject* o = nullptr;
        ULONG n = 0;
        hr = en->Next(2000, 1, &o, &n);
        if (hr != S_OK || n == 0) break;
        VARIANT vn, vv, vi;
        VariantInit(&vn); VariantInit(&vv); VariantInit(&vi);
        o->Get(L"Name", 0, &vn, nullptr, nullptr);
        o->Get(L"Value", 0, &vv, nullptr, nullptr);
        o->Get(L"Identifier", 0, &vi, nullptr, nullptr);
        std::wstring name = vn.vt == VT_BSTR && vn.bstrVal ? vn.bstrVal : L"";
        std::wstring id = vi.vt == VT_BSTR && vi.bstrVal ? vi.bstrVal : L"";
        std::wstring type = lower(bstrProp(o, L"SensorType"));
        name = lower(name);
        id = lower(id);
        double val = 0;
        bool haveVal = vv.vt != VT_NULL && vv.vt != VT_EMPTY && SUCCEEDED(VariantChangeType(&vv, &vv, 0, VT_R8));
        if (haveVal) val = vv.dblVal;
        if (haveVal && isGpuId(id)) {
            GpuAcc& g = acc[hardwareOf(id)];
            bool mem = name.find(L"memory") != std::wstring::npos;
            bool core = name.find(L"core") != std::wstring::npos;
            if (type == L"temperature" && val > 1.0 && val < 130.0 && name.find(L"hot spot") == std::wstring::npos && !mem)
                keep(g.temp, core ? 2 : 1, val);
            else if (type == L"load" && val >= 0.0 && val <= 100.0 && !mem && (core || name.find(L"3d") != std::wstring::npos))
                keep(g.load, core ? 2 : 1, val);
            else if (type == L"power" && val > 0.0 && val < 1500.0)
                keep(g.power, name.find(L"package") != std::wstring::npos ? 3 : core ? 2 : 1, val);
            else if (type == L"clock" && val > 1.0 && val < 6000.0 && !mem)
                keep(g.clock, core ? 2 : 1, val);
        }
        if (haveVal && type == L"temperature" && id.find(L"cpu") != std::wstring::npos && val > 1.0 && val < 125.0) {
            int score = name.find(L"package") != std::wstring::npos ? 4
                      : (name.find(L"tctl") != std::wstring::npos || name.find(L"tdie") != std::wstring::npos) ? 3
                      : name.find(L"max") != std::wstring::npos ? 2 : 1;
            if (score > bestScore || (score == bestScore && val > bestVal)) {
                bestScore = score; bestVal = val; bestName = vn.vt == VT_BSTR && vn.bstrVal ? vn.bstrVal : L"";
            }
        }
        VariantClear(&vn); VariantClear(&vv); VariantClear(&vi);
        o->Release();
    }
    en->Release();
    for (auto& [hw, g] : acc) {
        LhmGpu o;
        o.hwId = hw;
        auto nm = hwNames_.find(hw);
        o.name = nm != hwNames_.end() ? nm->second : L"";
        o.vendorId = vendorFromId(hw);
        o.r.name = o.name;
        if (g.temp.score)  { o.r.tempOk = true;  o.r.tempC = g.temp.v; }
        if (g.load.score)  { o.r.utilOk = true;  o.r.utilPct = g.load.v; }
        if (g.power.score) { o.r.powerOk = true; o.r.powerW = g.power.v; }
        if (g.clock.score) { o.r.clockOk = true; o.r.clockMhz = g.clock.v; }
        o.r.ok = o.r.tempOk || o.r.utilOk || o.r.powerOk || o.r.clockOk;
        if (o.r.ok) gpus_.push_back(std::move(o));
    }
    if (bestScore == 0) return false;
    out.ok = true;
    out.tempC = bestVal;
    out.sensor = bestName;
    return true;
}

} // namespace quadrest
