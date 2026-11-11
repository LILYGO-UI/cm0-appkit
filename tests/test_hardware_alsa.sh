#!/bin/sh
set -eu
sdk_root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cxx=${1:-c++}
build_dir=$(mktemp -d "${TMPDIR:-/tmp}/lilygo-hardware-alsa.XXXXXX")
trap 'rm -rf "$build_dir"' EXIT HUP INT TERM
"$cxx" -std=c++17 -Wall -Wextra -Wpedantic -UNDEBUG \
    -DLILYGO_UI_HARDWARE_HAS_ALSA=1 \
    -I"$sdk_root/tests/hardware_stubs" -I"$sdk_root/include" \
    "$sdk_root/tests/test_hardware_alsa.cpp" "$sdk_root/src/hardware.cpp" \
    -o "$build_dir/test-hardware-alsa"
"$build_dir/test-hardware-alsa"
