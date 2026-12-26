#pragma once
// QUADREST - provider interfaces. Each vendor/OS source implements these; the monitor never assumes a provider exists.
#include <cstdint>
#include <string>
#include <vector>

namespace quadrest {

struct GpuReading {
    bool ok = false;
    std::wstring name;
    bool utilOk = false;  double utilPct = 0;
    bool tempOk = false;  double tempC = 0;
    bool memOk = false;   uint64_t memUsed = 0, memTotal = 0;
    bool powerOk = false; double powerW = 0;
    bool clockOk = false; double clockMhz = 0;
    bool fanOk = false;   double fanPct = 0;
};

struct CpuTempReading {
    bool ok = false;
    double tempC = 0;
    std::wstring sensor;
};

// A vendor GPU source that can see SEVERAL devices (multi-GPU desktops, hybrid laptops). The monitor asks for the
// device names, pairs them with the DXGI adapters (see telemetry/gpu_match.h) and then reads each device separately.
class IGpuProvider {
public:
    virtual ~IGpuProvider() = default;
    virtual const wchar_t* id() const = 0;
    virtual unsigned vendorId() const = 0;                    // PCI vendor id this provider serves (0x10DE, 0x1002, ...)
    virtual bool init() = 0;                                  // false = hardware/driver not present (not an error)
    virtual std::vector<std::wstring> deviceNames() const = 0;
    virtual bool readDevice(size_t index, GpuReading& out) = 0;
};

class ICpuTempProvider {
public:
    virtual ~ICpuTempProvider() = default;
    virtual const wchar_t* id() const = 0;
    virtual bool read(CpuTempReading& out) = 0;
    virtual bool connected() const = 0;
};

} // namespace quadrest
