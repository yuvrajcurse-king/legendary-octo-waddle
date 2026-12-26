// QUADREST Phase 3 - unit tests for the OS-independent intelligence layer. Build with any C++20 compiler:
//   g++ -std=c++20 -Iengine tests/unit/test_intelligence.cpp -o test_intelligence && ./test_intelligence
#include "intelligence/analysis_json.h"
#include "intelligence/engine.h"
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace quadrest::intel;

static int g_fail = 0, g_run = 0;
#define CHECK(c) do { ++g_run; if (!(c)) { ++g_fail; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

// ---- minimal strict JSON validator (so the export is proven to be well-formed) ----
struct J {
    const char* p; const char* e;
    void ws() { while (p < e && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) ++p; }
    bool lit(const char* s) { size_t n = std::strlen(s); if ((size_t)(e - p) >= n && !std::strncmp(p, s, n)) { p += n; return true; } return false; }
    bool str() {
        if (p >= e || *p != '"') return false;
        ++p;
        while (p < e && *p != '"') { if (*p == '\\') { ++p; if (p >= e) return false; } else if ((unsigned char)*p < 0x20) return false; ++p; }
        if (p >= e) return false;
        ++p; return true;
    }
    bool num() { const char* s = p; if (p < e && *p == '-') ++p; while (p < e && (std::isdigit((unsigned char)*p) || *p == '.' || *p == 'e' || *p == 'E' || *p == '+' || *p == '-')) ++p; return p > s; }
    bool val() {
        ws();
        if (p >= e) return false;
        if (*p == '{') {
            ++p; ws(); if (p < e && *p == '}') { ++p; return true; }
            for (;;) { ws(); if (!str()) return false; ws(); if (p >= e || *p != ':') return false; ++p; if (!val()) return false; ws(); if (p < e && *p == ',') { ++p; continue; } if (p < e && *p == '}') { ++p; return true; } return false; }
        }
        if (*p == '[') {
            ++p; ws(); if (p < e && *p == ']') { ++p; return true; }
            for (;;) { if (!val()) return false; ws(); if (p < e && *p == ',') { ++p; continue; } if (p < e && *p == ']') { ++p; return true; } return false; }
        }
        if (*p == '"') return str();
        if (lit("true") || lit("false") || lit("null")) return true;
        return num();
    }
    bool valid(const std::string& s) { p = s.data(); e = p + s.size(); if (!val()) return false; ws(); return p == e; }
};

static TelemetryPoint basePoint(double t) {
    TelemetryPoint p;
    p.t = t;
    p.ramTotal = 16ull << 30;
    p.ramAvail = 10ull << 30;
    p.commitUsed = 8ull << 30;
    p.commitLimit = 24ull << 30;
    p.ramLoadPct = 37;
    p.perCore.assign(8, 5.0);
    p.cpuTotal = 5;
    return p;
}
static ProcessInfo proc(const char* n, double cpu, uint64_t ws, bool fg = false, double gpu = -1) {
    ProcessInfo p; p.pid = 1; p.name = n; p.cpuPct = cpu; p.workingSet = ws; p.foreground = fg;
    if (gpu >= 0) { p.gpuOk = true; p.gpuPct = gpu; }
    return p;
}

