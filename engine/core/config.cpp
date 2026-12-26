#include "core/config.h"
#include "core/util.h"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <system_error>
#include <unordered_map>

namespace quadrest {
namespace {
std::string narrow(const std::filesystem::path& p) {
#if defined(_WIN32)
    return toUtf8(p.wstring());
#else
    return p.string();
#endif
}
std::string trim(std::string s) {
    while (!s.empty() && (unsigned char)s.front() <= ' ') s.erase(s.begin());
    while (!s.empty() && (unsigned char)s.back() <= ' ') s.pop_back();
    return s;
}
std::unordered_map<std::string, std::unordered_map<std::string, std::string>> parseIni(const std::string& text) {
    std::unordered_map<std::string, std::unordered_map<std::string, std::string>> m;
    std::istringstream in(text);
    std::string line, sec;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        line = trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        if (line.front() == '[' && line.back() == ']') { sec = line.substr(1, line.size() - 2); continue; }
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        m[sec][trim(line.substr(0, eq))] = line.substr(eq + 1);
    }
    return m;
}
std::string readFile(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return {};
    std::ostringstream ss; ss << f.rdbuf(); return ss.str();
}
int getInt(const std::unordered_map<std::string, std::unordered_map<std::string, std::string>>& m, const char* sec, const char* key, int def) {
    auto s = m.find(sec); if (s == m.end()) return def;
    auto k = s->second.find(key); if (k == s->second.end() || k->second.empty()) return def;
    try { return std::stoi(k->second); } catch (...) { return def; }
}
std::wstring getW(const std::unordered_map<std::string, std::unordered_map<std::string, std::string>>& m, const char* sec, const char* key) {
    auto s = m.find(sec); if (s == m.end()) return {};
    auto k = s->second.find(key); if (k == s->second.end()) return {};
    return fromUtf8(k->second);
}
void writeIni(const std::filesystem::path& file, const std::unordered_map<std::string, std::unordered_map<std::string, std::string>>& m) {
    std::ofstream f(file, std::ios::binary | std::ios::trunc);
    if (!f) return;
    // stable order
    const char* sections[] = {"monitoring","logging","intelligence","optimizer","tasks","adaptive","cloud","remote","ui"};
    for (const char* sec : sections) {
        auto it = m.find(sec);
        if (it == m.end()) continue;
        f << "[" << sec << "]\n";
        for (const auto& kv : it->second) f << kv.first << "=" << kv.second << "\n";
        f << "\n";
    }
}
} // namespace

std::filesystem::path Config::appDataDir() {
    std::filesystem::path base;
#if defined(_WIN32)
    wchar_t buf[4096];
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
    if (n > 0 && n < sizeof(buf) / sizeof(buf[0])) base = buf;
    else { std::error_code ec; base = std::filesystem::temp_directory_path(ec); }
    auto dir = base / L"QUADREST";
#else
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    if (xdg && *xdg) base = std::filesystem::path(xdg);
    else {
        const char* home = std::getenv("HOME");
        base = home ? std::filesystem::path(home) / ".config" : std::filesystem::temp_directory_path();
    }
    auto dir = base / "quadrest";
#endif
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir;
}

bool Config::load(const std::filesystem::path& file) {
    file_ = file;
    std::error_code ec;
    const bool exists = std::filesystem::exists(file_, ec);
    const auto m = parseIni(readFile(file_));
    s.intervalMs = std::clamp(getInt(m, "monitoring", "intervalMs", 1000), 250, 60000);
    s.debugLog = getInt(m, "logging", "debug", 0) != 0;
    s.taskMode = std::clamp(getInt(m, "intelligence", "taskMode", 0), 0, 4);
    s.autoDetect = getInt(m, "intelligence", "autoDetect", 0) != 0;
    s.autoRelief = getInt(m, "intelligence", "autoRelief", 0) != 0;
    s.optIdle = getInt(m, "optimizer", "idle", 1) != 0;
    s.optRam = getInt(m, "optimizer", "ram", 1) != 0;
    s.optCache = getInt(m, "optimizer", "cache", 0) != 0;
    s.listGaming = getW(m, "tasks", "gaming");
    s.listCoding = getW(m, "tasks", "coding");
    s.listVideo = getW(m, "tasks", "video");
    s.listHeavy = getW(m, "tasks", "heavy");
    s.listExcluded = getW(m, "tasks", "excluded");
    s.adaptiveInterval = getInt(m, "adaptive", "autoInterval", 1) != 0;
    s.syncConsent = std::clamp(getInt(m, "cloud", "consent", 0), 0, 2);
    s.deviceId = getW(m, "cloud", "deviceId");
    s.remoteEnabled = getInt(m, "remote", "enabled", 0) != 0;
    s.remoteControl = getInt(m, "remote", "control", 1) != 0;
    s.remotePort = std::clamp(getInt(m, "remote", "port", 8765), 1024, 65535);
    s.remotePin = getW(m, "remote", "pin");
    s.theme = std::clamp(getInt(m, "ui", "theme", 0), 0, 4);
    s.alerts = getInt(m, "ui", "alerts", 1) != 0;
    s.trayClose = getInt(m, "ui", "trayClose", 0) != 0;
    s.onboarded = getInt(m, "ui", "onboarded", 0) != 0;
    return exists;
}

bool Config::save() const {
    if (file_.empty()) return false;
    std::unordered_map<std::string, std::unordered_map<std::string, std::string>> m;
    auto put = [&](const char* sec, const char* key, const std::string& v) { m[sec][key] = v; };
    auto putB = [&](const char* sec, const char* key, bool v) { put(sec, key, v ? "1" : "0"); };
    auto putW = [&](const char* sec, const char* key, const std::wstring& v) { put(sec, key, toUtf8(v)); };
    put("monitoring", "intervalMs", std::to_string(s.intervalMs));
    putB("logging", "debug", s.debugLog);
    put("intelligence", "taskMode", std::to_string(s.taskMode));
    putB("intelligence", "autoDetect", s.autoDetect);
    putB("intelligence", "autoRelief", s.autoRelief);
    putB("optimizer", "idle", s.optIdle);
    putB("optimizer", "ram", s.optRam);
    putB("optimizer", "cache", s.optCache);
    putW("tasks", "gaming", s.listGaming);
    putW("tasks", "coding", s.listCoding);
    putW("tasks", "video", s.listVideo);
    putW("tasks", "heavy", s.listHeavy);
    putW("tasks", "excluded", s.listExcluded);
    putB("adaptive", "autoInterval", s.adaptiveInterval);
    put("cloud", "consent", std::to_string(s.syncConsent));
    if (!s.deviceId.empty()) putW("cloud", "deviceId", s.deviceId);
    putB("remote", "enabled", s.remoteEnabled);
    putB("remote", "control", s.remoteControl);
    put("remote", "port", std::to_string(s.remotePort));
    putW("remote", "pin", s.remotePin);
    put("ui", "theme", std::to_string(s.theme));
    putB("ui", "alerts", s.alerts);
    putB("ui", "trayClose", s.trayClose);
    putB("ui", "onboarded", s.onboarded);
    std::error_code ec;
    std::filesystem::create_directories(file_.parent_path(), ec);
    writeIni(file_, m);
    return true;
}

} // namespace quadrest
