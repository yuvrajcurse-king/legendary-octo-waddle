#if defined(__linux__)
#include "telemetry/monitor.h"
#include "core/logger.h"
#include "core/util.h"
#include "platform/linux_hardware.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <dirent.h>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <sys/statvfs.h>
#include <sys/sysinfo.h>
#include <unistd.h>

namespace quadrest {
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
double clampPct(double v) { return std::clamp(v, 0.0, 100.0); }

struct CpuTimes { uint64_t idle=0, total=0; std::vector<uint64_t> perIdle, perTotal; };
CpuTimes readCpuTimes() {
    CpuTimes t;
    std::ifstream f("/proc/stat");
    std::string line;
    while (std::getline(f, line)) {
        if (line.rfind("cpu", 0) != 0) continue;
        std::istringstream ss(line);
        std::string label; ss >> label;
        uint64_t user=0,nice=0,system=0,idle=0,iowait=0,irq=0,softirq=0,steal=0;
        ss >> user >> nice >> system >> idle >> iowait >> irq >> softirq >> steal;
        uint64_t total = user+nice+system+idle+iowait+irq+softirq+steal;
        uint64_t idl = idle + iowait;
        if (label == "cpu") { t.idle = idl; t.total = total; }
        else if (label.size() > 3 && std::isdigit((unsigned char)label[3])) {
            t.perIdle.push_back(idl); t.perTotal.push_back(total);
        }
    }
    return t;
}

struct MemInfo { uint64_t total=0, avail=0, free=0, buffers=0, cached=0, sReclaim=0, shmem=0, commitLimit=0, committed=0; };
MemInfo readMemInfo() {
    MemInfo m;
    std::istringstream in(readText("/proc/meminfo"));
    std::string k; uint64_t v=0; std::string unit;
    while (in >> k >> v) {
        unit.clear();
        // unit may be next token
        std::streampos pos = in.tellg();
        std::string maybe; if (in >> maybe) { if (maybe=="kB") unit="kB"; else { in.clear(); in.seekg(pos); } }
        if (unit=="kB") v *= 1024;
        if (k=="MemTotal:") m.total=v;
        else if (k=="MemAvailable:") m.avail=v;
        else if (k=="MemFree:") m.free=v;
        else if (k=="Buffers:") m.buffers=v;
        else if (k=="Cached:") m.cached=v;
        else if (k=="SReclaimable:") m.sReclaim=v;
        else if (k=="Shmem:") m.shmem=v;
        else if (k=="CommitLimit:") m.commitLimit=v;
        else if (k=="Committed_AS:") m.committed=v;
    }
    if (m.avail==0) m.avail = m.free + m.buffers + m.cached;
    return m;
}

struct DiskStats { uint64_t readSectors=0, writeSectors=0, ioMs=0, ioTicks=0; };
DiskStats readDiskStats() {
    DiskStats d;
    std::istringstream in(readText("/proc/diskstats"));
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream ss(line);
        unsigned maj=0,min=0; std::string name;
        uint64_t rd=0,rdm=0,rdsec=0,rdms=0,wr=0,wrm=0,wrsec=0,wrms=0,io=0,ioms=0,wms=0;
        ss >> maj>>min>>name>>rd>>rdm>>rdsec>>rdms>>wr>>wrm>>wrsec>>wrms>>io>>ioms>>wms;
        // whole disks only (skip partitions) - heuristic: no trailing digit for sdX, or nvmeXnY, or mmcblkN
        bool whole = false;
        if (name.rfind("nvme",0)==0) whole = (name.find('p') == std::string::npos);
        else if (name.rfind("mmcblk",0)==0) whole = (name.find('p') == std::string::npos);
        else if (name.rfind("sd",0)==0 || name.rfind("vd",0)==0 || name.rfind("hd",0)==0) whole = !name.empty() && !std::isdigit((unsigned char)name.back());
        if (!whole) continue;
        d.readSectors += rdsec; d.writeSectors += wrsec; d.ioMs += ioms; d.ioTicks += io;
    }
    return d;
}