static void testThermal() {
    ThermalTrendEstimator e;
    ThermalAssessment a;
    for (int i = 0; i < 61; ++i) a = e.update(i, true, 50.0 + 3.0 * i / 60.0 * 1.0 * 1.0 + (i * 0.0));   // +3 C over 60 s = +3 C/min
    CHECK(a.valid);
    CHECK(std::fabs(a.slopeCPerMin - 3.0) < 0.1);
    CHECK(a.state == ThermalState::Warming);
    CHECK(a.r2 > 0.99);
    ThermalTrendEstimator f; ThermalAssessment b;
    for (int i = 0; i < 61; ++i) b = f.update(i, true, 60.0 + ((i % 2) ? 0.3 : -0.3));
    CHECK(b.state == ThermalState::Normal);
    CHECK(!b.projectionValid);
    ThermalTrendEstimator g; ThermalAssessment c;
    for (int i = 0; i < 61; ++i) c = g.update(i, true, 70.0 + 10.0 * i / 60.0);   // +10 C/min from 70 -> reaches 85 in ~1.5 min
    CHECK(c.projectionValid && c.minutesToHigh > 0.4 && c.minutesToHigh < 3.0);
    ThermalTrendEstimator h; ThermalAssessment d;
    for (int i = 0; i < 40; ++i) d = h.update(i, true, 90.0);
    CHECK(d.state == ThermalState::High && d.pressure >= 70.0 && !d.projectionValid);
    ThermalTrendEstimator k; ThermalAssessment few;
    for (int i = 0; i < 4; ++i) few = k.update(i, true, 50.0 + i * 5);
    CHECK(few.state == ThermalState::Unknown && few.valid);          // too little data: no trend claimed
    ThermalAssessment none = k.update(10, false, 0);
    CHECK(!none.valid);                                               // sensor gone: nothing invented
}

static void testLoad() {
    LoadDistributionAnalyzer idle;
    LoadAssessment a;
    for (int i = 0; i < 12; ++i) a = idle.update(std::vector<double>(8, 2.0), 0);
    CHECK(a.pattern == LoadPattern::Idle);

    LoadDistributionAnalyzer st;
    for (int i = 0; i < 12; ++i) { std::vector<double> v(8, 2.0); v[3] = 98; a = st.update(v, 0); }
    CHECK(a.pattern == LoadPattern::SingleThreadBound);
    CHECK(a.cores[3].state == CoreState::HighLoad);
    CHECK(a.reserve >= 1 && a.reserve <= 2);                          // idle-but-not-forced reserve candidates, capped at n/4
    CHECK(a.imbalance > 0.3);

    LoadDistributionAnalyzer sat;
    for (int i = 0; i < 12; ++i) a = sat.update(std::vector<double>(8, 97.0), 0);
    CHECK(a.pattern == LoadPattern::Saturated && a.reserve == 0);

    LoadDistributionAnalyzer bal;
    for (int i = 0; i < 12; ++i) a = bal.update(std::vector<double>{45, 50, 55, 48, 52, 47, 51, 53}, 0);
    CHECK(a.pattern == LoadPattern::Balanced && a.imbalance < 0.1);

    LoadDistributionAnalyzer th;
    for (int i = 0; i < 12; ++i) a = th.update(std::vector<double>(8, 97.0), 80.0);
    CHECK(a.thermal == 8);                                            // THERMAL_PRESSURE label when thermal pressure is high

    LoadDistributionAnalyzer early;
    a = early.update(std::vector<double>(8, 50.0), 0);
    CHECK(a.pattern == LoadPattern::Unknown && a.cores[0].state == CoreState::Monitoring);

    // SMT topology: 4 physical cores x 2 threads
    CpuTopology t; t.detected = true;
    for (unsigned i = 0; i < 8; ++i) t.logical.push_back({i / 2, 0});
    LoadDistributionAnalyzer smt; smt.setTopology(t);
    for (int i = 0; i < 12; ++i) a = smt.update(std::vector<double>{90, 90, 90, 90, 1, 1, 1, 1}, 0);
    CHECK(a.topologyKnown && a.physicalCores == 4 && a.idlePhysical == 2 && std::fabs(a.smtContention - 0.5) < 1e-9);
    LoadDistributionAnalyzer wrong; wrong.setTopology(t);              // topology of different size must be ignored, not misapplied
    for (int i = 0; i < 12; ++i) a = wrong.update(std::vector<double>(4, 50.0), 0);
    CHECK(!a.topologyKnown);
}

