#include "platform/linux_hardware.h"

#include "core/util.h"
#include "platform/os_info.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <dirent.h>
#include <fstream>
#include <sstream>
#include <sys/statvfs.h>
#include <sys/sysinfo.h>
#include <sys/utsname.h>
#include <unistd.h>

namespace quadrest::platform {
namespace {

std::string readText(const std::string& path) {
    std::ifstream f(path);
    if (!f) return {};
    std::ostringstream ss; ss << f.rdbuf();
    return ss.str();
}
std::string trim(std::string s) {
    while (!s.empty() && (unsigned char)s.front() <= ' ') s.erase(s.begin());
    while (!s.empty() && (unsigned char)s.back() <= ' ') s.pop_back();
    return s;
}
std::string lower(std::string s) { for (auto& c : s) c = (char)std::tolower((unsigned char)c); return s; }
bool exists(const std::string& p) { std::ifstream f(p); return (bool)f; }

std::string cpuModel() {
    std::istringstream in(readText("/proc/cpuinfo"));
    std::string line;
    std::string model, modelName, hardware;
    while (std::getline(in, line)) {
        auto pos = line.find(':');
        if (pos == std::string::npos) continue;
        std::string k = trim(line.substr(0, pos));
        std::string v = trim(line.substr(pos + 1));
        std::string kl = lower(k);
        if (kl == "model name" && modelName.empty()) modelName = v;
        else if ((kl == "model" || kl == "hardware") && model.empty()) model = v;
        else if (kl == "hardware" && hardware.empty()) hardware = v;
    }
    if (!modelName.empty()) return modelName;
    if (!hardware.empty()) return hardware;
    if (!model.empty()) return model;
    // lscpu fallback
    FILE* p = popen("lscpu 2>/dev/null | grep -i 'Model name' | head -1", "r");
    if (p) { char buf[512] = {}; if (fgets(buf, sizeof(buf), p)) { pclose(p); std::string s(buf); auto c = s.find(':'); return trim(c==std::string::npos?s:s.substr(c+1)); } pclose(p); }
    return "Unknown CPU";
}

unsigned countLogical() {
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n > 0 ? (unsigned)n : 0;
}

unsigned countPhysical() {
    // Try /sys/devices/system/cpu/cpu*/topology/core_cpus_list
    std::string seen;
    unsigned count = 0;
    for (unsigned i = 0; i < 1024; ++i) {
        std::string base = "/sys/devices/system/cpu/cpu" + std::to_string(i) + "/topology/";
        std::string pkg = trim(readText(base + "physical_package_id"));
        std::string core = trim(readText(base + "core_id"));
        if (pkg.empty() && core.empty()) {
            if (i > 0) break;
            continue;
        }
        std::string key = pkg + ":" + core + ",";
        if (seen.find(key) == std::string::npos) { seen += key; ++count; }
    }
    if (count > 0) return count;
    // fallback: lscpu
    FILE* p = popen("lscpu 2>/dev/null | awk -F: '/^Core\\(s\\) per socket/{c=$2} /^Socket\\(s\\)/{s=$2} END{gsub(/ /,\"\",c); gsub(/ /,\"\",s); if(c*s>0) print c*s}'", "r");
    if (p) { char buf[64] = {}; if (fgets(buf, sizeof(buf), p)) { unsigned v = (unsigned)atoi(buf); pclose(p); if (v>0) return v; } pclose(p); }
    return countLogical();
}

uint64_t memTotal() {
    struct sysinfo si{};
    if (sysinfo(&si) == 0) return (uint64_t)si.totalram * (uint64_t)si.mem_unit;
    // /proc/meminfo fallback
    std::istringstream in(readText("/proc/meminfo"));
    std::string k, unit; uint64_t v=0;
    while (in >> k >> v >> unit) { if (k == "MemTotal:") { if (unit=="kB") v*=1024; return v; } }
    return 0;
}

std::string detectStorageKind(const std::string& dev) {
    // dev like sda, nvme0n1
    std::string name = dev;
    // strip partition number
    while (!name.empty() && std::isdigit((unsigned char)name.back())) name.pop_back();
    if (name.size() > 1 && name.back() == 'p' && name.find("nvme") != std::string::npos) name.pop_back();
    std::string rot = trim(readText("/sys/block/" + name + "/queue/rotational"));
    if (name.find("nvme") != std::string::npos) return "NVMe SSD";
    if (rot == "0") return "SSD";
    if (rot == "1") return "HDD";
    // mmc
    if (name.find("mmc") != std::string::npos) return "eMMC/SD";
    return "Unknown";
}

std::string rootSourceDevice() {
    // find mount source for /
    std::istringstream in(readText("/proc/self/mountinfo"));
    std::string line, best;
    while (std::getline(in, line)) {
        // find " - "
        auto sep = line.find(" - ");
        if (sep == std::string::npos) continue;
        std::string left = line.substr(0, sep);
        std::string right = line.substr(sep + 3);
        // left has mountpoint as 5th field
        std::istringstream ls(left);
        std::string a,b,c,d,mp; ls >> a>>b>>c>>d>>mp;
        if (mp != "/") continue;
        std::istringstream rs(right);
        std::string fs, src; rs >> fs >> src;
        // src like /dev/nvme0n1p2
        if (src.rfind("/dev/", 0) == 0) return src.substr(5);
    }
    return {};
}

} // namespace

LinuxSystemInfo detectLinuxSystemInfo() {
    LinuxSystemInfo out;
    out.os = detectOsInfo();
    out.cpuName = cpuModel();
    out.logicalCores = countLogical();
    out.physicalCores = countPhysical();
    if (out.physicalCores == 0) out.physicalCores = out.logicalCores;
    out.ramTotal = memTotal();

    // uptime
    struct sysinfo si{};
    if (sysinfo(&si) == 0) out.uptimeSeconds = (uint64_t)si.uptime;

    // drives
    // gather mountpoints from /proc/mounts
    std::ifstream mounts("/proc/mounts");
    std::string dev, mp, fs;
    while (mounts >> dev >> mp >> fs) {
        if (dev.rfind("/dev/", 0) != 0) continue;
        if (mp.find("/snap") == 0 || mp.find("/boot/efi") == 0) continue;
        struct statvfs v{};
        if (statvfs(mp.c_str(), &v) != 0) continue;
        uint64_t total = (uint64_t)v.f_blocks * (uint64_t)v.f_frsize;
        uint64_t freeB = (uint64_t)v.f_bavail * (uint64_t)v.f_frsize;
        if (total == 0) continue;
        LinuxDriveInfo d;
        d.mount = fromUtf8(mp);
        d.device = fromUtf8(dev);
        d.fsType = fromUtf8(fs);
        d.total = total;
        d.freeBytes = freeB;
        std::string devName = dev.substr(5);
        // map partition to base device
        std::string base = devName;
        while (!base.empty() && std::isdigit((unsigned char)base.back())) base.pop_back();
        if (base.size() > 1 && base.back() == 'p' && base.find("nvme") != std::string::npos) base.pop_back();
        d.kind = fromUtf8(detectStorageKind(base));
        // dedupe by device
        bool dup=false; for (auto& e: out.drives) if (e.device == d.device) { dup=true; break; }
        if (!dup) out.drives.push_back(std::move(d));
    }

    // GPUs from /sys/class/drm
    DIR* drm = opendir("/sys/class/drm");
    if (drm) {
        struct dirent* de;
        while ((de = readdir(drm)) != nullptr) {
            std::string name = de->d_name;
            if (name.find("card") != 0) continue;
            if (name.find('-') != std::string::npos) continue; // skip connectors
            std::string base = "/sys/class/drm/" + name + "/device/";
            std::string vendor = trim(readText(base + "vendor"));
            std::string device = trim(readText(base + "device"));
            if (vendor.empty()) continue;
            LinuxGpuInfo g;
            g.vendorId = (uint32_t)strtoul(vendor.c_str(), nullptr, 16);
            g.deviceId = (uint32_t)strtoul(device.c_str(), nullptr, 16);
            if (g.vendorId == 0x10DE) g.vendor = L"NVIDIA";
            else if (g.vendorId == 0x1002 || g.vendorId == 0x1022) g.vendor = L"AMD";
            else if (g.vendorId == 0x8086) g.vendor = L"Intel";
            else g.vendor = L"Unknown";
            // name
            std::string label = trim(readText(base + "label"));
            std::string product = trim(readText(base + "product_name"));
            std::string uevent = readText(base + "uevent");
            std::string driver;
            {
                std::istringstream us(uevent);
                std::string l; while (std::getline(us,l)){ if(l.rfind("DRIVER=",0)==0) driver=l.substr(7); }
            }
            if (!product.empty()) g.name = fromUtf8(product);
            else if (!label.empty()) g.name = fromUtf8(label);
            else {
                // try lspci
                g.name = fromUtf8(g.vendor == L"NVIDIA" ? "NVIDIA GPU" : g.vendor == L"AMD" ? "AMD GPU" : g.vendor == L"Intel" ? "Intel GPU" : "GPU");
            }
            // vram
            std::string vram = trim(readText(base + "mem_info_vram_total"));
            if (!vram.empty()) g.dedicatedVram = strtoull(vram.c_str(), nullptr, 10);
            // integrated heuristic
            g.integratedLikely = (g.vendorId == 0x8086) || (g.dedicatedVram > 0 && g.dedicatedVram <= 512ull*1024*1024);
            if (g.dedicatedVram == 0 && g.vendorId == 0x8086) g.integratedLikely = true;
            // Try to enrich name via lspci if generic
            if (g.name == L"NVIDIA GPU" || g.name == L"AMD GPU" || g.name == L"Intel GPU" || g.name == L"GPU") {
                char cmd[256]; snprintf(cmd, sizeof(cmd), "lspci -d %x:%x 2>/dev/null | head -1 | sed 's/.*: //'", g.vendorId, g.deviceId);
                FILE* pp = popen(cmd, "r");
                if (pp) { char buf[512] = {}; if (fgets(buf, sizeof(buf), pp)) { std::string nm = trim(buf); if (!nm.empty()) g.name = fromUtf8(nm); } pclose(pp); }
            }
            g.key = fromUtf8(name);
            out.gpus.push_back(std::move(g));
        }
        closedir(drm);
    }

    return out;
}

} // namespace quadrest::platform
