#include "platform/os_info.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <unordered_map>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <sys/utsname.h>
#include <unistd.h>
#endif

namespace quadrest::platform {
namespace {

std::string trim(std::string s) {
    while (!s.empty() && (unsigned char)s.front() <= ' ') s.erase(s.begin());
    while (!s.empty() && (unsigned char)s.back() <= ' ') s.pop_back();
    return s;
}
std::string lower(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}
std::string unquote(std::string s) {
    s = trim(std::move(s));
    if (s.size() >= 2 && ((s.front() == '"' && s.back() == '"') || (s.front() == '\'' && s.back() == '\'')))
        s = s.substr(1, s.size() - 2);
    return s;
}

std::unordered_map<std::string, std::string> parseOsRelease(const std::string& text) {
    std::unordered_map<std::string, std::string> m;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = trim(line.substr(0, eq));
        const std::string v = unquote(line.substr(eq + 1));
        if (!k.empty()) m[k] = v;
    }
    return m;
}

std::string readFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

struct IdMap { const char* id; const char* logo; };
static const IdMap kIdMap[] = {
    {"kali", "kali"},
    {"ubuntu", "ubuntu"},
    {"debian", "debian"},
    {"fedora", "fedora"},
    {"arch", "arch"},
    {"manjaro", "manjaro"},
    {"linuxmint", "linuxmint"},
    {"mint", "linuxmint"},
    {"opensuse-tumbleweed", "opensuse"},
    {"opensuse-leap", "opensuse"},
    {"opensuse", "opensuse"},
    {"suse", "opensuse"},
    {"pop", "pop"},
    {"zorin", "zorin"},
    {"elementary", "elementary"},
    {"mx", "mxlinux"},
    {"antix", "antix"},
    {"linuxlite", "linuxlite"},
    {"alpine", "alpine"},
    {"raspbian", "raspberrypi"},
    {"raspberrypi", "raspberrypi"},
    {"rhel", "fedora"},
    {"centos", "fedora"},
    {"rocky", "fedora"},
    {"almalinux", "fedora"},
    {"endeavouros", "arch"},
    {"garuda", "arch"},
    {"blackarch", "arch"},
    {"parrot", "debian"},
};

std::string pickId(const std::string& id, const std::string& idLike) {
    auto match = [](const std::string& token) -> std::string {
        for (const auto& e : kIdMap) if (token == e.id) return e.logo;
        return {};
    };
    std::string t = lower(trim(id));
    if (!t.empty()) {
        if (auto m = match(t); !m.empty()) return m;
    }
    // walk ID_LIKE tokens
    std::istringstream ss(lower(idLike));
    std::string tok;
    while (ss >> tok) {
        if (auto m = match(tok); !m.empty()) return m;
    }
    // unknown but real linux
    if (!t.empty()) return "linux-generic";
    return "linux-generic";
}

} // namespace

std::string logoKeyForLinuxId(const std::string& id, const std::string& idLike) {
    return pickId(id, idLike);
}

std::string logoKeyForWindows(uint32_t buildNumber) {
    if (buildNumber >= 22000) return "windows-11";
    if (buildNumber > 0) return "windows-10";
    return "windows-generic";
}

std::string displayNameForLogoKey(const std::string& logoKey) {
    if (logoKey == "windows-11") return "Windows 11";
    if (logoKey == "windows-10") return "Windows 10";
    if (logoKey == "windows-generic") return "Windows";
    if (logoKey == "kali") return "Kali Linux";
    if (logoKey == "ubuntu") return "Ubuntu";
    if (logoKey == "debian") return "Debian";
    if (logoKey == "fedora") return "Fedora";
    if (logoKey == "arch") return "Arch Linux";
    if (logoKey == "manjaro") return "Manjaro";
    if (logoKey == "linuxmint") return "Linux Mint";
    if (logoKey == "opensuse") return "openSUSE";
    if (logoKey == "pop") return "Pop!_OS";
    if (logoKey == "zorin") return "Zorin OS";
    if (logoKey == "elementary") return "elementary OS";
    if (logoKey == "mxlinux") return "MX Linux";
    if (logoKey == "antix") return "antiX";
    if (logoKey == "linuxlite") return "Linux Lite";
    if (logoKey == "alpine") return "Alpine Linux";
    if (logoKey == "raspberrypi") return "Raspberry Pi OS";
    if (logoKey == "linux-generic") return "Linux";
    return "Unknown OS";
}