static void testMemory() {
    MemoryPressureAnalyzer m;
    TelemetryPoint p = basePoint(0);
    MemoryAssessment a;
    p.ramAvail = 1ull << 30; p.ramLoadPct = 94;                        // 1 GB of 16 GB available
    for (int i = 0; i < 40; ++i) { p.t = i; a = m.update(p); }
    CHECK(a.level == PressureLevel::Moderate || a.level == PressureLevel::High);

    MemoryPressureAnalyzer m2;
    TelemetryPoint q = basePoint(0);
    q.ramAvail = 300ull << 20; q.commitUsed = 23ull << 30; q.pagefileOk = true; q.pagefilePct = 85; q.pagesInputOk = true; q.pagesInputPerSec = 900;
    for (int i = 0; i < 10; ++i) { q.t = i; a = m2.update(q); }
    CHECK(a.level == PressureLevel::Critical && a.score >= 70);

    MemoryPressureAnalyzer m3;
    TelemetryPoint r = basePoint(0);
    r.ramLoadPct = 90; r.ramAvail = 3ull << 30;                        // 90 % "used" but 3 GB available and no other signal -> not pressure
    for (int i = 0; i < 10; ++i) { r.t = i; a = m3.update(r); }
    CHECK(a.level == PressureLevel::Low);

    MemoryPressureAnalyzer m4;
    TelemetryPoint s = basePoint(0);
    for (int i = 0; i < 60; ++i) { s.t = i; s.ramAvail = (uint64_t)((10240.0 - 20.0 * i) * 1048576.0); a = m4.update(s); }  // -1200 MB/min
    CHECK(a.trendOk && a.availTrendMbPerMin < -1000);
}

static void testCatalog() {
    UserLists none;
    CHECK(classifyProcess("msmpeng.exe", none).isProtected);
    CHECK(classifyProcess("easyanticheat.exe", none).isProtected);
    CHECK(classifyProcess("svchost.exe", none).isProtected);
    CHECK(classifyProcess("chrome.exe", none).category == AppCategory::Browser && classifyProcess("chrome.exe", none).mayHaveUnsavedWork);
    CHECK(classifyProcess("someunknown.exe", none).category == AppCategory::Unknown);
    CHECK(classifyProcess("foo-win64-shipping.exe", none).modeHint == TaskMode::Gaming);
    UserLists u; u.extra[(int)TaskMode::Coding] = parseExeList(" MyBuild.EXE ; other.exe,");
    u.excluded = parseExeList("chrome.exe");
    CHECK(classifyProcess("mybuild.exe", u).modeHint == TaskMode::Coding && classifyProcess("mybuild.exe", u).userDefined);
    CHECK(classifyProcess("chrome.exe", u).excluded);
    auto g = groupProcesses({proc("chrome.exe", 5, 100), proc("chrome.exe", 5, 100), proc("a.exe", 1, 10), proc("a.exe", 1, 10)}, u);
    CHECK(g.size() == 1 && g[0].name == "a.exe" && g[0].count == 2);  // excluded program disappears completely
    UserLists v;
    auto g2 = groupProcesses({proc("chrome.exe", 5, 100), proc("chrome.exe", 7, 200)}, v);
    CHECK(g2.size() == 1 && g2[0].count == 2 && g2[0].cpuPct == 12 && g2[0].workingSet == 300);
}

static AnalysisResult runEngine(IntelligenceEngine& eng, const std::vector<ProcessInfo>& procs, int n, TelemetryPoint base) {
    AnalysisResult r;
    for (int i = 0; i < n; ++i) { base.t = i; r = eng.update(base, &procs, true, "2026-12-13 10:00:00"); }
    return r;
}

