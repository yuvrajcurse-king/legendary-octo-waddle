#pragma once
// QUADREST Phase 3 - export of analysis results as JSON, schema "quadrest.analysis/1".
// PRIVACY BY DESIGN (this is the payload intended for a future opt-in cloud/SaaS sync): it contains levels, scores,
// trends, machine ids of recommendations and reason CODES only. It never contains program names, window titles, file
// paths, user names, serial numbers or the free-text details shown in the local UI. Unavailable values are null.
#include "intelligence/engine.h"
#include <cstdio>
#include <string>
#include <vector>

namespace quadrest::intel {
namespace jsonw {
inline std::string str(const std::string& s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += (char)c; }
        else if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
        else o += (char)c;
    }
    return o + "\"";
}
inline std::string num(bool ok, double v, const char* fmt = "%.1f") {
    if (!ok) return "null";
    char b[64];
    snprintf(b, sizeof b, fmt, v);
    return b;
}
inline const char* boolean(bool v) { return v ? "true" : "false"; }
inline std::string thermal(const ThermalAssessment& a) {
    if (!a.valid) return "null";
    return std::string("{\"tempC\": ") + num(true, a.tempC) + ", \"slopeCPerMin\": " + num(a.state != ThermalState::Unknown, a.slopeCPerMin, "%.2f") +
           ", \"r2\": " + num(a.state != ThermalState::Unknown, a.r2, "%.2f") + ", \"pressure\": " + num(true, a.pressure, "%.0f") +
           ", \"state\": " + str(thermalStateName(a.state)) + ", \"projectionValid\": " + boolean(a.projectionValid) +
           ", \"minutesToHigh\": " + num(a.projectionValid, a.minutesToHigh, "%.1f") + "}";
}
}

inline std::string analysisToJson(const std::vector<AnalysisResult>& rs, const std::string& appVersion) {
    using namespace jsonw;
    std::string j = "{\n  \"schema\": \"quadrest.analysis/1\",\n  \"app\": \"QUADREST\",\n  \"appVersion\": " + str(appVersion) +
                    ",\n  \"advisoryOnly\": true,\n  \"results\": [";
    for (size_t n = 0; n < rs.size(); ++n) {
        const AnalysisResult& r = rs[n];
        j += std::string(n ? ",\n    " : "\n    ") + "{\"t\": " + str(r.stamp) + ", \"mode\": " + str(modeName(r.mode));
        j += ", \"detection\": {\"enabled\": " + std::string(boolean(r.detectionEnabled)) + ", \"suggested\": " +
             (r.detectionEnabled ? str(modeName(r.stableSuggestion)) : std::string("null")) + ", \"confidence\": " +
             num(r.detectionEnabled, r.detection.confidence, "%.2f") + ", \"reasonCodes\": [";
        if (r.detectionEnabled)
            for (size_t i = 0; i < r.detection.reasons.size(); ++i) j += std::string(i ? ", " : "") + str(r.detection.reasons[i].code);
        j += "]}";
        j += ", \"cpu\": {\"pattern\": " + (r.cpu.valid ? str(loadPatternName(r.cpu.pattern)) : std::string("null")) + ", \"meanPct\": " + num(r.cpu.valid, r.cpu.meanPct) +
             ", \"stddevPct\": " + num(r.cpu.valid, r.cpu.stddevPct) + ", \"imbalance\": " + num(r.cpu.valid, r.cpu.imbalance, "%.2f") +
             ", \"logical\": " + std::to_string(r.cpu.logical) + ", \"physical\": " + (r.cpu.topologyKnown ? std::to_string(r.cpu.physicalCores) : std::string("null")) +
             ", \"busy\": " + std::to_string(r.cpu.busy) + ", \"idle\": " + std::to_string(r.cpu.idle) + ", \"highLoad\": " + std::to_string(r.cpu.highLoad) +
             ", \"reserve\": " + std::to_string(r.cpu.reserve) + ", \"thermalPressure\": " + std::to_string(r.cpu.thermal) +
             ", \"smtContention\": " + num(r.cpu.topologyKnown, r.cpu.smtContention, "%.2f") + ", \"hybrid\": " + boolean(r.cpu.hybrid) + "}";
        j += ", \"thermal\": {\"cpu\": " + thermal(r.cpuThermal) + ", \"gpus\": [";
        for (size_t i = 0; i < r.gpuThermal.size(); ++i) j += std::string(i ? ", " : "") + thermal(r.gpuThermal[i].a);
        j += "]}";
        j += ", \"memory\": {\"level\": " + (r.mem.valid ? str(pressureName(r.mem.level)) : std::string("null")) + ", \"score\": " + num(r.mem.valid, r.mem.score, "%.0f") +
             ", \"availPct\": " + num(r.mem.valid, r.mem.availPct) + ", \"commitPct\": " + num(r.mem.valid, r.mem.commitPct) +
             ", \"availTrendMbPerMin\": " + num(r.mem.trendOk, r.mem.availTrendMbPerMin, "%.0f") + ", \"reasonCodes\": [";
        for (size_t i = 0; i < r.mem.reasonCodes.size(); ++i) j += std::string(i ? ", " : "") + str(r.mem.reasonCodes[i]);
        j += "]}";
        j += ", \"recommendations\": [";
        for (size_t i = 0; i < r.recs.size(); ++i) {
            const Recommendation& c = r.recs[i];
            j += std::string(i ? ", " : "") + "{\"id\": " + str(c.id) + ", \"severity\": " + str(severityName(c.severity)) + ", \"risk\": " + str(riskName(c.risk)) +
                 ", \"reversible\": " + boolean(c.reversible) + ", \"actionable\": " + boolean(c.actionable) + "}";
        }
        j += "]}";
    }
    j += "\n  ]\n}\n";
    return j;
}

} // namespace quadrest::intel
