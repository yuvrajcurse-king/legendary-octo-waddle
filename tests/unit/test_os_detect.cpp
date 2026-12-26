#include "platform/os_info.h"
#include "test_support.h"
#include <iostream>

using namespace quadrest;

static void test_linux_logo_mapping() {
    CHECK(platform::logoKeyForLinuxId("kali", "debian") == "kali");
    CHECK(platform::logoKeyForLinuxId("ubuntu", "debian") == "ubuntu");
    CHECK(platform::logoKeyForLinuxId("debian", "") == "debian");
    CHECK(platform::logoKeyForLinuxId("fedora", "") == "fedora");
    CHECK(platform::logoKeyForLinuxId("arch", "") == "arch");
    CHECK(platform::logoKeyForLinuxId("manjaro", "arch") == "manjaro");
    CHECK(platform::logoKeyForLinuxId("linuxmint", "ubuntu debian") == "linuxmint");
    CHECK(platform::logoKeyForLinuxId("opensuse-leap", "suse opensuse") == "opensuse");
    CHECK(platform::logoKeyForLinuxId("pop", "ubuntu debian") == "pop");
    CHECK(platform::logoKeyForLinuxId("zorin", "ubuntu debian") == "zorin");
    CHECK(platform::logoKeyForLinuxId("elementary", "ubuntu debian") == "elementary");
    CHECK(platform::logoKeyForLinuxId("mx", "debian") == "mxlinux");
    CHECK(platform::logoKeyForLinuxId("antix", "debian") == "antix");
    CHECK(platform::logoKeyForLinuxId("linuxlite", "ubuntu debian") == "linuxlite");
    CHECK(platform::logoKeyForLinuxId("alpine", "") == "alpine");
    CHECK(platform::logoKeyForLinuxId("raspbian", "debian") == "raspberrypi");
    // ID_LIKE fallback
    CHECK(platform::logoKeyForLinuxId("unknownos", "ubuntu debian") == "ubuntu");
    CHECK(platform::logoKeyForLinuxId("unknownos", "arch") == "arch");
    // totally unknown -> generic linux (never windows)
    CHECK(platform::logoKeyForLinuxId("someweirddistro", "") == "linux-generic");
    CHECK(platform::logoKeyForLinuxId("", "") == "linux-generic");
}

static void test_windows_logo_mapping() {
    CHECK(platform::logoKeyForWindows(26100) == "windows-11");
    CHECK(platform::logoKeyForWindows(22000) == "windows-11");
    CHECK(platform::logoKeyForWindows(19045) == "windows-10");
    CHECK(platform::logoKeyForWindows(10240) == "windows-10");
    CHECK(platform::logoKeyForWindows(0) == "windows-generic");
}

static void test_display_names() {
    CHECK(platform::displayNameForLogoKey("kali") == "Kali Linux");
    CHECK(platform::displayNameForLogoKey("windows-11") == "Windows 11");
    CHECK(platform::displayNameForLogoKey("linux-generic") == "Linux");
}

static void test_runtime_detection() {
    auto os = platform::detectOsInfo();
    // We are running on Linux in CI/dev environment; verify it detects Linux and never reports Windows.
    CHECK(os.kind == platform::OsKind::Linux);
    CHECK(!os.osName.empty());
    CHECK(!os.kernelVersion.empty());
    CHECK(!os.arch.empty());
    CHECK(os.logoKey.find("windows") == std::string::npos);
    // On this Kali system, it should identify Kali specifically.
    // (If run on another distro, this still passes the generic Linux checks above.)
    std::cout << "[info] detected osName=" << os.osName << " distroId=" << os.distroId
              << " version=" << os.versionId << " kernel=" << os.kernelVersion
              << " arch=" << os.arch << " logoKey=" << os.logoKey << "\n";
    if (os.distroId == "kali") {
        CHECK(os.logoKey == "kali");
        CHECK(os.prettyName.find("Kali") != std::string::npos);
    }
}

int main() {
    test_linux_logo_mapping();
    test_windows_logo_mapping();
    test_display_names();
    test_runtime_detection();
    std::cout << "test_os_detect: PASS\n";
    return 0;
}
