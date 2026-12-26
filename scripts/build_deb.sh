#!/usr/bin/env bash
# Builds dist/quadrest_<version>_<arch>.deb. Needs: g++ pkg-config libgtk-3-dev dpkg-dev
set -euo pipefail
cd "$(dirname "$0")/.."
V=$(grep -oP 'project\(QUADREST VERSION \K[0-9.]+' CMakeLists.txt); A=$(dpkg --print-architecture); P=$(mktemp -d)
chmod 755 "$P"; mkdir -p "$P/DEBIAN" "$P/usr/bin" "$P/usr/share/applications" dist
g++ -std=c++20 -O2 -s -pthread -Iengine desktop_linux/main.cpp engine/core/{logger,config}.cpp engine/platform/{os_info,linux_hardware}.cpp \
  engine/telemetry/{monitor,monitor_linux,export_json}.cpp -o "$P/usr/bin/quadrest" $(pkg-config --cflags --libs gtk+-3.0)
printf 'Package: quadrest\nVersion: %s\nArchitecture: %s\nMaintainer: Yuvraj\nDepends: libc6, libstdc++6, libgtk-3-0 | libgtk-3-0t64\nDescription: QUADREST system monitor\n' "$V" "$A" > "$P/DEBIAN/control"
printf '[Desktop Entry]\nType=Application\nName=QUADREST\nExec=quadrest\nIcon=utilities-system-monitor\nCategories=System;Monitor;\n' > "$P/usr/share/applications/quadrest.desktop"
dpkg-deb --root-owner-group --build "$P" "dist/quadrest_${V}_${A}.deb"
rm -rf "$P"
