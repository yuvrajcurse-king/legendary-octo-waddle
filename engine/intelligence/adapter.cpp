#include "intelligence/adapter.h"
#include "core/util.h"

namespace quadrest {

void TelemetryAdapter::refreshDrives() {
    const ULONGLONG now = GetTickCount64();
    if (lastDriveMs_ != 0 && now - lastDriveMs_ < 30000) return;   // free space changes slowly: poll every 30 s
    lastDriveMs_ = now;
    driveOk_ = false;
    double worstPct = 101;
    uint64_t worstBytes = 0;
    for (const auto& d : hw_.drives) {
        ULARGE_INTEGER freeB{}, totalB{}, totalFree{};
        if (!GetDiskFreeSpaceExW(d.root.c_str(), &freeB, &totalB, &totalFree) || totalB.QuadPart == 0) continue;
        double pct = 100.0 * (double)freeB.QuadPart / (double)totalB.QuadPart;
        if (pct < worstPct) { worstPct = pct; worstBytes = freeB.QuadPart; }
        driveOk_ = true;
    }
    if (driveOk_) { minFreePct_ = worstPct; minFreeBytes_ = worstBytes; }
}

intel::TelemetryPoint TelemetryAdapter::convert(const Snapshot& s) {
    refreshDrives();
    intel::TelemetryPoint p;
    p.t = (double)GetTickCount64() / 1000.0;
    p.cpuTotal = s.cpuTotal;
    p.perCore = s.perCore;
    p.cpuTempOk = s.cpuTempOk; p.cpuTempC = s.cpuTempC;
    p.cpuClockOk = s.cpuClockOk; p.cpuMhz = s.cpuMhz;
    p.ramTotal = s.ramTotal; p.ramAvail = s.ramAvail; p.commitUsed = s.commitUsed; p.commitLimit = s.commitLimit;
    p.ramLoadPct = s.ramLoadPct;
    p.pagefileOk = s.pagefileOk; p.pagefilePct = s.pagefilePct;
    p.pagesInputOk = s.pagesInputOk; p.pagesInputPerSec = s.pagesInputPerSec;
    p.diskOk = s.diskOk; p.diskActivePct = s.diskActivePct; p.diskReadBps = s.diskReadBps;
    p.diskWriteBps = s.diskWriteBps; p.diskLatencyMs = s.diskLatencyMs;
    p.driveOk = driveOk_; p.minFreePct = minFreePct_; p.minFreeBytes = minFreeBytes_;
    for (const auto& g : s.gpus) {
        intel::GpuPoint q;
        q.name = toUtf8(g.name);
        q.integratedLikely = g.integratedLikely;
        q.utilOk = g.utilOk; q.utilPct = g.utilPct;
        q.tempOk = g.tempOk; q.tempC = g.tempC;
        q.vramOk = g.vramOk; q.vramUsed = g.vramUsed; q.vramTotal = g.vramTotal;
        q.sharedOk = g.sharedOk; q.sharedUsed = g.sharedUsed;
        p.gpus.push_back(std::move(q));
    }
    return p;
}

intel::UserLists userListsFrom(const Settings& s) {
    intel::UserLists u;
    u.extra[(int)intel::TaskMode::Gaming] = intel::parseExeList(toUtf8(s.listGaming));
    u.extra[(int)intel::TaskMode::Coding] = intel::parseExeList(toUtf8(s.listCoding));
    u.extra[(int)intel::TaskMode::VideoEditing] = intel::parseExeList(toUtf8(s.listVideo));
    u.extra[(int)intel::TaskMode::HeavyTask] = intel::parseExeList(toUtf8(s.listHeavy));
    u.excluded = intel::parseExeList(toUtf8(s.listExcluded));
    return u;
}

} // namespace quadrest
