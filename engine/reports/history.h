#pragma once
// QUADREST Phase 5 - local session history + performance reports (CSV, JSON, self-contained HTML).
// One line per finished optimization session, stored locally (tab separated). Contains hardware CLASS and numbers only -
// no program names. Reports are honest: they count how often a metric measurably improved, stayed the same or got worse.
#include "adaptive/session_report.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <sstream>
#include <string>
#include <vector>

namespace quadrest::reports {

struct MetricRec { double before = 0, after = 0; int verdict = (int)adapt::Verdict::Insufficient; bool available = false; };

struct HistoryEntry {
    int64_t unixTime = 0;
    std::string tier, mode;
    unsigned durationSec = 0, applied = 0, prio = 0, eco = 0, aff = 0;
    std::string endReason;
    MetricRec cpu, ram, mem, disk, gpu;
    double benchCpuPct = 0, benchMemPct = 0;   // benchmark change in % (0 + benchOk=false when no benchmark was compared)
    bool benchOk = false;
    int benchVerdict = (int)adapt::Verdict::Insufficient;
};

inline std::string clean(std::string s) { for (auto& c : s) if (c == '\t' || c == '\n' || c == '\r') c = ' '; return s; }

inline HistoryEntry makeEntry(int64_t now, const adapt::SessionSummary& s, const std::string& tier, const std::string& mode) {
    HistoryEntry e;
    e.unixTime = now; e.tier = tier; e.mode = mode; e.durationSec = (unsigned)s.durationSec; e.applied = s.applied; e.prio = s.prio; e.eco = s.eco; e.aff = s.aff; e.endReason = s.endReason;
    for (auto& m : s.metrics) {
        MetricRec r{m.before, m.after, (int)m.verdict, m.available};
        if (m.id == "cpu_total") e.cpu = r; else if (m.id == "ram_available") e.ram = r; else if (m.id == "mem_pressure") e.mem = r;
        else if (m.id == "disk_latency") e.disk = r; else if (m.id == "gpu_util") e.gpu = r;
    }
    return e;
}

inline std::string serializeEntry(const HistoryEntry& e) {
    char b[700];
    auto m = [](const MetricRec& r, char* o, size_t n) { snprintf(o, n, "%d,%.2f,%.2f,%d", r.available ? 1 : 0, r.before, r.after, r.verdict); };
    char c[5][64];
    m(e.cpu, c[0], 64); m(e.ram, c[1], 64); m(e.mem, c[2], 64); m(e.disk, c[3], 64); m(e.gpu, c[4], 64);
    snprintf(b, sizeof b, "%lld\t%s\t%s\t%u\t%u\t%u\t%u\t%u\t%s\t%s\t%s\t%s\t%s\t%d,%.2f,%.2f,%d", (long long)e.unixTime, clean(e.tier).c_str(), clean(e.mode).c_str(), e.durationSec, e.applied, e.prio, e.eco, e.aff,
             c[0], c[1], c[2], c[3], c[4], e.benchOk ? 1 : 0, e.benchCpuPct, e.benchMemPct, e.benchVerdict);
    return std::string(b) + "\t" + clean(e.endReason) + "\n";
}

inline bool parseMetric(const std::string& s, MetricRec& r) {
    int a, v; double x, y;
    if (std::sscanf(s.c_str(), "%d,%lf,%lf,%d", &a, &x, &y, &v) != 4) return false;
    r.available = a != 0; r.before = x; r.after = y; r.verdict = v >= 0 && v <= 4 ? v : 0;
    return true;
}

inline bool parseEntry(const std::string& line, HistoryEntry& e) {
    std::vector<std::string> f;
    size_t pos = 0;
    for (;;) { size_t t = line.find('\t', pos); if (t == std::string::npos) { f.push_back(line.substr(pos)); break; } f.push_back(line.substr(pos, t - pos)); pos = t + 1; }
    while (!f.empty() && f.back().empty() && f.size() > 15) f.pop_back();
    if (f.size() < 15) return false;
    char* end = nullptr;
    e = HistoryEntry();
    e.unixTime = std::strtoll(f[0].c_str(), &end, 10); if (*end || e.unixTime <= 0) return false;
    e.tier = f[1]; e.mode = f[2];
    e.durationSec = (unsigned)std::strtoul(f[3].c_str(), nullptr, 10); e.applied = (unsigned)std::strtoul(f[4].c_str(), nullptr, 10);
    e.prio = (unsigned)std::strtoul(f[5].c_str(), nullptr, 10); e.eco = (unsigned)std::strtoul(f[6].c_str(), nullptr, 10); e.aff = (unsigned)std::strtoul(f[7].c_str(), nullptr, 10);
    if (!parseMetric(f[8], e.cpu) || !parseMetric(f[9], e.ram) || !parseMetric(f[10], e.mem) || !parseMetric(f[11], e.disk) || !parseMetric(f[12], e.gpu)) return false;
    int ok, v; double a, b;
    if (std::sscanf(f[13].c_str(), "%d,%lf,%lf,%d", &ok, &a, &b, &v) != 4) return false;
    e.benchOk = ok != 0; e.benchCpuPct = a; e.benchMemPct = b; e.benchVerdict = v;
    e.endReason = f[14];
    return true;
}

struct History {
    std::vector<HistoryEntry> items;
    void add(const HistoryEntry& e) { items.push_back(e); if (items.size() > 500) items.erase(items.begin(), items.begin() + 50); }
    std::string serialize() const { std::string s; for (auto& e : items) s += serializeEntry(e); return s; }
    unsigned parse(const std::string& text) {   // returns number of unreadable lines
        items.clear(); unsigned bad = 0;
        std::istringstream in(text); std::string line;
        while (std::getline(in, line)) { if (line.empty()) continue; HistoryEntry e; if (parseEntry(line, e)) items.push_back(e); else ++bad; }
        return bad;
    }
};

struct MetricStats { unsigned better = 0, worse = 0, same = 0, changed = 0, nodata = 0; double sumBetterDelta = 0; };
struct Summary {
    unsigned sessions = 0, withChanges = 0;
    MetricStats cpu, ram, mem, disk, gpu;
    unsigned benchSessions = 0, benchBetter = 0, benchWorse = 0;
    unsigned sessionsAnyBetter = 0, sessionsAnyWorse = 0;
    double totalMinutes = 0;
};

inline void tally(MetricStats& st, const MetricRec& r) {
    if (!r.available) { ++st.nodata; return; }
    switch ((adapt::Verdict)r.verdict) {
        case adapt::Verdict::Better: ++st.better; st.sumBetterDelta += r.after - r.before; break;
        case adapt::Verdict::Worse: ++st.worse; break;
        case adapt::Verdict::Changed: ++st.changed; break;
        case adapt::Verdict::NoChange: ++st.same; break;
        default: ++st.nodata;
    }
}
inline Summary summarize(const std::vector<HistoryEntry>& v) {
    Summary s;
    for (auto& e : v) {
        ++s.sessions; if (e.applied) ++s.withChanges; s.totalMinutes += e.durationSec / 60.0;
        tally(s.cpu, e.cpu); tally(s.ram, e.ram); tally(s.mem, e.mem); tally(s.disk, e.disk); tally(s.gpu, e.gpu);
        if (e.benchOk) { ++s.benchSessions; if (e.benchVerdict == (int)adapt::Verdict::Better) ++s.benchBetter; if (e.benchVerdict == (int)adapt::Verdict::Worse) ++s.benchWorse; }
        auto isV = [](const MetricRec& r, adapt::Verdict x) { return r.available && r.verdict == (int)x; };
        const bool better = isV(e.ram, adapt::Verdict::Better) || isV(e.mem, adapt::Verdict::Better) || isV(e.disk, adapt::Verdict::Better) || (e.benchOk && e.benchVerdict == (int)adapt::Verdict::Better);
        const bool worse = isV(e.ram, adapt::Verdict::Worse) || isV(e.mem, adapt::Verdict::Worse) || isV(e.disk, adapt::Verdict::Worse) || (e.benchOk && e.benchVerdict == (int)adapt::Verdict::Worse);
        if (better) ++s.sessionsAnyBetter;
        if (worse) ++s.sessionsAnyWorse;
    }
    return s;
}

inline std::string dateStr(int64_t t) { std::time_t tt = (std::time_t)t; std::tm tmv{}; 
#ifdef _WIN32
    localtime_s(&tmv, &tt);
#else
    localtime_r(&tt, &tmv);
#endif
    char b[40]; std::strftime(b, sizeof b, "%Y-%m-%d %H:%M", &tmv); return b; }
inline const char* vname(int v) { return adapt::verdictName((adapt::Verdict)v); }

inline std::string toCsv(const std::vector<HistoryEntry>& v) {
    std::string s = "date,tier,mode,duration_s,changes_applied,priority,efficiency_mode,affinity,cpu_before,cpu_after,cpu_verdict,ram_avail_before_mb,ram_avail_after_mb,ram_verdict,"
                    "mem_pressure_before,mem_pressure_after,mem_verdict,disk_latency_before_ms,disk_latency_after_ms,disk_verdict,bench_cpu_change_pct,bench_mem_change_pct,bench_verdict,end_reason\n";
    char b[600];
    auto n = [&](const MetricRec& r, double x) { return r.available ? (snprintf(b, sizeof b, "%.2f", x), std::string(b)) : std::string(); };
    for (auto& e : v) {
        s += dateStr(e.unixTime) + "," + e.tier + "," + e.mode + "," + std::to_string(e.durationSec) + "," + std::to_string(e.applied) + "," + std::to_string(e.prio) + "," + std::to_string(e.eco) + "," + std::to_string(e.aff) + ",";
        s += n(e.cpu, e.cpu.before) + "," + n(e.cpu, e.cpu.after) + "," + (e.cpu.available ? vname(e.cpu.verdict) : "") + ",";
        s += n(e.ram, e.ram.before) + "," + n(e.ram, e.ram.after) + "," + (e.ram.available ? vname(e.ram.verdict) : "") + ",";
        s += n(e.mem, e.mem.before) + "," + n(e.mem, e.mem.after) + "," + (e.mem.available ? vname(e.mem.verdict) : "") + ",";
        s += n(e.disk, e.disk.before) + "," + n(e.disk, e.disk.after) + "," + (e.disk.available ? vname(e.disk.verdict) : "") + ",";
        if (e.benchOk) { snprintf(b, sizeof b, "%.1f,%.1f,%s", e.benchCpuPct, e.benchMemPct, vname(e.benchVerdict)); s += b; } else s += ",,";
        std::string r = e.endReason; for (auto& c : r) if (c == ',' || c == '"') c = ';';
        s += "," + r + "\n";
    }
    return s;
}

inline std::string jsonMetric(const MetricRec& r) {
    if (!r.available) return "null";
    char b[160]; snprintf(b, sizeof b, "{\"before\": %.2f, \"after\": %.2f, \"verdict\": \"%s\"}", r.before, r.after, vname(r.verdict)); return b;
}
// Schema quadrest.history/1 - local export (hardware class + numbers, no program names)
inline std::string toJson(const std::vector<HistoryEntry>& v, const std::string& version) {
    const Summary sm = summarize(v);
    char b[400];
    std::string j = "{\n  \"schema\": \"quadrest.history/1\",\n  \"app_version\": \"" + version + "\",\n";
    snprintf(b, sizeof b, "  \"summary\": {\"sessions\": %u, \"with_changes\": %u, \"sessions_with_measurable_improvement\": %u, \"sessions_with_measurable_regression\": %u, \"total_minutes\": %.0f},\n",
             sm.sessions, sm.withChanges, sm.sessionsAnyBetter, sm.sessionsAnyWorse, sm.totalMinutes);
    j += b + std::string("  \"sessions\": [");
    for (size_t i = 0; i < v.size(); ++i) {
        const auto& e = v[i];
        snprintf(b, sizeof b, "%s\n    {\"time\": %lld, \"tier\": \"%s\", \"mode\": \"%s\", \"duration_s\": %u, \"applied\": %u, \"priority\": %u, \"efficiency_mode\": %u, \"affinity\": %u, ",
                 i ? "," : "", (long long)e.unixTime, e.tier.c_str(), e.mode.c_str(), e.durationSec, e.applied, e.prio, e.eco, e.aff);
        j += b;
        j += "\"cpu\": " + jsonMetric(e.cpu) + ", \"ram_available_mb\": " + jsonMetric(e.ram) + ", \"mem_pressure\": " + jsonMetric(e.mem) + ", \"disk_latency_ms\": " + jsonMetric(e.disk) + ", \"gpu\": " + jsonMetric(e.gpu) + ", ";
        if (e.benchOk) { snprintf(b, sizeof b, "\"benchmark\": {\"cpu_change_pct\": %.1f, \"mem_change_pct\": %.1f, \"verdict\": \"%s\"}}", e.benchCpuPct, e.benchMemPct, vname(e.benchVerdict)); j += b; }
        else j += "\"benchmark\": null}";
    }
    j += "\n  ]\n}\n";
    return j;
}

inline std::string honestSummaryText(const Summary& s) {
    if (s.sessions == 0) return "No optimization sessions yet.";
    char b[400];
    snprintf(b, sizeof b, "%u session(s), %.0f minutes. %u showed a measurable improvement in memory, disk latency or benchmark, %u showed a measurable regression, the rest showed no measurable change. "
                          "'Measurable' means larger than the normal noise of the readings.", s.sessions, s.totalMinutes, s.sessionsAnyBetter, s.sessionsAnyWorse);
    return b;
}

inline std::string toHtml(const std::vector<HistoryEntry>& v, const std::string& version) {
    const Summary s = summarize(v);
    auto esc = [](std::string x) { std::string o; for (char c : x) { if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;"; else if (c == '&') o += "&amp;"; else o += c; } return o; };
    std::string h = "<!doctype html><html><head><meta charset=\"utf-8\"><title>QUADREST performance report</title><style>"
                    "body{background:#080f20;color:#e2eaf8;font:14px Segoe UI,Arial,sans-serif;margin:24px}h1{color:#00daf5}table{border-collapse:collapse;width:100%}"
                    "th,td{border-bottom:1px solid #1e325a;padding:6px 10px;text-align:left}th{color:#7f94b8}.b{color:#3cdc8c}.w{color:#ff5252}.n{color:#7f94b8}"
                    ".card{background:#0f1b33;border:1px solid #1e325a;border-radius:12px;padding:14px;margin:12px 0}</style></head><body><h1>QUADREST performance report</h1>";
    h += "<div class=\"card\">" + esc(honestSummaryText(s)) + "</div>";
    h += "<table><tr><th>Date</th><th>Tier</th><th>Mode</th><th>Min</th><th>Changes</th><th>Avail. memory (MB)</th><th>Memory pressure</th><th>Disk latency (ms)</th><th>Benchmark</th></tr>";
    auto cell = [&](const MetricRec& r) {
        if (!r.available) return std::string("<td class=\"n\">-</td>");
        char b[160]; const char* cls = r.verdict == (int)adapt::Verdict::Better ? "b" : r.verdict == (int)adapt::Verdict::Worse ? "w" : "n";
        snprintf(b, sizeof b, "<td class=\"%s\">%.1f &rarr; %.1f (%s)</td>", cls, r.before, r.after, vname(r.verdict)); return std::string(b);
    };
    for (auto it = v.rbegin(); it != v.rend(); ++it) {
        char b[160];
        h += "<tr><td>" + dateStr(it->unixTime) + "</td><td>" + esc(it->tier) + "</td><td>" + esc(it->mode) + "</td>";
        snprintf(b, sizeof b, "<td>%.0f</td><td>%u</td>", it->durationSec / 60.0, it->applied); h += b;
        h += cell(it->ram) + cell(it->mem) + cell(it->disk);
        if (it->benchOk) { snprintf(b, sizeof b, "<td class=\"%s\">CPU %+.1f%%, memory %+.1f%% (%s)</td>", it->benchVerdict == (int)adapt::Verdict::Better ? "b" : it->benchVerdict == (int)adapt::Verdict::Worse ? "w" : "n", it->benchCpuPct, it->benchMemPct, vname(it->benchVerdict)); h += b; }
        else h += "<td class=\"n\">-</td>";
        h += "</tr>";
    }
    h += "</table><p class=\"n\">Generated by QUADREST " + esc(version) + ". Before and after are different moments on a live PC; QUADREST reports no improvement unless it is larger than the measurement noise. No program names are stored in this report.</p></body></html>";
    return h;
}

} // namespace quadrest::reports