static void testDetection() {
    {   // foreground game with GPU load -> Gaming, only after 3 consistent evaluations
        IntelligenceEngine e;
        EngineSettings s; s.detection = true; e.setSettings(s);
        std::vector<ProcessInfo> pr = {proc("cs2.exe", 30, 3ull << 30, true, 70), proc("chrome.exe", 4, 1ull << 30), proc("svchost.exe", 1, 100 << 20)};
        TelemetryPoint t = basePoint(0);
        AnalysisResult r = e.update(t, &pr, true, "x");
        CHECK(r.detection.suggested == TaskMode::Gaming && r.stableSuggestion == TaskMode::Balanced);   // hysteresis: not stable yet
        t.t = 1; r = e.update(t, &pr, true, "x");
        t.t = 2; r = e.update(t, &pr, true, "x");
        CHECK(r.stableSuggestion == TaskMode::Gaming);
        bool why = false;
        for (auto& x : r.detection.reasons) if (x.code == "foreground_app") why = true;
        CHECK(why);                                                  // "why was this profile selected" is answerable
        t.t = 3; r = e.update(t, &pr, false, "x");                  // stale process data must not advance hysteresis
        CHECK(r.stableSuggestion == TaskMode::Gaming);
    }
    {   // IDE + active build -> Coding
        IntelligenceEngine e;
        EngineSettings s; s.detection = true; e.setSettings(s);
        std::vector<ProcessInfo> pr = {proc("studio64.exe", 6, 2ull << 30, true), proc("java.exe", 20, 1ull << 30), proc("aapt2.exe", 25, 200 << 20)};
        AnalysisResult r = runEngine(e, pr, 4, basePoint(0));
        CHECK(r.stableSuggestion == TaskMode::Coding);
    }
    {   // nothing recognisable -> Balanced
        IntelligenceEngine e;
        EngineSettings s; s.detection = true; e.setSettings(s);
        std::vector<ProcessInfo> pr = {proc("notepad.exe", 1, 50 << 20, true), proc("svchost.exe", 1, 100 << 20)};
        AnalysisResult r = runEngine(e, pr, 5, basePoint(0));
        CHECK(r.stableSuggestion == TaskMode::Balanced && r.detection.reasons.size() == 1 && r.detection.reasons[0].code == "no_clear_task");
    }
    {   // detection OFF: process list is never touched, even if one is passed
        IntelligenceEngine e;
        EngineSettings s; s.detection = false; e.setSettings(s);
        std::vector<ProcessInfo> pr = {proc("cs2.exe", 30, 3ull << 30, true, 70)};
        TelemetryPoint t = basePoint(0);
        AnalysisResult r = e.update(t, &pr, true, "x");
        CHECK(!r.detectionEnabled && r.topApps.empty() && r.stableSuggestion == TaskMode::Balanced);
        r = e.update(t, nullptr, false, "x");
        CHECK(!r.detectionEnabled);
    }
}

static bool mentions(const AnalysisResult& r, const char* needle) {
    for (auto& c : r.recs) if (c.title.find(needle) != std::string::npos || c.detail.find(needle) != std::string::npos) return true;
    return false;
}

