#!/bin/sh
set -eu
compiler=${1:-cc}
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
scratch=$(mktemp -d "${TMPDIR:-/tmp}/lilygo-platform.XXXXXX")
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
for k230 in 0 1; do
    for drm in 0 1; do
        "$compiler" -std=c99 -Wall -Wextra -Werror \
            -DLILYGO_UI_PLATFORM_K230="$k230" -DLILYGO_UI_USE_DRM="$drm" \
            "$test_dir/test_platform.c" -o "$scratch/test-platform"
        "$scratch/test-platform"
    done
    "$compiler" -std=c99 -Wall -Wextra -Werror \
        -DLILYGO_UI_PLATFORM_K230="$k230" -DCM0_APP_SIMULATOR=1 \
        "$test_dir/test_platform.c" -o "$scratch/test-platform"
    "$scratch/test-platform"
done