bool isLinuxArm(const std::string& arch) {
    std::string a = lower(arch);
    return a.find("arm") != std::string::npos || a.find("aarch") != std::string::npos;
}

std::string OsInfo::displayName() const {
    if (kind == OsKind::Windows) {
        if (!prettyName.empty()) return prettyName;
        if (!osName.empty()) return osName;
        return "Windows";
    }
    if (kind == OsKind::Linux) {
        if (!prettyName.empty()) return prettyName;
        if (!distroName.empty()) return distroName;
        if (!osName.empty()) return osName;
        return "Linux";
    }
    return "Unknown OS";
}

std::string OsInfo::displayVersion() const {
    if (kind == OsKind::Windows) {
        std::string v = version;
        if (!buildNumber.empty()) {
            if (!v.empty()) v += " (build " + buildNumber + ")";
            else v = "build " + buildNumber;
        }
        return v.empty() ? std::string("Not available") : v;
    }
    if (!versionId.empty()) return versionId;
    if (!version.empty()) return version;
    return "Not available";
}

std::string OsInfo::shortLine() const {
    std::string s = displayName();
    const std::string v = displayVersion();
    if (!v.empty() && v != "Not available") s += " " + v;
    if (!arch.empty()) s += " (" + arch + ")";
    return s;
}

#if defined(_WIN32)
namespace {

std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
std::wstring regString(HKEY root, const wchar_t* sub, const wchar_t* name) {
    wchar_t buf[256];
    DWORD size = sizeof(buf);
    if (RegGetValueW(root, sub, name, RRF_RT_REG_SZ, nullptr, buf, &size) == ERROR_SUCCESS) return buf;
    return L"";
}
std::string winArch() {
    using IsWow64Process2Fn = BOOL(WINAPI*)(HANDLE, USHORT*, USHORT*);
    auto fn = reinterpret_cast<IsWow64Process2Fn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "IsWow64Process2")));
    if (fn) {
        USHORT proc = 0, nat = 0;
        if (fn(GetCurrentProcess(), &proc, &nat)) {
            if (nat == 0xAA64) return "ARM64";
            if (nat == IMAGE_FILE_MACHINE_AMD64) return "x64";
            if (nat == IMAGE_FILE_MACHINE_I386) return "x86";
        }
    }
    SYSTEM_INFO si{};
    GetNativeSystemInfo(&si);
    if (si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64) return "x64";
    if (si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64) return "ARM64";
    if (si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_INTEL) return "x86";
    return "unknown";
}
std::string winEdition() {
    std::string ed = wideToUtf8(regString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"EditionID"));
    if (!ed.empty()) return ed;
    return wideToUtf8(regString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"ProductName"));
}
std::string hostname() {
    wchar_t buf[MAX_COMPUTERNAME_LENGTH + 1] = {};
    DWORD n = (DWORD)std::size(buf);
    if (GetComputerNameW(buf, &n)) return wideToUtf8(buf);
    return {};
}
} // namespace

