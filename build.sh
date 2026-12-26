#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
BUILD_DIR="${BUILD_DIR:-build/linux}"
mkdir -p "$BUILD_DIR"
cmake -S . -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release
cmake --build "$BUILD_DIR" -j"$(nproc)"
echo
echo "Built:"
echo "  $BUILD_DIR/quadrest_detect   - prints detected OS/hardware info"
echo "  $BUILD_DIR/quadrest_monitor  - samples CPU/RAM/disk/GPU once"
echo "  $BUILD_DIR/test_os_detect    - OS detection unit tests"
echo
echo "Run: $BUILD_DIR/quadrest_detect"
