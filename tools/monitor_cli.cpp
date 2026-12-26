#include "telemetry/monitor.h"
#include "core/util.h"
#include <chrono>
#include <iostream>
#include <thread>

int main() {
    quadrest::SystemMonitor mon;
    if (!mon.init()) { std::cerr << "init failed\n"; return 1; }
    mon.prime();
    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    auto s = mon.sample();
    std::cout << "CPU: " << s.cpuTotal << "% temp=" << (s.cpuTempOk ? std::to_string(s.cpuTempC) : std::string("N/A")) << "\n";
    std::cout << "RAM: " << s.ramLoadPct << "% used=" << ((s.ramTotal-s.ramAvail)/1024/1024) << "MB\n";
    std::cout << "Disk: " << (s.diskOk ? (std::to_string(s.diskActivePct) + "% r=" + std::to_string((uint64_t)s.diskReadBps) + "B/s w=" + std::to_string((uint64_t)s.diskWriteBps) + "B/s") : std::string("N/A")) << "\n";
    std::cout << "GPUs: " << s.gpus.size() << " primary=" << s.primaryGpu << "\n";
    for (auto& g : s.gpus) std::cout << "  - " << quadrest::toUtf8(g.name) << " util=" << (g.utilOk?std::to_string(g.utilPct):"N/A") << " temp=" << (g.tempOk?std::to_string(g.tempC):"N/A") << "\n";
    std::cout << "Top mem processes: " << mon.topMemory().size() << "\n";
    for (auto& p : mon.topMemory()) std::cout << "  - " << quadrest::toUtf8(p.name) << " " << (p.bytes/1024/1024) << "MB\n";
    return 0;
}
