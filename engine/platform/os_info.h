#pragma once
// QUADREST - cross-platform operating system identity (detected at runtime, never hardcoded).
#include <cstdint>
#include <string>

namespace quadrest::platform {

enum class OsKind { Unknown, Windows, Linux };

struct OsInfo {
    OsKind kind = OsKind::Unknown;
    std::string osName;          // "Windows 11", "Ubuntu", "Kali GNU/Linux"
    std::string distroId;        // windows / ubuntu / kali / debian / fedora / arch / ...
    std::string distroName;      // NAME from os-release, or Windows product name
    std::string prettyName;      // PRETTY_NAME / full Windows name
    std::string version;         // VERSION or display version (e.g. 24H2 / 2026.3)
    std::string versionId;       // VERSION_ID / build-based version
    std::string versionCodename; // VERSION_CODENAME
    std::string buildNumber;     // Windows build number, empty on Linux
    std::string edition;         // Windows edition (Pro/Home/Server) or distro variant
    std::string kernelVersion;   // uname -r / Windows kernel build
    std::string kernelName;      // Linux / Windows NT
    std::string arch;            // x86_64, aarch64, x64, ARM64
    std::string hostname;
    // Key used to pick a local logo asset / vector icon. Never a Windows key on Linux.
    std::string logoKey;         // windows-11, windows-10, windows-generic, ubuntu, kali, debian,
                                 // fedora, arch, linuxmint, manjaro, opensuse, pop, zorin,
                                 // elementary, mxlinux, antix, linuxlite, alpine, raspberrypi, linux-generic

    std::string displayName() const;   // best human name for UI
    std::string displayVersion() const;
    std::string shortLine() const;     // "Kali GNU/Linux 2026.3 (x86_64)"
};

OsInfo detectOsInfo();

// Maps an os-release ID / ID_LIKE to a logo key. Exposed for tests.
std::string logoKeyForLinuxId(const std::string& id, const std::string& idLike);
std::string logoKeyForWindows(uint32_t buildNumber);
std::string displayNameForLogoKey(const std::string& logoKey);
bool isLinuxArm(const std::string& arch);

} // namespace quadrest::platform
