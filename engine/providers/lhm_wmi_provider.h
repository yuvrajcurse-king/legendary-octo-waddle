#pragma once
// Optional CPU temperature source: LibreHardwareMonitor / OpenHardwareMonitor publish their sensors over WMI
// (namespace ROOT\LibreHardwareMonitor) while they are running. QUADREST only READS those values; it ships no
// kernel driver and touches no hardware registers itself.
#include "providers/provider.h"
#include <windows.h>
#include <wbemidl.h>
#include <map>
#include <vector>

namespace quadrest {

// GPU sensors published by LibreHardwareMonitor for ONE graphics device (any vendor incl. Intel iGPU/Arc).
struct LhmGpu {
    std::wstring hwId, name;      // e.g. "/gpu-intel/0", "Intel(R) UHD Graphics 770"
    unsigned vendorId = 0;        // 0x10DE / 0x1002 / 0x8086 guessed from the identifier, 0 = unknown
    GpuReading r;
};

class LhmWmiProvider : public ICpuTempProvider {
public:
    LhmWmiProvider();
    ~LhmWmiProvider() override;
    const wchar_t* id() const override { return L"LibreHardwareMonitor"; }
    bool read(CpuTempReading& out) override;
    bool connected() const override { return svc_ != nullptr; }
    // GPU sensors seen by the most recent read() (one WMI query serves both CPU and GPU). Best effort: identifier and
    // sensor naming follows LibreHardwareMonitor's convention and is NOT yet verified on real Intel/AMD hardware.
    const std::vector<LhmGpu>& gpus() const { return gpus_; }

private:
    bool connect();
    void drop();
    void loadHardwareNames();
    IWbemServices* svc_ = nullptr;
    std::map<std::wstring, std::wstring> hwNames_;
    std::vector<LhmGpu> gpus_;
    bool comOk_ = false;
    unsigned attempt_ = 0;
};

} // namespace quadrest