double readCpuTempC() {
    // try hwmon/coretemp/k10temp first, then thermal_zone
    DIR* hw = opendir("/sys/class/hwmon");
    double best = -1;
    if (hw) {
        struct dirent* de;
        while ((de = readdir(hw)) != nullptr) {
            std::string name = de->d_name;
            if (name.rfind("hwmon",0)!=0) continue;
            std::string base = std::string("/sys/class/hwmon/") + name + "/";
            std::string n = lower(trim(readText(base+"name")));
            bool cpu = (n.find("coretemp")!=std::string::npos || n.find("k10temp")!=std::string::npos || n.find("zenpower")!=std::string::npos || n.find("cpu")!=std::string::npos || n.find("k8temp")!=std::string::npos);
            if (!cpu) continue;
            for (int i=1;i<=32;i++) {
                std::string inp = base+"temp"+std::to_string(i)+"_input";
                std::string v = trim(readText(inp));
                if (v.empty()) continue;
                double c = atof(v.c_str());
                if (c > 1000) c /= 1000.0; // millideg
                if (c > 1 && c < 130) { if (best < 0 || c > best) best = c; }
            }
            if (best > 0) { closedir(hw); return best; }
        }
        closedir(hw);
    }
    DIR* tz = opendir("/sys/class/thermal");
    if (tz) {
        struct dirent* de;
        while ((de = readdir(tz)) != nullptr) {
            std::string name = de->d_name;
            if (name.rfind("thermal_zone",0)!=0) continue;
            std::string base = std::string("/sys/class/thermal/") + name + "/";
            std::string type = lower(trim(readText(base+"type")));
            std::string v = trim(readText(base+"temp"));
            if (v.empty()) continue;
            double c = atof(v.c_str()); if (c>1000) c/=1000.0;
            if (c <= 1 || c > 130) continue;
            if (type.find("x86_pkg")!=std::string::npos || type.find("cpu")!=std::string::npos || type.find("soc")!=std::string::npos || type.find("tctl")!=std::string::npos) return c;
            if (best < 0) best = c;
        }
        closedir(tz);
    }
    return best;
}

double readCpuFreqMhz() {
    // average scaling_cur_freq across cpus
    double sum=0; int n=0;
    for (int i=0;i<512;i++) {
        std::string p = "/sys/devices/system/cpu/cpu"+std::to_string(i)+"/cpufreq/scaling_cur_freq";
        std::string v = trim(readText(p));
        if (v.empty()) { if (i>0) break; continue; }
        double khz = atof(v.c_str());
        if (khz > 0) { sum += khz/1000.0; ++n; }
    }
    if (n>0) return sum/n;
    // /proc/cpuinfo fallback
    std::istringstream in(readText("/proc/cpuinfo"));
    std::string line; double s2=0; int n2=0;
    while (std::getline(in,line)) {
        if (line.rfind("cpu MHz",0)==0 || line.rfind("cpu MHz\t",0)==0) {
            auto pos=line.find(':'); if (pos!=std::string::npos) { s2 += atof(trim(line.substr(pos+1)).c_str()); n2++; }
        }
    }
    return n2>0 ? s2/n2 : 0;
}

std::string osNameFromPlatform() {
    auto os = platform::detectOsInfo();
    std::string s = os.prettyName;
    if (!s.empty()) return s;
    return "Linux";
}

std::string formatUptime() { return ""; }

} // namespace

SystemMonitor::SystemMonitor() = default;
SystemMonitor::~SystemMonitor() = default;

