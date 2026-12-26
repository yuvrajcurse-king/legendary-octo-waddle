// QUADREST 0.7.0 - Health Score and Alert engine tests (pure logic).
#include "intelligence/alerts.h"
#include "intelligence/health.h"
#include "test_support.h"
using namespace quadrest::intel;

static void testHealth() {
    HealthInput idle; idle.cpuPct = 5; idle.ramPct = 35; idle.tempOk = true; idle.tempC = 45; idle.diskOk = true; idle.diskActivePct = 3; idle.diskLatencyMs = 1;
    auto a = computeHealth(idle);
    CHECK(a.overall == 100 && a.cpu == 100 && a.memory == 100 && a.thermal == 100 && a.storage == 100 && std::string(a.verdict) == "Excellent");
    HealthInput busy = idle; busy.cpuPct = 70; busy.ramPct = 68;                                       // working hard but fine
    auto b = computeHealth(busy);
    CHECK(b.overall >= 80 && b.overall < 100 && b.cpu < 100 && b.cpu > 60);
    HealthInput hot = idle; hot.tempC = 95;                                                             // one bad area drags the whole score down
    auto c = computeHealth(hot);
    CHECK(c.thermal < 40 && c.overall <= c.thermal + 30 && c.overall < 75);
    HealthInput melt; melt.cpuPct = 100; melt.ramPct = 100; melt.tempOk = true; melt.tempC = 105; melt.diskOk = true; melt.diskActivePct = 100; melt.diskLatencyMs = 400; melt.memPressureScore = 100;
    auto d = computeHealth(melt);
    CHECK(d.overall == 0 && d.cpu == 0 && d.memory == 0 && d.thermal == 0 && d.storage == 0 && std::string(d.verdict) == "Under stress");
    HealthInput unknown; unknown.cpuPct = 10; unknown.ramPct = 30;                                      // no sensors -> no penalty
    CHECK(computeHealth(unknown).overall == 100 && computeHealth(unknown).thermal == 100 && computeHealth(unknown).storage == 100);
    HealthInput press = idle; press.memPressureScore = 80;                                              // high memory pressure lowers memory score even at modest RAM %
    CHECK(computeHealth(press).memory <= 28);
    HealthInput mono1 = idle, mono2 = idle; mono1.cpuPct = 60; mono2.cpuPct = 90;                       // monotonic
    CHECK(computeHealth(mono1).overall >= computeHealth(mono2).overall);
    for (double p = 0; p <= 120; p += 5) { HealthInput x = idle; x.cpuPct = p; x.ramPct = p; x.tempC = p; auto s = computeHealth(x); CHECK(s.overall >= 0 && s.overall <= 100 && s.cpu >= 0 && s.cpu <= 100); }
}

static void testAlerts() {
    AlertEngine e;
    CHECK(e.update(0, 99, 10, true, 50, true, 5).empty());                  // spike just started
    CHECK(e.update(29, 99, 10, true, 50, true, 5).empty());                 // 29 s: not long enough
    auto a = e.update(31, 99, 10, true, 50, true, 5);
    CHECK(a.size() == 1 && a[0].kind == AlertKind::Cpu && a[0].text.find("CPU") == 0);
    CHECK(e.update(60, 99, 10, true, 50, true, 5).empty());                 // cool-down
    CHECK(e.update(400, 99, 10, true, 50, true, 5).empty());
    CHECK(e.update(632, 99, 10, true, 50, true, 5).size() == 1);            // after the 10-minute cool-down it can fire again
    AlertEngine f;
    f.update(0, 99, 10, true, 50, true, 5); f.update(20, 50, 10, true, 50, true, 5);   // dipped below -> timer restarts
    CHECK(f.update(40, 99, 10, true, 50, true, 5).empty() && f.update(60, 99, 10, true, 50, true, 5).empty() && f.update(71, 99, 10, true, 50, true, 5).size() == 1);
    AlertEngine g;                                                          // temperature alerts faster; unknown sensors never alert
    g.update(0, 10, 10, true, 95, true, 5);
    auto t = g.update(11, 10, 10, true, 95, true, 5);
    CHECK(t.size() == 1 && t[0].kind == AlertKind::Temperature);
    AlertEngine h; h.update(0, 10, 10, false, 999, false, 999);
    CHECK(h.update(100, 10, 10, false, 999, false, 999).empty());
    AlertEngine m; m.update(0, 99, 99, true, 95, true, 100);                // several at once
    CHECK(m.update(40, 99, 99, true, 95, true, 100).size() == 4);
}

static void testConditionAlerts() {
    AlertEngine e;
    ExtraInputs x; x.driveOk = true; x.minFreePct = 40; x.minFreeGB = 200; x.driveName = "C:";
    CHECK(e.updateExtra(0, x).empty());                                           // healthy
    x.minFreePct = 6; x.minFreeGB = 30;
    auto a = e.updateExtra(10, x);
    CHECK(a.size() == 1 && a[0].kind == AlertKind::LowDiskSpace && a[0].text.find("C:") != std::string::npos && !a[0].advice.empty());
    CHECK(e.updateExtra(20, x).empty() && e.updateExtra(3600, x).empty());       // 6 h cool-down
    CHECK(e.updateExtra(10 + 6 * 3600 + 1, x).size() == 1);
    ExtraInputs small; small.driveOk = true; small.minFreePct = 50; small.minFreeGB = 3; small.driveName = "D:";   // small drive, few GB left
    AlertEngine f; CHECK(f.updateExtra(0, small).size() == 1);
    ExtraInputs bat; bat.batteryOk = true; bat.onBattery = true; bat.batteryPct = 12;
    AlertEngine g; auto b = g.updateExtra(0, bat);
    CHECK(b.size() == 1 && b[0].kind == AlertKind::LowBattery && g.updateExtra(60, bat).empty() && g.updateExtra(1801, bat).size() == 1);
    bat.onBattery = false; AlertEngine h; CHECK(h.updateExtra(0, bat).empty());   // charging: no alert
    bat.onBattery = true; bat.batteryPct = 80; CHECK(h.updateExtra(0, bat).empty());
    ExtraInputs up; up.uptimeDays = 20;
    AlertEngine u; auto r = u.updateExtra(0, up);
    CHECK(r.size() == 1 && r[0].kind == AlertKind::LongUptime && u.updateExtra(3600, up).empty());
    up.uptimeDays = 3; AlertEngine u2; CHECK(u2.updateExtra(0, up).empty());
    AlertEngine none; CHECK(none.updateExtra(0, ExtraInputs{}).empty());           // unknown sensors never alert
}

int main() {
    testHealth(); testAlerts(); testConditionAlerts();
    std::printf("health: %d checks, %d failed\n", g_run, g_fail);
    return g_fail ? 1 : 0;
}
