#!/bin/sh
set -eu
if [ "$#" -lt 1 ] || [ "$#" -gt 2 ]; then
    echo "Usage: $0 LVGL_SOURCE_DIR [C_COMPILER]" >&2
    exit 2
fi
lvgl_source=$1
compiler=${2:-cc}
test_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
scratch=$(mktemp -d "${TMPDIR:-/tmp}/lilygo-drm-staging.XXXXXX")
trap 'rm -rf "$scratch"' EXIT HUP INT TERM
driver=src/drivers/display/drm/lv_linux_drm.c
mkdir -p "$scratch/source/$(dirname "$driver")"
cp "$lvgl_source/$driver" "$scratch/source/$driver"
cp "$lvgl_source/${driver%.c}.h" "$scratch/source/${driver%.c}.h"
for patch_name in drm-plane-rotation-reset drm-staging drm-scanout; do
    profile_patch="$test_dir/../patches/lvgl-9.5.0-$patch_name.patch"
    if patch --batch --silent --reverse --dry-run -p1 -d "$scratch/source" < "$profile_patch" >/dev/null 2>&1; then
        patch --batch --silent --reverse -p1 -d "$scratch/source" < "$profile_patch"
    fi
done
for patch_name in drm-recovery drm-software-rotation drm-scanout drm-staging drm-plane-rotation-reset; do
    patch_file="$test_dir/../patches/lvgl-9.5.0-$patch_name.patch"
    if patch --batch --silent --forward --dry-run -p1 -d "$scratch/source" < "$patch_file" >/dev/null 2>&1; then
        patch --batch --silent --forward -p1 -d "$scratch/source" < "$patch_file"
    else
        patch --batch --silent --reverse --dry-run -p1 -d "$scratch/source" < "$patch_file" >/dev/null
    fi
done
extract_function() {
    awk -v declaration="$2" '
        $0 == declaration { copying = 1; found = 1 }
        copying { print }
        copying && /^}/ { exit }
        END { if (!found) exit 1 }
    ' "$1"
}
extract_function "$scratch/source/$driver" 'static void drm_flush(lv_display_t * disp, const lv_area_t * area, uint8_t * px_map)' > "$scratch/flush.inc"
extract_function "$scratch/source/$driver" 'static void drm_dmabuf_set_active_buf(lv_event_t * event)' > "$scratch/active.inc"
"$compiler" -std=c99 -Wall -Wextra -Werror -I "$scratch" \
    "$test_dir/test_drm_staging.c" -o "$scratch/test-staging"
"$scratch/test-staging"
extract_function "$scratch/source/$driver" 'static int drm_dmabuf_set_plane(drm_dev_t * drm_dev, drm_buffer_t * buf)' > "$scratch/commit.inc"
"$compiler" -std=c99 -Wall -Wextra -Werror -I "$scratch" \
    "$test_dir/test_drm_plane_rotation.c" -o "$scratch/test-plane-rotation"
"$scratch/test-plane-rotation"

extract_function "$scratch/source/$driver" 'static void drm_flush_wait(lv_display_t * disp)' > "$scratch/wait.inc"
"$compiler" -std=c99 -Wall -Wextra -Werror -I "$scratch" "$test_dir/test_drm_flip_wait.c" -o "$scratch/test-wait"
"$scratch/test-wait"
