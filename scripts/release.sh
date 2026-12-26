#!/usr/bin/env bash
# QUADREST - one command from source to a publishable installer (Linux, WSL, or macOS with brew: mingw-w64 nsis).
#   bash scripts/release.sh            real release  -> dist/QUADREST-Setup-<version>.exe   (uses / creates keys/vendor_private.pem)
#   bash scripts/release.sh --demo     throw-away key + a 30-day DEMO license so you can try Premium; NEVER publish a demo build
# Optional environment:
#   QUADREST_KEYDIR      where the signing key lives (default ./keys). BACK IT UP and keep it private.
#   QUADREST_PFX         path to the Authenticode PFX/PKCS#12 certificate (required for real releases).
#   QUADREST_PFX_PASSWORD password for QUADREST_PFX.
#   QUADREST_SIGN_URL    optional publisher URL embedded in the signature.
#   QUADREST_TIMESTAMP_URL optional RFC 3161-compatible timestamp service.
set -euo pipefail
cd "$(dirname "$0")/.."
DEMO=0; [ "${1:-}" = "--demo" ] && DEMO=1
VERSION=$(grep -oP 'project\(QUADREST VERSION \K[0-9.]+' CMakeLists.txt)
KEYDIR="${QUADREST_KEYDIR:-keys}"; [ $DEMO = 1 ] && KEYDIR="${QUADREST_KEYDIR:-keys-demo}"
need() { command -v "$1" >/dev/null 2>&1 || { echo "Missing tool: $1  ->  $2"; exit 1; }; }
need x86_64-w64-mingw32-g++ "sudo apt install g++-mingw-w64-x86-64-posix"
need x86_64-w64-mingw32-windres "sudo apt install binutils-mingw-w64-x86-64"
need makensis "sudo apt install nsis"
need python3 "sudo apt install python3 python3-pip"
PFX="${QUADREST_PFX:-}"
PFX_PASSWORD="${QUADREST_PFX_PASSWORD:-}"

sign_pe() {
  local input="$1"
  local output="$2"
  [ -n "$PFX" ] || return 0
  need osslsigncode "sudo apt install osslsigncode"
  [ -f "$PFX" ] || { echo "Missing Windows signing certificate: $PFX"; exit 1; }
  local signed="${input}.signed"
  local -a password_args=()
  [ -z "$PFX_PASSWORD" ] || password_args=(-pass "$PFX_PASSWORD")
  osslsigncode sign \
    -pkcs12 "$PFX" \
    "${password_args[@]}" \
    -n "QUADREST" \
    -i "${QUADREST_SIGN_URL:-https://github.com}" \
    -ts "${QUADREST_TIMESTAMP_URL:-http://timestamp.digicert.com}" \
    -in "$input" -out "$signed"
  mv "$signed" "$output"
  if command -v osslsigncode >/dev/null 2>&1; then
    osslsigncode verify -in "$output" >/dev/null
  fi
}

need g++ "sudo apt install g++"
python3 -c "import cryptography" 2>/dev/null || pip install --quiet cryptography --break-system-packages 2>/dev/null || pip install --quiet cryptography

echo "== 1/5 unit tests (OS-independent logic)"
mkdir -p build dist "$KEYDIR"
for t in adaptive optimizer saas phase5 relief remote health intelligence gpu_match; do
  g++ -std=c++20 -pthread -Iengine -Itests/unit "tests/unit/test_$t.cpp" -o "build/test_$t" && "./build/test_$t" | tail -1
done

echo "== 2/5 signing key (needed only for fleet/enterprise policies)"
if [ ! -f "$KEYDIR/vendor_private.pem" ]; then
  python3 scripts/issue_license.py keygen --out "$KEYDIR/vendor_private.pem" >/dev/null
  echo "   NEW signing key created in $KEYDIR/ - BACK IT UP NOW. Without it you can never issue keys that work with this build."
fi
python3 scripts/issue_license.py pubkey --key "$KEYDIR/vendor_private.pem" --out engine/saas/vendor_key.h

echo "== 3/5 resources + exe"
CXXFLAGS="-std=c++20 -O2 -Wall -Wextra -DUNICODE -D_UNICODE -DNOMINMAX -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -Iengine -Idesktop"
x86_64-w64-mingw32-windres desktop/app.rc -O coff -o build/app_res.o
x86_64-w64-mingw32-g++ $CXXFLAGS -municode -mwindows -static -static-libgcc -static-libstdc++ \
  desktop/main.cpp engine/core/logger.cpp engine/core/config.cpp engine/platform/os_info.cpp engine/telemetry/monitor.cpp engine/telemetry/export_json.cpp \
  engine/providers/nvml_provider.cpp engine/providers/lhm_wmi_provider.cpp engine/providers/amd_adl_provider.cpp engine/cpu/topology.cpp \
  engine/intelligence/process_sampler.cpp engine/intelligence/adapter.cpp engine/adaptive/hardware_detect.cpp engine/optimizer/win_backend.cpp engine/saas/win_saas.cpp \
  build/app_res.o -o build/QUADREST.exe \
  -lpdh -ldxgi -lpsapi -lpowrprof -ladvapi32 -lwbemuuid -lole32 -loleaut32 -luuid -lbcrypt -luser32 -lgdi32 -lcomdlg32 -lshell32 -ldwmapi -lws2_32 -liphlpapi
x86_64-w64-mingw32-strip build/QUADREST.exe 2>/dev/null || true
x86_64-w64-mingw32-objcopy --only-keep-debug build/QUADREST.exe build/QUADREST.exe.debug 2>/dev/null || true

if [ -n "$PFX" ]; then
  echo "== 3.1/5 Authenticode signing (application)"
  sign_pe build/QUADREST.exe build/QUADREST.exe
  cp build/QUADREST.exe dist/QUADREST.exe
elif [ $DEMO = 0 ]; then
  echo "ERROR: Real release requires QUADREST_PFX (Authenticode code-signing certificate)." >&2
  echo "Set QUADREST_PFX=/path/certificate.pfx and optionally QUADREST_PFX_PASSWORD." >&2
  exit 1
else
  echo "WARNING: Demo build is unsigned and must not be published." >&2
fi

echo "== 4/5 installer"
OUT="dist/QUADREST-Setup-$VERSION.exe"; [ $DEMO = 1 ] && OUT="dist/QUADREST-Setup-$VERSION-DEMO.exe"
makensis -V2 -DVERSION="$VERSION" -DEXE="../build/QUADREST.exe" -DOUTFILE="../$OUT" installer/quadrest.nsi
if [ -n "$PFX" ]; then
  echo "== 4.1/5 Authenticode signing (installer)"
  sign_pe "$OUT" "$OUT"
fi

echo "== 5/5 done"
( cd dist && sha256sum "$(basename "$OUT")" | tee "$(basename "$OUT").sha256" )
echo "Installer: $OUT"
