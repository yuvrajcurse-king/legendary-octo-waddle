#pragma once
// AMD Radeon telemetry through ADL (atiadlxx.dll, shipped with the Radeon driver; loaded dynamically, no SDK headers).
// READ-ONLY: only *_Get query functions are called. Nothing is ever set (no clocks, fan, voltage).
// Every AMD adapter (discrete AND APU graphics) is exposed; the monitor pairs them with DXGI adapters by name.
//
// STATUS: written against the public ADL struct layouts but NOT yet verified on real Radeon hardware.
//  - Overdrive5 path: older GCN-era cards.   - OverdriveN path: newer cards (best effort).
// Output buffers are deliberately oversized and zero-initialised so a layout mismatch can never overflow memory;
// every value is range-checked and silently dropped (reported as N/A) if implausible.
#include "providers/provider.h"
#include <windows.h>

namespace quadrest {

class AmdAdlProvider : public IGpuProvider {
public:
    ~AmdAdlProvider() override;
    const wchar_t* id() const override { return L"AMD ADL"; }
    unsigned vendorId() const override { return 0x1002; }
    bool init() override;
    std::vector<std::wstring> deviceNames() const override { return names_; }
    bool readDevice(size_t index, GpuReading& out) override;

private:
    bool readAdapter(int adlIndex, GpuReading& out);
    HMODULE dll_ = nullptr;
    void* ctx_ = nullptr; // ADL2 context (may stay null)
    std::vector<int> adlIdx_;
    std::vector<std::wstring> names_;
    bool inited_ = false;
};

} // namespace quadrest
