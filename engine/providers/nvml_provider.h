#pragma once
// NVIDIA GPU telemetry through NVML (nvml.dll ships with the NVIDIA driver; loaded dynamically, no SDK needed).
// Read-only: only query functions are used. No clocks, voltage or fan control. Every NVIDIA device is exposed.
#include "providers/provider.h"
#include <windows.h>

namespace quadrest {

class NvmlProvider : public IGpuProvider {
public:
    ~NvmlProvider() override;
    const wchar_t* id() const override { return L"NVIDIA NVML"; }
    unsigned vendorId() const override { return 0x10DE; }
    bool init() override;
    std::vector<std::wstring> deviceNames() const override { return names_; }
    bool readDevice(size_t index, GpuReading& out) override;

private:
    HMODULE dll_ = nullptr;
    std::vector<void*> devs_;
    std::vector<std::wstring> names_;
    bool inited_ = false;
};

} // namespace quadrest