OsInfo detectOsInfo() {
    OsInfo o;
    o.kind = OsKind::Windows;
    o.distroId = "windows";
    o.kernelName = "Windows NT";

    using RtlGetVersionFn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
    RTL_OSVERSIONINFOW vi{};
    vi.dwOSVersionInfoSize = sizeof vi;
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    auto fn = nt ? reinterpret_cast<RtlGetVersionFn>(reinterpret_cast<void*>(GetProcAddress(nt, "RtlGetVersion"))) : nullptr;
    uint32_t build = 0;
    if (fn && fn(&vi) == 0) {
        build = (uint32_t)vi.dwBuildNumber;
        o.buildNumber = std::to_string(build);
        o.kernelVersion = std::to_string(vi.dwMajorVersion) + "." + std::to_string(vi.dwMinorVersion) + "." + std::to_string(build);
    }
    const bool win11 = build >= 22000;
    o.osName = win11 ? "Windows 11" : (vi.dwMajorVersion >= 10 ? "Windows 10" : "Windows");
    o.logoKey = logoKeyForWindows(build);

    std::string product = wideToUtf8(regString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"ProductName"));
    const std::string disp = wideToUtf8(regString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"DisplayVersion"));
    const std::string releaseId = wideToUtf8(regString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"ReleaseId"));
    o.version = !disp.empty() ? disp : releaseId;
    o.versionId = o.version;
    o.edition = winEdition();
    o.arch = winArch();
    o.hostname = ::quadrest::platform::hostname();

    // Make the pretty name reflect detected edition/version, not a hardcoded string.
    if (!product.empty()) {
        // ProductName in registry can lag (e.g. says Windows 10 on Win11); normalize major name.
        std::string major = o.osName;
        // Keep edition suffix if present (Pro, Home, Enterprise, Server...)
        std::string suffix;
        const std::string lowerProd = lower(product);
        for (const char* ed : {"pro", "home", "enterprise", "education", "server", "iot", "ltsc"}) {
            if (lowerProd.find(ed) != std::string::npos) { suffix = o.edition; break; }
        }
        o.prettyName = major;
        if (!o.edition.empty()) o.prettyName += " " + o.edition;
        o.distroName = o.prettyName;
    } else {
        o.prettyName = o.osName;
        o.distroName = o.osName;
    }
    return o;
}

#elif defined(__linux__)
namespace {
std::string linuxArch() {
    struct utsname u{};
    if (uname(&u) == 0 && u.machine[0]) return std::string(u.machine);
    return "unknown";
}
std::string linuxKernel() {
    struct utsname u{};
    if (uname(&u) == 0 && u.release[0]) return std::string(u.release);
    return "unknown";
}
std::string linuxKernelName() {
    struct utsname u{};
    if (uname(&u) == 0 && u.sysname[0]) return std::string(u.sysname);
    return "Linux";
}
std::string linuxHost() {
    char buf[256] = {};
    if (gethostname(buf, sizeof(buf) - 1) == 0) return std::string(buf);
    return {};
}
} // namespace

OsInfo detectOsInfo() {
    OsInfo o;
    o.kind = OsKind::Linux;
    o.kernelName = linuxKernelName();
    o.kernelVersion = linuxKernel();
    o.arch = linuxArch();
    o.hostname = linuxHost();

    // Read /etc/os-release (primary) with /usr/lib/os-release fallback.
    std::string content = readFile("/etc/os-release");
    if (content.empty()) content = readFile("/usr/lib/os-release");
    auto m = parseOsRelease(content);

    auto get = [&](const char* k) -> std::string {
        auto it = m.find(k);
        return it == m.end() ? std::string() : it->second;
    };
    o.distroId = lower(get("ID"));
    o.distroName = get("NAME");
    o.prettyName = get("PRETTY_NAME");
    o.version = get("VERSION");
    o.versionId = get("VERSION_ID");
    o.versionCodename = get("VERSION_CODENAME");
    if (o.prettyName.empty()) o.prettyName = o.distroName;
    if (o.prettyName.empty()) o.prettyName = !o.distroId.empty() ? o.distroId : std::string("Linux");
    o.osName = o.prettyName;
    o.logoKey = logoKeyForLinuxId(o.distroId, get("ID_LIKE"));

    // Raspberry Pi OS sometimes reports id=debian/raspbian; prefer pretty name hint.
    const std::string prettyLower = lower(o.prettyName);
    if (o.logoKey == "debian" && (prettyLower.find("raspberry") != std::string::npos)) o.logoKey = "raspberrypi";
    if (o.logoKey == "linux-generic" && prettyLower.find("raspberry") != std::string::npos) o.logoKey = "raspberrypi";
    if (o.logoKey == "debian" && prettyLower.find("kali") != std::string::npos) o.logoKey = "kali";

    // If we still only know it's generic Linux, keep it honest.
    if (o.distroId.empty() && o.distroName.empty()) {
        o.logoKey = "linux-generic";
        o.osName = "Linux";
        o.prettyName = "Linux";
    }
    return o;
}

#else
OsInfo detectOsInfo() {
    OsInfo o;
    o.kind = OsKind::Unknown;
    o.osName = "Unknown OS";
    o.prettyName = "Unknown OS";
    o.logoKey = "linux-generic";
    return o;
}
#endif

} // namespace quadrest::platform
