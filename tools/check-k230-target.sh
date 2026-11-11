#!/bin/sh
# Read-only readiness checks for the T-Display K230 Linux image.
set -u
export LC_ALL=C

usage() {
    cat <<'EOF'
Usage: sh check-k230-target.sh [options]

  --prefix DIR   Installed LILYGO UI prefix (default: /usr)
  --binary FILE  Application to check (default: PREFIX/bin/lilygo-ui-launcher)
  --drm FILE     DRM card used by the application (default: /dev/dri/card0)
  --input FILE   Touch event node; otherwise discover the Goodix touchscreen
  -h, --help     Show this help

Run on the K230 as the user that will run the UI. Checks architecture, board,
display access, touch input, shared fonts and licenses, and the binary's dynamic
dependencies. The ELF loader only lists dependencies; the application is not
started. No files, services, display modes or input grabs are changed.

Exit status: 0 = preflight passed; 1 = readiness failure; 2 = invalid invocation.
A passing preflight still requires an on-device display and interaction test.
EOF
}

invalid() { printf 'Error: %s\n' "$*" >&2; exit 2; }
passed=0
failed=0
pass() { printf 'PASS %s\n' "$*"; passed=$((passed + 1)); }
fail() { printf 'FAIL %s\n' "$*"; failed=$((failed + 1)); }
info() { printf 'INFO %s\n' "$*"; }

prefix=/usr
binary=
drm=/dev/dri/card0
input=
while [ "$#" -gt 0 ]; do
    case "$1" in
        --prefix|--binary|--drm|--input)
            option=$1
            [ "$#" -ge 2 ] || invalid "$option requires a path"
            case "$2" in /*) ;; *) invalid "$option requires an absolute path" ;; esac
            case "$option" in
                --prefix) prefix=${2%/} ;;
                --binary) binary=$2 ;;
                --drm) drm=$2 ;;
                --input) input=$2 ;;
            esac
            shift 2 ;;
        -h|--help) usage; exit 0 ;;
        *) invalid "unknown option: $1" ;;
    esac
done
[ -n "$binary" ] || binary="$prefix/bin/lilygo-ui-launcher"
[ "$(uname -s)" = Linux ] || invalid "run this tool on the K230 Linux target"

machine=$(uname -m)
if [ "$machine" = riscv64 ]; then
    pass "Linux riscv64"
else
    fail "expected riscv64; found $machine"
fi

board=
for tree in /sys/firmware/devicetree/base /proc/device-tree; do
    if [ -r "$tree/model" ]; then
        board=$(tr '\000' ' ' < "$tree/model")
        [ ! -r "$tree/compatible" ] || board="$board $(tr '\000' ' ' < "$tree/compatible")"
        break
    fi
done
case "$board" in
    *K230*|*k230*) pass "K230 device tree: $board" ;;
    *) fail "cannot identify a K230 device tree: ${board:-unavailable}" ;;
esac

if [ -c "$drm" ] && [ -r "$drm" ] && [ -w "$drm" ]; then
    pass "DRM card accessible: $drm"
else
    fail "DRM card needs read/write access: $drm"
fi
card=${drm##*/}
panel_found=0
for connector in /sys/class/drm/"$card"-*; do
    [ -r "$connector/status" ] || continue
    status=$(cat "$connector/status")
    info "${connector##*/}: $status"
    [ "$status" = connected ] || continue
    [ -r "$connector/modes" ] || continue
    if grep -qx '568x1232' "$connector/modes"; then
        panel_found=1
        pass "RM69A10 native mode 568x1232: ${connector##*/}"
    fi
done
[ "$panel_found" -eq 1 ] || fail "no connected 568x1232 DRM mode; check the T-Display RM69A10 DTB"

if [ -z "$input" ]; then
    for event in /sys/class/input/event*; do
        [ -r "$event/device/name" ] || continue
        name=$(cat "$event/device/name")
        case "$name" in
            *goodix*|*Goodix*|*GT9895*|*gt9895*)
                candidate="/dev/input/${event##*/}"
                if [ -c "$candidate" ] && [ -r "$candidate" ]; then
                    input=$candidate
                    info "Touch controller: $name"
                    break
                fi ;;
        esac
    done
fi
if [ -n "$input" ] && [ -c "$input" ] && [ -r "$input" ]; then
    pass "touch event accessible: $input"
    info "K230 GT9895 native axes are X=0..1060 and Y=0..2400; AppKit reads evdev calibration."
else
    fail "no readable Goodix touch event; inspect /sys/class/input/event*/device/name or pass --input"
fi

font_dir=${LILYGO_UI_FONT_DIR:-$prefix/share/lilygo-ui/fonts}
for font in 'Inter[opsz,wght].ttf' SourceHanSansSC-Normal.otf FontAwesome5-Solid+Brands+Regular.woff; do
    if [ -r "$font_dir/$font" ] && [ -s "$font_dir/$font" ]; then
        pass "shared font: $font"
    else
        fail "missing shared font: $font_dir/$font"
    fi
done
for license in NOTICE.md OFL-1.1.txt; do
    license_path="$prefix/share/doc/lilygo-ui-appkit-dev/$license"
    if [ -r "$license_path" ] && [ -s "$license_path" ]; then
        pass "font license: $license"
    else
        fail "missing font license: $license_path"
    fi
done

loader=/lib/ld-linux-riscv64-lp64d.so.1
if [ ! -x "$loader" ]; then
    fail "missing RISC-V LP64D glibc loader: $loader"
elif [ ! -r "$binary" ] || [ ! -x "$binary" ]; then
    fail "application is missing or not executable: $binary"
else
    info "Loader: $("$loader" --version 2>/dev/null | sed -n '1p')"
    if command -v timeout >/dev/null 2>&1; then
        dependencies=$(timeout 10 "$loader" --list "$binary" 2>&1)
        dependency_status=$?
    else
        dependencies=$("$loader" --list "$binary" 2>&1)
        dependency_status=$?
    fi
    printf '%s\n' "$dependencies"
    if [ "$dependency_status" -eq 0 ] && ! printf '%s\n' "$dependencies" | grep -q 'not found'; then
        pass "application ABI and dynamic dependencies resolve: $binary"
    else
        fail "application dependencies do not resolve; use the matching K230 Buildroot SDK and runtime libraries"
    fi
fi

if [ -r /sys/class/backlight/rm69a10/brightness ]; then
    info "RM69A10 kernel backlight is available."
else
    info "RM69A10 backlight is unavailable; check that BSP patch 0049 is included."
fi
info "Use software rendering with the K230 profile; this check does not establish DRM ownership or test a modeset."
printf 'Preflight: %s passed, %s failed.\n' "$passed" "$failed"
[ "$failed" -eq 0 ]
