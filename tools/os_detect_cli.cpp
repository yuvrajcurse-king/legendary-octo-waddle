#include "platform/os_info.h"
#include "platform/linux_hardware.h"
#include "core/util.h"
#include <iostream>

int main() {
    auto os = quadrest::platform::detectOsInfo();
    std::cout << "OS Name: " << os.displayName() << "\n";
    std::cout << "Distro/Edition: " << (os.edition.empty() ? os.distroName : os.edition) << "\n";
    std::cout << "Version: " << os.displayVersion() << "\n";
    std::cout << "Build: " << (os.buildNumber.empty() ? std::string("Not available") : os.buildNumber) << "\n";
    std::cout << "Kernel: " << os.kernelVersion << "\n";
    std::cout << "Arch: " << os.arch << "\n";
    std::cout << "Hostname: " << (os.hostname.empty() ? std::string("Not available") : os.hostname) << "\n";
    std::cout << "Logo Key: " << os.logoKey << "\n";
    std::cout << "Pretty: " << os.prettyName << "\n";
#if defined(__linux__)
    auto sys = quadrest::platform::detectLinuxSystemInfo();
    std::cout << "CPU: " << sys.cpuName << "\n";
    std::cout << "Cores: " << sys.physicalCores << " physical / " << sys.logicalCores << " logical\n";
    std::cout << "RAM: " << (sys.ramTotal / (1024*1024)) << " MB\n";
    std::cout << "GPUs: " << sys.gpus.size() << "\n";
    for (auto& g : sys.gpus) std::cout << "  - " << quadrest::toUtf8(g.name) << " (" << quadrest::toUtf8(g.vendor) << ")\n";
    std::cout << "Drives: " << sys.drives.size() << "\n";
    for (auto& d : sys.drives) std::cout << "  - " << quadrest::toUtf8(d.mount) << " " << quadrest::toUtf8(d.kind) << " total=" << d.total << " free=" << d.freeBytes << "\n";
#endif
    return 0;
}