void SystemMonitor::detectHardware() {
    const auto info = platform::detectLinuxSystemInfo();
    hw_.os = fromUtf8(info.os.prettyName.empty() ? std::string("Linux") : info.os.prettyName);
    hw_.cpuName = fromUtf8(info.cpuName);
    hw_.physicalCores = info.physicalCores;
    hw_.logicalCores = info.logicalCores;
    hw_.ramTotal = info.ramTotal;
    hw_.gpus.clear();
    for (const auto& g : info.gpus) {
        GpuAdapterInfo gi; gi.name = g.name; gi.vendor = g.vendor; gi.key = g.key; gi.vendorId = g.vendorId; gi.deviceId = g.deviceId; gi.dedicatedVram = g.dedicatedVram; gi.integratedLikely = g.integratedLikely;
        hw_.gpus.push_back(std::move(gi));
    }
    // pick primary
    primaryGpu_ = hw_.gpus.empty() ? -1 : 0;
    uint64_t bestV=0;
    for (size_t i=0;i<hw_.gpus.size();++i) if (!hw_.gpus[i].integratedLikely && hw_.gpus[i].dedicatedVram > bestV) { bestV=hw_.gpus[i].dedicatedVram; primaryGpu_=(int)i; }
    if (primaryGpu_>=0) vramTotal_ = hw_.gpus[(size_t)primaryGpu_].dedicatedVram;

    hw_.drives.clear();
    for (const auto& d : info.drives) {
        DriveInfo di; di.root = d.mount; di.kind = d.kind; di.total = d.total; di.freeBytes = d.freeBytes; hw_.drives.push_back(std::move(di));
    }
    linuxPrevCpu_ = 0; linuxPrevCpuIdle_ = 0; linuxPrevPerCore_.clear(); linuxPrevPerCoreIdle_.clear();
}

bool SystemMonitor::init() {
    detectHardware();
    logInfo(wfmt(L"Hardware: %ls | %ls | %uC/%uT | RAM %ls | GPUs: %u | Drives: %u", hw_.os.c_str(), hw_.cpuName.c_str(),
                 hw_.physicalCores, hw_.logicalCores, formatBytes((double)hw_.ramTotal).c_str(), (unsigned)hw_.gpus.size(), (unsigned)hw_.drives.size()));
    // try to find GPU sysfs util/temp nodes
    linuxGpuUtilPath_.clear(); linuxGpuTempPath_.clear();
    // AMDGPU: /sys/class/drm/cardX/device/gpu_busy_percent, hwmon temp
    DIR* drm = opendir("/sys/class/drm");
    if (drm) {
        struct dirent* de;
        while ((de = readdir(drm)) != nullptr) {
            std::string name = de->d_name;
            if (name.find("card")!=0 || name.find('-')!=std::string::npos) continue;
            std::string base = "/sys/class/drm/" + name + "/device/";
            std::string busy = base + "gpu_busy_percent";
            if (access(busy.c_str(), R_OK)==0 && linuxGpuUtilPath_.empty()) linuxGpuUtilPath_ = busy;
            // hwmon temp
            DIR* hd = opendir((base+"hwmon").c_str());
            if (hd) {
                struct dirent* he;
                while ((he=readdir(hd))!=nullptr) {
                    std::string hn=he->d_name; if (hn.rfind("hwmon",0)!=0) continue;
                    std::string t = base+"hwmon/"+hn+"/temp1_input";
                    if (access(t.c_str(),R_OK)==0 && linuxGpuTempPath_.empty()) linuxGpuTempPath_ = t;
                }
                closedir(hd);
            }
        }
        closedir(drm);
    }
    prime();
    return true;
}

void SystemMonitor::prime() {
    CpuTimes t = readCpuTimes();
    linuxPrevCpu_ = t.total; linuxPrevCpuIdle_ = t.idle;
    linuxPrevPerCore_ = t.perTotal; linuxPrevPerCoreIdle_ = t.perIdle;
    DiskStats d = readDiskStats();
    linuxPrevDiskReadSectors_ = d.readSectors; linuxPrevDiskWriteSectors_ = d.writeSectors; linuxPrevDiskIoMs_ = d.ioMs;
    linuxPrevSampleMs_ = 0;
    // mark primed via tick
    linuxPrimed_ = true;
}

