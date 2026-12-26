// QUADREST Phase 5 - tests: thermal forecast, usage profile, adaptive tuner, benchmark, history / reports (OS independent):
//   g++ -std=c++20 -pthread -Iengine -Itests/unit tests/unit/test_phase5.cpp -o test_phase5 && ./test_phase5
#include "bench/benchmark.h"
#include "predict/thermal_forecast.h"
#include "predict/usage_profile.h"
#include "reports/history.h"
#include "test_support.h"
#include "tuning/adaptive_tuner.h"
#include <cmath>

using namespace quadrest;

static predict::ThermalForecast feed(double T0, double Tss, double tau, double seconds, double load, double noise = 0.0, double limit = 85) {
    predict::ThermalForecaster f(limit);
    for (int t = 0; t <= (int)seconds; ++t) f.add(t, Tss + (T0 - Tss) * std::exp(-t / tau) + noise * (((t * 7919) % 11) - 5) / 5.0, load);
    return f.forecast();
}

static void testForecast() {
    // heat soak 45 -> 90 with tau 80 s; after 100 s we are at 90-45*e^-1.25 = 77.1; limit 85 is crossed
    auto f = feed(45, 90, 80, 100, 95, 0.3);
    CHECK(f.valid && f.reasonCode == "ok");
    CHECK(std::fabs(f.steadyStateC - 90) < 4.0 && std::fabs(f.tauSec - 80) < 30.0);
    const double truth60 = 90 - 45 * std::exp(-160.0 / 80.0);
    CHECK(f.points.size() == 3 && std::fabs(f.points[1].tempC - truth60) < 3.0);          // +60 s prediction close to the truth
    CHECK(std::fabs(f.points[1].tempC - truth60) < f.points[1].bandC + 1.0);              // inside its own error band
    CHECK(f.points[2].bandC > f.points[0].bandC);                                          // band widens with the horizon
    CHECK(f.limitReachable && f.secondsToLimit > 5 && f.secondsToLimit < 200);            // true crossing ~ 80*ln(45/5... ) -> within a few minutes
    CHECK(f.confidence > 0.5 && f.note.find("not a guarantee") != std::string::npos);
    // settles below the limit -> no limit warning
    auto g = feed(40, 70, 60, 120, 80, 0.2);
    CHECK(g.valid && !g.limitReachable);
    // already settled
    auto h = feed(65, 65, 60, 120, 50, 0.2);
    CHECK(h.valid && h.reasonCode == "stable" && std::fabs(h.points[0].tempC - 65) < 1.5);
    // not enough data
    { predict::ThermalForecaster fc; for (int t = 0; t < 30; ++t) fc.add(t, 50 + t * 0.2, 90); CHECK(!fc.forecast().valid); }
    // load changing -> no forecast (model assumes constant power)
    { predict::ThermalForecaster fc; for (int t = 0; t <= 120; ++t) fc.add(t, 50 + t * 0.2, (t / 15) % 2 ? 95 : 10); auto x = fc.forecast(); CHECK(!x.valid && x.reasonCode == "load_changing"); }
    // pure noise -> no trend
    { predict::ThermalForecaster fc; for (int t = 0; t <= 120; ++t) fc.add(t, 60 + 4.0 * std::sin(t * 2.7) + ((t * 31) % 7) , 70); auto x = fc.forecast(); CHECK(!x.valid || x.reasonCode == "stable"); }
    // implausible (runaway line): never shown
    { predict::ThermalForecaster fc; for (int t = 0; t <= 120; ++t) fc.add(t, 50 + t * 1.5, 70); auto x = fc.forecast(); CHECK(!x.valid || x.steadyStateC <= 115.0); }
    // clock going backwards resets instead of guessing
    { predict::ThermalForecaster fc; for (int t = 0; t <= 100; ++t) fc.add(t, 50 + t * 0.1, 70); fc.add(5, 50, 70); CHECK(!fc.forecast().valid); }
}

