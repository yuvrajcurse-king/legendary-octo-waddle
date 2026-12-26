#include "telemetry/export_json.h"
#include "core/util.h"

#include <cstdio>

namespace quadrest {
namespace {

std::string esc(const std::wstring& w) {
    std::string in = toUtf8(w), o = "\"";
    for (unsigned char c : in) {
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
                else o += (char)c;
        }
    }
    return o + "\"";
}
std::string escA(const std::string& s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += (char)c; }
        else if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
        else o += (char)c;
    }
    return o + "\"";
}
// number-or-null
std::string num(bool ok, double v, const char* fmt = "%.1f") {
    if (!ok) return "null";
    char b[64];
    snprintf(b, sizeof b, fmt, v);
    return b;
}

} // namespace

std::string sessionToJson(const HardwareInfo& hw, const std::vector<Snapshot>& samples, const std::string& appVersion) {
    std::string j = "{\n  \"schema\": \"quadrest.session/1\",\n  \"app\": \"QUADREST\",\n  \"appVersion\": " + escA(appVersion) + ",\n";
    j += "  \"hardware\": {\n    \"os\": " + esc(hw.os) + ",\n    \"cpu\": " + esc(hw.cpuName) + ",\n";
    j += "    \"physicalCores\": " + std::to_string(hw.physicalCores) + ", \"logicalCores\": " + std::to_string(hw.logicalCores) + ",\n";
    j += "    \"ramBytes\": " + std::to_string(hw.ramTotal) + ",\n    \"gpus\": [";
    for (size_t i = 0; i < hw.gpus.size(); ++i) {
        const auto& g = hw.gpus[i];
        j += std::string(i ? ", " : "") + "{\"index\": " + std::to_string(i) + ", \"name\": " + esc(g.name) + ", \"vendor\": " + esc(g.vendor) +
             ", \"vendorId\": " + std::to_string(g.vendorId) + ", \"dedicatedVramBytes\": " + std::to_string(g.dedicatedVram) +
             ", \"integratedLikely\": " + (g.integratedLikely ? "true" : "false") + "}";
    }
    j += "]\n  },\n  \"samples\": [";
    for (size_t n = 0; n < samples.size(); ++n) {
        const Snapshot& s = samples[n];
        j += std::string(n ? ",\n    " : "\n    ") + "{\"t\": " + escA(s.timestamp);
        j += ", \"cpu\": {\"totalPct\": " + num(true, s.cpuTotal) + ", \"clockMhz\": " + num(s.cpuClockOk, s.cpuMhz, "%.0f") +
             ", \"tempC\": " + num(s.cpuTempOk, s.cpuTempC) + ", \"tempSource\": " + (s.cpuTempOk ? esc(s.cpuTempSrc) : std::string("null")) + "}";
        j += ", \"memory\": {\"loadPct\": " + num(true, s.ramLoadPct, "%.0f") + ", \"usedBytes\": " + std::to_string(s.ramTotal - s.ramAvail) +
             ", \"commitBytes\": " + std::to_string(s.commitUsed) + ", \"pagefilePct\": " + num(s.pagefileOk, s.pagefilePct) + "}";
        j += ", \"disk\": {\"activePct\": " + num(s.diskOk, s.diskActivePct) + ", \"readBps\": " + num(s.diskOk, s.diskReadBps, "%.0f") +
             ", \"writeBps\": " + num(s.diskOk, s.diskWriteBps, "%.0f") + ", \"latencyMs\": " + num(s.diskOk, s.diskLatencyMs, "%.3f") + "}";
        j += ", \"primaryGpu\": " + (s.primaryGpu >= 0 ? std::to_string(s.primaryGpu) : std::string("null")) + ", \"gpus\": [";
        for (size_t i = 0; i < s.gpus.size(); ++i) {
            const GpuSample& g = s.gpus[i];
            j += std::string(i ? ", " : "") + "{\"index\": " + std::to_string(g.index) + ", \"source\": " + esc(g.source) +
                 ", \"utilPct\": " + num(g.utilOk, g.utilPct) + ", \"vramUsedBytes\": " + (g.vramOk ? std::to_string(g.vramUsed) : std::string("null")) +
                 ", \"vramTotalBytes\": " + (g.vramTotal ? std::to_string(g.vramTotal) : std::string("null")) +
                 ", \"sharedUsedBytes\": " + (g.sharedOk ? std::to_string(g.sharedUsed) : std::string("null")) +
                 ", \"tempC\": " + num(g.tempOk, g.tempC) + ", \"powerW\": " + num(g.powerOk, g.powerW) +
                 ", \"clockMhz\": " + num(g.clockOk, g.clockMhz, "%.0f") + ", \"fanPct\": " + num(g.fanOk, g.fanPct, "%.0f") + "}";
        }
        j += "]}";
    }
    j += "\n  ]\n}\n";
    return j;
}

} // namespace quadrest