void SystemMonitor::refreshTopMemory() {
    // read /proc/[pid]/status for VmRSS, pick top 6
    struct Proc { std::wstring name; uint64_t bytes=0; unsigned count=0; uint32_t pid=0; };
    std::map<std::string, Proc> agg;
    DIR* d = opendir("/proc");
    if (!d) return;
    struct dirent* de;
    while ((de = readdir(d)) != nullptr) {
        if (!std::isdigit((unsigned char)de->d_name[0])) continue;
        std::string pidStr = de->d_name;
        std::string status = readText(std::string("/proc/") + pidStr + "/status");
        if (status.empty()) continue;
        std::string name; uint64_t rssKb=0;
        std::istringstream in(status); std::string line;
        while (std::getline(in,line)) {
            if (line.rfind("Name:",0)==0) name = trim(line.substr(5));
            else if (line.rfind("VmRSS:",0)==0) { std::string v=line.substr(6); rssKb = strtoull(trim(v).c_str(), nullptr, 10); }
        }
        if (name.empty() || rssKb==0) continue;
        auto& p = agg[name]; p.name = fromUtf8(name); p.bytes += rssKb*1024; p.count++; p.pid = (uint32_t)atoi(pidStr.c_str());
    }
    closedir(d);
    std::vector<ProcMem> v;
    for (auto& kv : agg) { ProcMem pm; pm.name = kv.second.name; pm.bytes = kv.second.bytes; pm.count = kv.second.count; v.push_back(std::move(pm)); }
    std::sort(v.begin(), v.end(), [](auto& a, auto& b){ return a.bytes>b.bytes; });
    if (v.size()>6) v.resize(6);
    topMem_ = std::move(v);
}

