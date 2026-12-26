#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
OUT="${1:-build/win64}"
mkdir -p "$OUT"
CXX=x86_64-w64-mingw32-g++
WINDRES=x86_64-w64-mingw32-windres
COMMON=(-std=c++20 -O2 -municode -static -static-libgcc -static-libstdc++ -DUNICODE -D_UNICODE -DNOMINMAX -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -Iengine)
echo "[1/3] Compile resources..."
$WINDRES desktop/app.rc -O coff -o "$OUT/app.res"
echo "[2/3] Compile and link..."
$CXX "${COMMON[@]}" \
  desktop/main.cpp \
  engine/core/logger.cpp engine/core/config.cpp engine/platform/os_info.cpp \
  engine/telemetry/monitor.cpp engine/telemetry/export_json.cpp \
  engine/providers/nvml_provider.cpp engine/providers/lhm_wmi_provider.cpp engine/providers/amd_adl_provider.cpp \
  engine/cpu/topology.cpp engine/intelligence/process_sampler.cpp engine/intelligence/adapter.cpp \
  engine/adaptive/hardware_detect.cpp engine/optimizer/win_backend.cpp engine/saas/win_saas.cpp \
  "$OUT/app.res" \
  -o "$OUT/quadrest.exe" \
  -lpdh -ldxgi -lpsapi -lpowrprof -ladvapi32 -lwbemuuid -lole32 -loleaut32 -luuid -lbcrypt -lws2_32 -liphlpapi -luser32 -lgdi32 -lcomdlg32 -lshell32 -ldwmapi -lcomctl32 -lsetupapi -lntdll
echo "[3/3] Done: $OUT/quadrest.exe"
ls -lh "$OUT/quadrest.exe"
