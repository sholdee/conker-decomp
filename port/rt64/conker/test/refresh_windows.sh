#!/bin/bash
# refresh_windows.sh: builds refresh_windows.exe in the port's Windows container (port/toolchain/windows/run.sh) into
# port/build/refresh-windows. Then the self-test of its calculation runs under Wine. The measurement itself
# needs real Windows with a display: Wine is no proof for Windows.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); repo=$(cd "$here/../../../.." && pwd); out=$repo/port/build/refresh-windows
mkdir -p "$out"; cd "$repo"
port/toolchain/windows/run.sh x86_64-w64-mingw32-clang++ -std=c++20 -O2 -Wall -Wextra -static -s "$here/refresh_windows.cpp" \
    -o "$out/refresh_windows.exe" -ldxgi -ldwmapi -luser32
port/toolchain/windows/run.sh wine "$out/refresh_windows.exe" --self-test
sha256sum "$out/refresh_windows.exe"