static void testUsageProfile() {
    predict::UsageProfile u;
    CHECK(!u.suggest(2, 10).has);
    for (int day = 0; day < 4; ++day) u.add(2, 10, intel::TaskMode::Coding, 600);          // 40 min coding on "Tuesday 10:00"
    u.add(2, 10, intel::TaskMode::Balanced, 600);                                           // 10 min nothing special
    auto s = u.suggest(2, 10);
    CHECK(s.has && s.mode == intel::TaskMode::Coding && s.share > 0.7 && !s.reason.empty());
    CHECK(!u.suggest(2, 11).has && !u.suggest(3, 10).has);                                  // other slots unaffected
    predict::UsageProfile m; for (int i = 0; i < 4; ++i) { m.add(1, 20, intel::TaskMode::Gaming, 600); m.add(1, 20, intel::TaskMode::Coding, 600); }
    CHECK(!m.suggest(1, 20).has);                                                           // 50/50: no consistent pattern
    predict::UsageProfile few; few.add(1, 9, intel::TaskMode::Gaming, 600); CHECK(!few.suggest(1, 9).has);   // too little evidence
    predict::UsageProfile bal; for (int i = 0; i < 6; ++i) bal.add(1, 9, intel::TaskMode::Balanced, 600); CHECK(!bal.suggest(1, 9).has);
    u.add(9, 99, intel::TaskMode::Gaming, 60); u.add(1, 1, intel::TaskMode::Gaming, -5); u.add(1, 1, intel::TaskMode::Gaming, 99999);   // invalid input ignored
    predict::UsageProfile r; CHECK(r.parse(u.serialize()) && r.suggest(2, 10).has && r.suggest(2, 10).mode == intel::TaskMode::Coding);
    CHECK(!r.parse("junk") && r.parse("QUADREST-USAGE 1\n9 99 1 1 1 1 1\nbad\n"));
}

static adapt::SessionSummary summaryWith(adapt::Verdict ram, adapt::Verdict mem, adapt::Verdict disk) {
    adapt::SessionSummary s; s.durationSec = 600; s.applied = 4; s.prio = 2; s.eco = 2; s.endReason = "user";
    auto mk = [](const char* id, adapt::Verdict v, double b, double a) { adapt::MetricResult m; m.id = id; m.available = true; m.verdict = v; m.before = b; m.after = a; return m; };
    s.metrics = {mk("cpu_total", adapt::Verdict::Changed, 60, 50), mk("ram_available", ram, 3000, 4000), mk("mem_pressure", mem, 40, 30), mk("disk_latency", disk, 20, 10), mk("gpu_util", adapt::Verdict::NoChange, 30, 30)};
    return s;
}

static void testTuner() {
    using tuning::Outcome;
    CHECK(tuning::classify(summaryWith(adapt::Verdict::Better, adapt::Verdict::NoChange, adapt::Verdict::NoChange), -1) == Outcome::Better);
    CHECK(tuning::classify(summaryWith(adapt::Verdict::Worse, adapt::Verdict::NoChange, adapt::Verdict::NoChange), -1) == Outcome::Worse);
    CHECK(tuning::classify(summaryWith(adapt::Verdict::Better, adapt::Verdict::Worse, adapt::Verdict::NoChange), -1) == Outcome::Neutral);   // mixed
    CHECK(tuning::classify(summaryWith(adapt::Verdict::NoChange, adapt::Verdict::NoChange, adapt::Verdict::NoChange), -1) == Outcome::Neutral);
    CHECK(tuning::classify(summaryWith(adapt::Verdict::NoChange, adapt::Verdict::NoChange, adapt::Verdict::NoChange), (int)adapt::Verdict::Better) == Outcome::Better);
    // affinity hurts -> switched off
    tuning::AdaptiveTuner t;
    for (int i = 0; i < 4; ++i) t.record({true, i < 3 ? Outcome::Worse : Outcome::Better});
    auto d = t.decide();
    CHECK(d.disableAffinity && !d.reasons.empty());
    // not enough evidence yet
    tuning::AdaptiveTuner few; for (int i = 0; i < 3; ++i) few.record({true, Outcome::Worse}); CHECK(!few.decide().any());
    // affinity helps -> untouched
    tuning::AdaptiveTuner good; for (int i = 0; i < 6; ++i) good.record({true, Outcome::Better}); CHECK(!good.decide().any());
    // many sessions without benefit -> fewer proposals; repeated regressions -> suggestion only
    tuning::AdaptiveTuner flat; for (int i = 0; i < 6; ++i) flat.record({false, Outcome::Neutral});
    CHECK(flat.decide().bgCpuScaleMul > 1.0 && !flat.decide().suggestMonitorOnly);
    tuning::AdaptiveTuner bad; for (int i = 0; i < 6; ++i) bad.record({false, i % 2 ? Outcome::Worse : Outcome::Neutral});
    CHECK(bad.decide().suggestMonitorOnly);
    // MONOTONE: tuning can only restrict
    adapt::PowerContext ac;
    for (auto hw : {fake::pc(2, 2, 4, adapt::StorageKind::Hdd), fake::pc(8, 2, 16, adapt::StorageKind::Nvme), fake::pc(24, 2, 64, adapt::StorageKind::Nvme)}) {
        auto base = adapt::deriveAdaptivePolicy(hw, ac), p = base;
        tuning::applyTuning(p, d); tuning::applyTuning(p, flat.decide()); tuning::applyTuning(p, bad.decide());
        CHECK(!(p.allowAffinity && !base.allowAffinity) && p.bgCpuScale >= base.bgCpuScale && p.maxActions == base.maxActions && p.monitorOnly == base.monitorOnly);
        CHECK(p.allowPriority == base.allowPriority && p.allowEcoQos == base.allowEcoQos);
    }
    tuning::AdaptiveTuner r; CHECK(r.parse(t.serialize()) && r.size() == t.size() && r.decide().disableAffinity); CHECK(!r.parse("x"));
}

