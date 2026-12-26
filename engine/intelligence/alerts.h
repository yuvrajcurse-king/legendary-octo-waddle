#pragma once
// QUADREST 0.7.1 - Problem alerts: "tell me when something is wrong, not on every spike".
// Load alerts (CPU / memory / temperature / disk activity) fire only when a reading STAYS above its limit for a minimum time.
// "Condition" alerts (low disk space, low battery, very long uptime) fire when the condition is true.
// Every kind has a cool-down so you are never nagged. Each alert carries a plain-language advice line.
// Pure logic driven by a clock value you pass in, so it is unit-tested without Windows.
#include <cstdio>
#include <string>
#include <vector>

namespace quadrest::intel {

enum class AlertKind { Cpu = 0, Memory, Temperature, Disk, LowDiskSpace, LowBattery, LongUptime };
struct Alert { AlertKind kind; std::string text; std::string advice; };
struct AlertConfig {
    double cpuPct = 92, ramPct = 92, tempC = 88, diskPct = 98;
    double cpuSec = 30, ramSec = 30, tempSec = 10, diskSec = 30;
    double cooldownSec = 600;
    double lowFreePct = 8, lowFreeGB = 5, lowDiskCooldownSec = 6 * 3600;   // a drive with <= 8 % or <= 5 GB free
    double lowBatteryPct = 15, lowBatteryCooldownSec = 1800;
    double uptimeDays = 14, uptimeCooldownSec = 24 * 3600;
};
struct ExtraInputs {
    bool driveOk = false; double minFreePct = 100, minFreeGB = 1e9; std::string driveName;   // the fullest drive
    bool batteryOk = false, onBattery = false; int batteryPct = 100;
    double uptimeDays = 0;
};

class AlertEngine {
public:
    explicit AlertEngine(AlertConfig c = {}) : c_(c) {}
    void reset() { for (auto& s : s_) s = State{}; }

    std::vector<Alert> update(double now, double cpu, double ram, bool tempOk, double temp, bool diskOk, double disk) {
        std::vector<Alert> out;
        load(0, now, true, cpu, c_.cpuPct, c_.cpuSec, AlertKind::Cpu, "CPU", "%",
             "A program may be stuck. Press Ctrl+Shift+Esc (Task Manager) and see which one uses the most CPU.", out);
        load(1, now, true, ram, c_.ramPct, c_.ramSec, AlertKind::Memory, "Memory", "%",
             "Close tabs or apps you do not need, or open QUADREST > Optimizer > Optimize Now.", out);
        load(2, now, tempOk, temp, c_.tempC, c_.tempSec, AlertKind::Temperature, "Temperature", " \xC2\xB0""C",
             "Check that fans and vents are not blocked, keep the PC off soft surfaces and lower the load.", out);
        load(3, now, diskOk, disk, c_.diskPct, c_.diskSec, AlertKind::Disk, "Disk activity", "%",
             "Heavy disk use (an update, antivirus scan or download?) usually settles by itself; if not, check Task Manager.", out);
        return out;
    }
    std::vector<Alert> updateExtra(double now, const ExtraInputs& x) {
        std::vector<Alert> out;
        char b[200];
        if (x.driveOk && (x.minFreePct <= c_.lowFreePct || x.minFreeGB <= c_.lowFreeGB) && ready(4, now, c_.lowDiskCooldownSec)) {
            std::snprintf(b, sizeof b, "Drive %s is almost full (%.0f%% / %.1f GB free)", x.driveName.c_str(), x.minFreePct, x.minFreeGB);
            out.push_back({AlertKind::LowDiskSpace, b, "Free up space (Settings > System > Storage > Temporary files) so Windows and your apps keep running smoothly."});
        }
        if (x.batteryOk && x.onBattery && x.batteryPct <= c_.lowBatteryPct && ready(5, now, c_.lowBatteryCooldownSec)) {
            std::snprintf(b, sizeof b, "Battery is low (%d%%) and the charger is not connected", x.batteryPct);
            out.push_back({AlertKind::LowBattery, b, "Plug in your charger or save your work."});
        }
        if (x.uptimeDays >= c_.uptimeDays && ready(6, now, c_.uptimeCooldownSec)) {
            std::snprintf(b, sizeof b, "Windows has been running for %.0f days without a restart", x.uptimeDays);
            out.push_back({AlertKind::LongUptime, b, "Restart to clear memory leaks and finish pending updates. Save your work first."});
        }
        return out;
    }
private:
    struct State { double since = -1, last = -1e18; };
    bool ready(int i, double now, double cooldown) { State& s = s_[i]; if (now - s.last < cooldown) return false; s.last = now; return true; }
    void load(int i, double now, bool ok, double v, double limit, double secs, AlertKind k, const char* name, const char* unit, const char* advice, std::vector<Alert>& out) {
        State& s = s_[i];
        if (!ok || v < limit) { s.since = -1; return; }
        if (s.since < 0) s.since = now;
        if (now - s.since >= secs && now - s.last >= c_.cooldownSec) {
            char b[160];
            std::snprintf(b, sizeof b, "%s is at %.0f%s (above %.0f%s for %.0f s)", name, v, unit, limit, unit, now - s.since);
            out.push_back({k, b, advice});
            s.last = now;
        }
    }
    AlertConfig c_;
    State s_[7];
};

} // namespace quadrest::intel