static void testRecommendations() {
    IntelligenceEngine e;
    EngineSettings s; s.mode = TaskMode::Gaming; s.detection = true; e.setSettings(s);
    std::vector<ProcessInfo> pr = {
        proc("cs2.exe", 30, 3ull << 30, true, 70),
        proc("chrome.exe", 4, 2ull << 30), proc("discord.exe", 3, 600ull << 20),
        proc("msmpeng.exe", 12, 900ull << 20),           // protected: must never be suggested
        proc("easyanticheat.exe", 2, 500ull << 20),      // protected anti-cheat
        proc("mystery.exe", 3, 4ull << 30),              // unknown: must never be suggested for closing
    };
    TelemetryPoint t = basePoint(0);
    t.ramAvail = 400ull << 20; t.ramLoadPct = 97; t.commitUsed = 22ull << 30; t.pagefileOk = true; t.pagefilePct = 70;
    AnalysisResult r;
    for (int i = 0; i < 12; ++i) { t.t = i; r = e.update(t, &pr, true, "x"); }
    CHECK(r.mem.level >= PressureLevel::High);
    bool mem = false;
    for (auto& c : r.recs) if (c.id.rfind("mem.pressure", 0) == 0) { mem = true; CHECK(!c.actionable && c.permission.find("QUADREST does not") != std::string::npos); }
    CHECK(mem);
    CHECK(mentions(r, "chrome") && mentions(r, "discord"));
    CHECK(!mentions(r, "msmpeng") && !mentions(r, "easyanticheat") && !mentions(r, "mystery") && !mentions(r, "cs2"));
    bool unsavedWarn = false;
    for (auto& c : r.recs) if (c.detail.find("Save your work first") != std::string::npos) unsavedWarn = true;
    CHECK(unsavedWarn);                                              // apps that may hold unsaved work come with a warning
    for (size_t i = 1; i < r.recs.size(); ++i) CHECK((int)r.recs[i - 1].severity >= (int)r.recs[i].severity);

    // Balanced mode never names apps to close
    IntelligenceEngine e2; EngineSettings s2; s2.mode = TaskMode::Balanced; s2.detection = true; e2.setSettings(s2);
    for (int i = 0; i < 12; ++i) { t.t = i; r = e2.update(t, &pr, true, "x"); }
    CHECK(!mentions(r, "chrome"));

    // low disk space + thermal high
    IntelligenceEngine e3; EngineSettings s3; e3.setSettings(s3);
    TelemetryPoint d = basePoint(0);
    d.driveOk = true; d.minFreePct = 4; d.minFreeBytes = 8ull << 30;
    d.cpuTempOk = true; d.cpuTempC = 92; d.perCore.assign(8, 90.0); d.cpuTotal = 90;
    for (int i = 0; i < 40; ++i) { d.t = i; r = e3.update(d, nullptr, false, "x"); }
    bool low = false, hot = false;
    for (auto& c : r.recs) { if (c.id == "disk.free.low") low = true; if (c.id == "thermal.cpu.high") hot = true; }
    CHECK(low && hot);
    CHECK(r.cpu.pattern == LoadPattern::Saturated && r.cpu.thermal == 8);
}

static void testJson() {
    IntelligenceEngine e;
    EngineSettings s; s.mode = TaskMode::Gaming; s.detection = true; e.setSettings(s);
    std::vector<ProcessInfo> pr = {proc("cs2.exe", 30, 3ull << 30, true, 70), proc("secretproject.exe", 3, 1ull << 30), proc("chrome.exe", 4, 3ull << 30)};
    TelemetryPoint t = basePoint(0);
    t.ramAvail = 300ull << 20; t.gpus.resize(1); t.gpus[0].name = "NVIDIA \"Test\" GPU"; t.gpus[0].tempOk = true; t.gpus[0].tempC = 60;
    std::vector<AnalysisResult> rs;
    for (int i = 0; i < 12; ++i) { t.t = i; t.gpus[0].tempC = 60 + i; rs.push_back(e.update(t, &pr, true, "2026-12-13 10:00:0" + std::to_string(i % 10))); }
    std::string js = analysisToJson(rs, "0.3.0");
    J v;
    CHECK(v.valid(js));
    CHECK(js.find("quadrest.analysis/1") != std::string::npos);
    CHECK(js.find("chrome") == std::string::npos && js.find("cs2") == std::string::npos && js.find("secretproject") == std::string::npos);   // no program names leave the machine
    CHECK(js.find("Test") == std::string::npos);                                                                                          // no hardware names either
    CHECK(analysisToJson({}, "x").find("\"results\": [") != std::string::npos);
    J v2; CHECK(v2.valid(analysisToJson({}, "x")));
}

int main() {
    testThermal(); testLoad(); testMemory(); testCatalog(); testDetection(); testRecommendations(); testJson();
    std::printf("%d checks, %d failed\n", g_run, g_fail);
    return g_fail ? 1 : 0;
}