static void testBenchmark() {
    adapt::PowerContext ac, bat; bat.onBattery = true;
    auto hw = fake::pc(8, 2, 16, adapt::StorageKind::Nvme);
    auto pol = adapt::deriveAdaptivePolicy(hw, ac);
    auto p = bench::planBenchmark(hw, pol, ac, false);
    CHECK(p.allowed && p.spec.threads == 16 && p.spec.runs == 3 && p.spec.memBytes >= (16u << 20) && p.spec.memBytes <= (128u << 20));
    CHECK(!bench::planBenchmark(hw, pol, bat, false).allowed && !bench::planBenchmark(hw, pol, ac, true).allowed);
    auto vm = hw; vm.virtualMachine = true; CHECK(!bench::planBenchmark(vm, adapt::deriveAdaptivePolicy(vm, ac), ac, false).allowed);
    auto entry = fake::pc(2, 2, 4, adapt::StorageKind::Hdd);
    CHECK(bench::planBenchmark(entry, adapt::deriveAdaptivePolicy(entry, ac), ac, false).spec.secondsPerRun < p.spec.secondsPerRun);
    // real (tiny) run: produces positive scores, honours cancel
    std::atomic<bool> cancel{false};
    bench::BenchSpec s; s.threads = 2; s.secondsPerRun = 0.08; s.runs = 3; s.memBytes = 8u << 20;
    unsigned calls = 0;
    auto r = bench::runBenchmark(s, cancel, [&](unsigned, unsigned) { ++calls; });
    CHECK(r.ok() && r.cpuMedian() > 0 && r.memMedian() > 0 && calls == 3);
    std::atomic<bool> stop{true};
    CHECK(!bench::runBenchmark(s, stop).ok());
    // comparison logic on synthetic runs
    bench::BenchResult a, b;
    a.cpu = {100, 101, 99, 100.5, 99.5}; a.mem = {50, 50.2, 49.9, 50.1, 50};
    b.cpu = {100.4, 99.6, 100.2, 99.8, 100.1}; b.mem = {50.1, 49.9, 50, 50.2, 49.8};
    auto same = bench::compareBench(a, b);
    CHECK(same.valid && same.overall == adapt::Verdict::NoChange);
    bench::BenchResult fast = b; for (auto& x : fast.cpu) x *= 1.15;
    auto better = bench::compareBench(a, fast);
    CHECK(better.cpu == adapt::Verdict::Better && better.overall == adapt::Verdict::Better && better.cpuPct > 10);
    CHECK(bench::compareBench(fast, a).overall == adapt::Verdict::Worse);
    bench::BenchResult noisy; noisy.cpu = {80, 120, 100, 140, 60}; noisy.mem = a.mem;
    bench::BenchResult noisy2; noisy2.cpu = {105, 85, 125, 95, 110}; noisy2.mem = a.mem;
    CHECK(bench::compareBench(noisy, noisy2).cpu == adapt::Verdict::NoChange);                     // +5 % but far inside the noise
    bench::BenchResult tiny = b; for (auto& x : tiny.cpu) x *= 1.02;
    CHECK(bench::compareBench(a, tiny).cpu == adapt::Verdict::NoChange);                            // consistent but < 3 %
    bench::BenchResult few; few.cpu = {1, 2}; few.mem = {1, 2}; CHECK(!bench::compareBench(a, few).valid);
}