Snapshot SystemMonitor::sample() {
    Snapshot s;
    // timestamp
    {
        auto now = std::chrono::system_clock::now();
        std::time_t tt = std::chrono::system_clock::to_time_t(now);
        std::tm tm{}; localtime_r(&tt, &tm);
        char b[32]; snprintf(b, sizeof b, "%04d-%02d-%02d %02d:%02d:%02d", tm.tm_year+1900, tm.tm_mon+1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
        s.timestamp = b;
    }
    uint64_t nowMs = (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    double dtSec = (linuxPrevSampleMs_>0 && nowMs>linuxPrevSampleMs_) ? (double)(nowMs-linuxPrevSampleMs_)/1000.0 : 0.0;

    CpuTimes t = readCpuTimes();
    if (linuxPrimed_ && t.total > linuxPrevCpu_ && t.total - linuxPrevCpu_ > 0) {
        uint64_t dt = t.total - linuxPrevCpu_;
        uint64_t di = (t.idle >= linuxPrevCpuIdle_) ? (t.idle - linuxPrevCpuIdle_) : 0;
        s.cpuTotal = clampPct(100.0 * (double)(dt - std::min(dt,di)) / (double)dt);
    }
    for (size_t i=0;i<t.perTotal.size();++i) {
        if (linuxPrimed_ && i < linuxPrevPerCore_.size() && t.perTotal[i] > linuxPrevPerCore_[i]) {
            uint64_t dt = t.perTotal[i] - linuxPrevPerCore_[i];
            uint64_t di = (t.perIdle[i] >= linuxPrevPerCoreIdle_[i]) ? (t.perIdle[i]-linuxPrevPerCoreIdle_[i]) : 0;
            s.perCore.push_back(clampPct(100.0*(double)(dt-std::min(dt,di))/(double)dt));
        } else {
            s.perCore.push_back(0);
        }
    }
    linuxPrevCpu_ = t.total; linuxPrevCpuIdle_ = t.idle; linuxPrevPerCore_ = t.perTotal; linuxPrevPerCoreIdle_ = t.perIdle;

    double mhz = readCpuFreqMhz();
    if (mhz > 0) { s.cpuClockOk = true; s.cpuMhz = mhz; }

    double tc = readCpuTempC();
    if (tc > 0) { s.cpuTempOk = true; s.cpuTempC = tc; s.cpuTempSrc = L"Linux thermal"; }

    MemInfo mi = readMemInfo();
    s.ramTotal = mi.total; s.ramAvail = mi.avail;
    s.ramLoadPct = mi.total ? clampPct(100.0 * (double)(mi.total - mi.avail) / (double)mi.total) : 0;
    s.commitUsed = mi.committed; s.commitLimit = mi.commitLimit;
    if (mi.commitLimit > 0) { s.pagefileOk = true; s.pagefilePct = clampPct(100.0 * (double)mi.committed / (double)mi.commitLimit); }

    DiskStats ds = readDiskStats();
    if (linuxPrimed_ && dtSec > 0) {
        uint64_t dr = (ds.readSectors >= linuxPrevDiskReadSectors_) ? (ds.readSectors - linuxPrevDiskReadSectors_) : 0;
        uint64_t dw = (ds.writeSectors >= linuxPrevDiskWriteSectors_) ? (ds.writeSectors - linuxPrevDiskWriteSectors_) : 0;
        uint64_t dio = (ds.ioMs >= linuxPrevDiskIoMs_) ? (ds.ioMs - linuxPrevDiskIoMs_) : 0;
        s.diskOk = true;
        s.diskReadBps = (double)dr * 512.0 / dtSec;
        s.diskWriteBps = (double)dw * 512.0 / dtSec;
        // rough activity/latency approximation
        s.diskActivePct = clampPct(100.0 * (double)dio / (dtSec * 1000.0));
        s.diskLatencyMs = (dr+dw) > 0 ? ((double)dio / std::max(1.0, (double)(dr+dw)/256.0)) : 0.0; // very rough
    }
    linuxPrevDiskReadSectors_ = ds.readSectors; linuxPrevDiskWriteSectors_ = ds.writeSectors; linuxPrevDiskIoMs_ = ds.ioMs; linuxPrevSampleMs_ = nowMs;

    // GPU: basic sysfs support
    s.gpus.clear();
    for (size_t i=0;i<hw_.gpus.size();++i) {
        GpuSample g; g.index=(unsigned)i; g.name=hw_.gpus[i].name; g.vendor=hw_.gpus[i].vendor; g.vendorId=hw_.gpus[i].vendorId; g.integratedLikely=hw_.gpus[i].integratedLikely; g.vramTotal=hw_.gpus[i].dedicatedVram;
        g.source = L"Linux sysfs";
        // Try generic paths (first match) - simple best-effort
        if (i==0 && !linuxGpuUtilPath_.empty()) { std::string v=trim(readText(linuxGpuUtilPath_)); if(!v.empty()){ g.utilOk=true; g.utilPct=clampPct(atof(v.c_str())); } }
        if (i==0 && !linuxGpuTempPath_.empty()) { std::string v=trim(readText(linuxGpuTempPath_)); if(!v.empty()){ double c=atof(v.c_str()); if(c>1000) c/=1000.0; if(c>1&&c<130){ g.tempOk=true; g.tempC=c; } } }
        s.gpus.push_back(std::move(g));
    }
    s.primaryGpu = primaryGpu_;
    if (primaryGpu_>=0 && (size_t)primaryGpu_ < s.gpus.size()) {
        const auto& p = s.gpus[(size_t)primaryGpu_]; s.gpuSrc=p.source; s.gpuLoadOk=p.utilOk; s.gpuLoadPct=p.utilPct; s.gpuTempOk=p.tempOk; s.gpuTempC=p.tempC; s.gpuVramOk=p.vramOk; s.gpuVramUsed=p.vramUsed; s.gpuSharedOk=p.sharedOk; s.gpuSharedUsed=p.sharedUsed;
    }

    if (tick_++ % 3 == 0) refreshTopMemory();
    linuxPrimed_ = true;
    return s;
}

} // namespace quadrest
#endif // __linux__
