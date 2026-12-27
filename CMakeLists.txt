cmake_minimum_required(VERSION 3.20)
project(QUADREST VERSION 0.8.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ---- Cross-platform core (OS detection, config, logging, util) ----
add_library(quadrest_core STATIC
    engine/core/logger.cpp
    engine/core/config.cpp
    engine/platform/os_info.cpp
)
target_include_directories(quadrest_core PUBLIC engine)
if(WIN32)
    target_compile_definitions(quadrest_core PUBLIC UNICODE _UNICODE NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
endif()

# ---- Platform-specific detection / monitoring / optimizer ----
if(WIN32)
    add_library(quadrest_engine STATIC
        engine/telemetry/monitor.cpp
        engine/telemetry/export_json.cpp
        engine/providers/nvml_provider.cpp
        engine/providers/lhm_wmi_provider.cpp
        engine/providers/amd_adl_provider.cpp
        engine/cpu/topology.cpp
        engine/intelligence/process_sampler.cpp
        engine/intelligence/adapter.cpp
        engine/adaptive/hardware_detect.cpp
        engine/optimizer/win_backend.cpp
        engine/saas/win_saas.cpp
    )
    target_include_directories(quadrest_engine PUBLIC engine)
    target_link_libraries(quadrest_engine PUBLIC quadrest_core pdh dxgi psapi powrprof advapi32 wbemuuid ole32 oleaut32 uuid bcrypt ws2_32 iphlpapi)

    add_executable(quadrest WIN32 desktop/main.cpp desktop/app.rc)
    target_link_libraries(quadrest PRIVATE quadrest_engine user32 gdi32 comdlg32 shell32 dwmapi)

    # C ABI DLL consumed by the WPF (C#) frontend via P/Invoke.
    option(QUADREST_BUILD_WPF_DLL "Build QuadrestEngine.dll for WPF frontend" OFF)
    if(QUADREST_BUILD_WPF_DLL)
        add_library(QuadrestEngine SHARED desktop_wpf/engine_api.cpp)
        target_include_directories(QuadrestEngine PRIVATE engine)
        target_link_libraries(QuadrestEngine PRIVATE quadrest_engine user32)
        if(MSVC)
            target_compile_options(QuadrestEngine PRIVATE /W4 /permissive- /utf-8)
        endif()
    endif()

    option(QUADREST_ADS "AdsJumbo banner via WebView2 (MSVC only)" OFF)
    if(QUADREST_ADS AND MSVC)
        include(FetchContent)
        FetchContent_Declare(wv2 URL https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/1.0.2903.40/microsoft.web.webview2.1.0.2903.40.nupkg DOWNLOAD_NAME wv2.zip)
        FetchContent_MakeAvailable(wv2)
        target_include_directories(quadrest PRIVATE ${wv2_SOURCE_DIR}/build/native/include)
        target_link_libraries(quadrest PRIVATE ${wv2_SOURCE_DIR}/build/native/x64/WebView2LoaderStatic.lib version)
        target_compile_definitions(quadrest PRIVATE QUADREST_ADS)
    endif()

    if(MSVC)
        target_compile_options(quadrest_engine PRIVATE /W4 /permissive- /utf-8)
        target_compile_options(quadrest PRIVATE /W4 /permissive- /utf-8)
    elseif(MINGW)
        target_link_options(quadrest PRIVATE -municode -static -static-libgcc -static-libstdc++)
    endif()
else()
    # Linux build: monitoring + OS detection (no Win32 GUI, no Win32 optimizer backend)
    add_library(quadrest_engine_linux STATIC
        engine/telemetry/monitor.cpp
        engine/telemetry/monitor_linux.cpp
        engine/telemetry/export_json.cpp
        engine/platform/linux_hardware.cpp
    )
    target_include_directories(quadrest_engine_linux PUBLIC engine)
    target_link_libraries(quadrest_engine_linux PUBLIC quadrest_core)

    add_executable(quadrest_detect tools/os_detect_cli.cpp)
    target_include_directories(quadrest_detect PRIVATE engine)
    target_link_libraries(quadrest_detect PRIVATE quadrest_engine_linux)

    add_executable(quadrest_monitor tools/monitor_cli.cpp)
    target_include_directories(quadrest_monitor PRIVATE engine)
    target_link_libraries(quadrest_monitor PRIVATE quadrest_engine_linux)
endif()

# ---- Native unit tests for OS-independent logic (build & run on any platform with C++20) ----
enable_testing()
add_executable(test_gpu_match tests/unit/test_gpu_match.cpp)
target_include_directories(test_gpu_match PRIVATE engine)
add_test(NAME gpu_match COMMAND test_gpu_match)

add_executable(test_intelligence tests/unit/test_intelligence.cpp)
target_include_directories(test_intelligence PRIVATE engine)
add_test(NAME intelligence COMMAND test_intelligence)

foreach(t adaptive optimizer saas phase5 relief remote health storage report ads)
    add_executable(test_${t} tests/unit/test_${t}.cpp)
    target_include_directories(test_${t} PRIVATE engine tests/unit)
    add_test(NAME ${t} COMMAND test_${t})
endforeach()
find_package(Threads REQUIRED)
target_link_libraries(test_phase5 PRIVATE Threads::Threads)

# OS detection tests (cross-platform)
add_executable(test_os_detect tests/unit/test_os_detect.cpp engine/platform/os_info.cpp)
target_include_directories(test_os_detect PRIVATE engine)
add_test(NAME os_detect COMMAND test_os_detect)

# Linux desktop window (built only when GTK 3 development files are installed)
if(UNIX AND NOT APPLE)
    find_package(PkgConfig)
    if(PkgConfig_FOUND)
        pkg_check_modules(GTK3 IMPORTED_TARGET gtk+-3.0)
        if(GTK3_FOUND)
            add_executable(quadrest_gtk desktop_linux/main.cpp)
            target_link_libraries(quadrest_gtk PRIVATE quadrest_engine_linux PkgConfig::GTK3)
        endif()
    endif()
endif()