static reports::HistoryEntry entry(int64_t t, adapt::Verdict ram, adapt::Verdict disk, bool bench, adapt::Verdict bv) {
    auto e = reports::makeEntry(t, summaryWith(ram, adapt::Verdict::NoChange, disk), "Mainstream", "Gaming");
    e.benchOk = bench; e.benchCpuPct = 4.5; e.benchMemPct = -1.0; e.benchVerdict = (int)bv; return e;
}
static void testReports() {
    reports::History h;
    h.add(entry(1'800'000'000, adapt::Verdict::Better, adapt::Verdict::NoChange, true, adapt::Verdict::Better));
    h.add(entry(1'800'003'600, adapt::Verdict::NoChange, adapt::Verdict::NoChange, false, adapt::Verdict::Insufficient));
    h.add(entry(1'800'007'200, adapt::Verdict::Worse, adapt::Verdict::NoChange, false, adapt::Verdict::Insufficient));
    reports::History r; CHECK(r.parse(h.serialize()) == 0 && r.items.size() == 3);
    CHECK(r.items[0].ram.verdict == (int)adapt::Verdict::Better && r.items[0].benchOk && std::fabs(r.items[0].benchCpuPct - 4.5) < 1e-6 && r.items[2].ram.verdict == (int)adapt::Verdict::Worse);
    CHECK(r.parse("garbage\n\nmore garbage\n") == 2 && r.items.empty());
    auto s = reports::summarize(h.items);
    CHECK(s.sessions == 3 && s.sessionsAnyBetter == 1 && s.sessionsAnyWorse == 1 && s.ram.better == 1 && s.ram.worse == 1 && s.ram.same == 1 && s.benchSessions == 1);
    CHECK(reports::honestSummaryText(s).find("no measurable change") != std::string::npos && reports::honestSummaryText({}) == "No optimization sessions yet.");
    const std::string csv = reports::toCsv(h.items);
    size_t lines = 0; for (char c : csv) if (c == '\n') ++lines;
    CHECK(lines == 4 && csv.find("ram_verdict") != std::string::npos && csv.find("better") != std::string::npos);
    // every CSV line has the same number of columns
    { std::istringstream in(csv); std::string l; size_t cols = 0; bool ok = true; while (std::getline(in, l)) { size_t c = 1; for (char ch : l) if (ch == ',') ++c; if (!cols) cols = c; else if (c != cols) ok = false; } CHECK(ok); }
    const std::string js = reports::toJson(h.items, "0.5.0");
    CHECK(js.find("quadrest.history/1") != std::string::npos && js.find(".exe") == std::string::npos);
    const std::string html = reports::toHtml(h.items, "0.5.0");
    CHECK(html.find("<table>") != std::string::npos && html.find("</html>") != std::string::npos && html.find(".exe") == std::string::npos);
    // history is bounded
    reports::History big; for (int i = 0; i < 600; ++i) big.add(entry(1'800'000'000 + i, adapt::Verdict::NoChange, adapt::Verdict::NoChange, false, adapt::Verdict::Insufficient)); CHECK(big.items.size() <= 500);
}

int main() {
    testForecast(); testUsageProfile(); testTuner(); testBenchmark(); testReports();
    std::printf("%s: %d checks, %d failed\n", g_fail ? "FAILED" : "OK", g_run, g_fail);
    return g_fail ? 1 : 0;
}
