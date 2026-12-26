@echo off
REM Build QUADREST (Windows). Run from "x64 Native Tools Command Prompt for VS".
if not exist build mkdir build
rc /nologo /fo build\app.res desktop\app.rc
cl /nologo /std:c++20 /EHsc /O2 /W3 /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /D_WIN32_WINNT=0x0A00 /DWINVER=0x0A00 /Iengine ^
  desktop\main.cpp ^
  engine\core\logger.cpp engine\core\config.cpp engine\platform\os_info.cpp ^
  engine\telemetry\monitor.cpp engine\telemetry\export_json.cpp ^
  engine\providers\nvml_provider.cpp engine\providers\lhm_wmi_provider.cpp engine\providers\amd_adl_provider.cpp ^
  engine\cpu\topology.cpp engine\intelligence\process_sampler.cpp engine\intelligence\adapter.cpp ^
  engine\adaptive\hardware_detect.cpp engine\optimizer\win_backend.cpp engine\saas\win_saas.cpp ^
  /Fo:build\ /Fe:build\quadrest.exe /link /SUBSYSTEM:WINDOWS bcrypt.lib ws2_32.lib iphlpapi.lib build\app.res
if errorlevel 1 ( echo BUILD FAILED & exit /b 1 )
echo.
echo OK - run build\quadrest.exe
REM Optional tests (compile & run individually):
REM cl /nologo /std:c++20 /EHsc /Iengine tests\unit\test_os_detect.cpp engine\platform\os_info.cpp /Fe:build\test_os_detect.exe ^&^& build\test_os_detect.exe
