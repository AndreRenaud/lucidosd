#!/usr/bin/env bash
# Builds and tests LucidOSD inside a platform container. Invoked by
# scripts/container.sh - not intended to be run directly on the host.
#
# Usage: run-tests.sh <linux|wayland|windows> [--build-only]
#
# Results (binaries, logs and screenshots) are written to
# /src/build/<platform>/.

set -euo pipefail

PLATFORM=${1:?platform required}
BUILD_ONLY=${2:-}

OUT=/src/build/$PLATFORM
# shellcheck source=common.sh
source "$(dirname "$0")/common.sh"
trap 'fix_ownership "$SRC/build"' EXIT

build_sources
mkdir -p "$OUT/screenshots"

if [[ $BUILD_ONLY == --build-only ]]; then
    log "Build OK - binaries in build/$PLATFORM/bin"
    exit 0
fi

# A white (non-black) root window lets the visual tests spot an opaque box
# drawn around the text (e.g. per-pixel alpha being ignored)
start_display -wr

FAILED=0

log "API tests"
if "${RUN[@]}" "./tests/test_api$EXE" 2>&1 | tr -d '\r' |
    tee "$OUT/test_api.log"; then
    :
fi
if ! grep -q '^# all .* checks passed' "$OUT/test_api.log"; then
    echo "API tests FAILED"
    FAILED=1
fi

# Counts the pixels of a screenshot (optionally cropped) that match a
# colour, allowing for antialiasing.
count_color() {
    local color=$1 image=$2 crop=${3:-}
    local args=("$image")
    [[ -n $crop ]] && args+=(-crop "$crop" +repage)
    # Matching pixels become transparent; count them via the alpha mask
    convert "${args[@]}" -alpha opaque -fuzz 25% -transparent "$color" \
        -alpha extract -negate -format '%[fx:int(mean*w*h+0.5)]' info:
}

log "Visual tests (screenshots in build/$PLATFORM/screenshots)"
export PLATFORM
visual_args=(--grab "$SRC/scripts/in-container/grab.sh")
if [[ $PLATFORM == windows ]]; then
    # Wine on Xvfb ignores per-pixel alpha on layered windows (and window
    # regions on them), so it always draws a black box behind the text
    visual_args+=(--prefix wine --box-ok)
fi
if ! python3 "$SRC/scripts/visual_test.py" "${visual_args[@]}" \
    "./tests/osd_show$EXE" "$OUT/screenshots" 2>&1 | tee "$OUT/visual.log"; then
    FAILED=1
fi

# Shows text at one position and saves a screenshot of it. Extra arguments
# are osd_show options. Sets MONITORS to the number of monitors.
capture_single() {
    local position=$1 file=$2 line
    shift 2
    coproc ONE {
        "${RUN[@]}" "./tests/osd_show$EXE" LucidOSD FF0000FF Monaco 48 \
            "$position" "$@" 2>&1
    }
    while IFS= read -r line <&"${ONE[0]}"; do
        line=${line%$'\r'}
        [[ $line == MONITORS* ]] && MONITORS=${line#MONITORS }
        [[ $line == SHOWN* || $line == ERROR* ]] && break
    done
    sleep 0.5
    screenshot "$file"
    echo >&"${ONE[1]}"
    wait "$ONE_PID" 2>/dev/null || true
}

# Left edge (x) of the text (pure red) in a screenshot
text_x() {
    local bbox
    bbox=$(convert "$1" -fuzz 25% -fill black +opaque '#FF0000' \
        -format '%@' info:)
    bbox=${bbox#*+}
    echo "${bbox%+*}"
}

# Checks that text shown with osd_show options ($3...) starts at an x
# between $1 and $2
check_text_x() {
    local low=$1 high=$2 name x
    shift 2
    name=two-monitors-$(echo "$*" | tr ' =,' '-')
    capture_single TOP_LEFT "$OUT/screenshots/$name.png" "$@"
    x=$(text_x "$OUT/screenshots/$name.png")
    if ((x >= low && x < high)); then
        echo "ok - $* shows the text at x=$x ($low to $high)"
    else
        echo "not ok - $* shows the text at x=$x (expected $low to $high)"
        FAILED=1
    fi
}

# Moves the X pointer to ($1, $2)
warp_pointer() {
    python3 - "$1" "$2" <<'PY'
import ctypes, sys
x11 = ctypes.cdll.LoadLibrary("libX11.so.6")
x11.XOpenDisplay.restype = ctypes.c_void_p
x11.XDefaultRootWindow.restype = ctypes.c_ulong
x11.XDefaultRootWindow.argtypes = [ctypes.c_void_p]
x11.XWarpPointer.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.c_ulong,
                             ctypes.c_int, ctypes.c_int, ctypes.c_uint,
                             ctypes.c_uint, ctypes.c_int, ctypes.c_int]
x11.XCloseDisplay.argtypes = [ctypes.c_void_p]
dpy = x11.XOpenDisplay(None)
x11.XWarpPointer(dpy, 0, x11.XDefaultRootWindow(dpy), 0, 0, 0, 0,
                 int(sys.argv[1]), int(sys.argv[2]))
x11.XCloseDisplay(dpy)
PY
}

# Checks the monitor count that the last capture_single reported
check_monitor_count() {
    if [[ $MONITORS == "$1" ]]; then
        echo "ok - lucidosd_monitor_count() is $1"
    else
        echo "not ok - lucidosd_monitor_count() is ${MONITORS:-?}" \
            "(expected $1)"
        FAILED=1
    fi
}

if [[ $PLATFORM == linux ]]; then
    log "Screen geometry test (two monitors, top panel)"
    # Two side-by-side monitors with the right one primary (the '*'), and a
    # 40px panel along the top advertised by the "window manager". LEFT
    # takes Xvfb's only output, so its automatic monitor goes away.
    half=$((SCREEN_W / 2))
    xrandr --setmonitor LEFT "$half/170x$SCREEN_H/190+0+0" screen
    xrandr --setmonitor '*RIGHT' "$half/170x$SCREEN_H/190+$half+0" none
    xprop -root -f _NET_WORKAREA 32c \
        -set _NET_WORKAREA "0, 40, $SCREEN_W, $((SCREEN_H - 40))"

    shot="$OUT/screenshots/geometry-TOP_LEFT.png"
    capture_single TOP_LEFT "$shot"
    # Bounding box of the text, as WxH+X+Y
    bbox=$(convert "$shot" -fuzz 25% -fill black +opaque '#FF0000' \
        -format '%@' info:)
    bx=${bbox#*+}
    by=${bx#*+}
    bx=${bx%+*}
    if ((bx >= half + 50 && bx < half + half / 2 && by >= 90)); then
        echo "ok - TOP_LEFT on primary monitor, below panel (text at $bbox)"
    else
        echo "not ok - TOP_LEFT on primary monitor, below panel" \
            "(text at $bbox)"
        FAILED=1
    fi

    log "Monitor selection test (two monitors)"
    check_text_x 50 $((half / 2)) monitor=0
    check_monitor_count 2
    check_text_x $((half + 50)) $((half + half / 2)) monitor=1
    check_text_x $((half + 50)) $((half + half / 2)) monitor=7
    warp_pointer 100 100
    check_text_x 50 $((half / 2)) monitor=POINTER
    warp_pointer $((half + 100)) 100
    check_text_x $((half + 50)) $((half + half / 2)) monitor=POINTER

    xrandr --delmonitor LEFT
    xrandr --delmonitor RIGHT
    xprop -root -remove _NET_WORKAREA

    log "Translucency test (compositing manager running)"
    picom --backend xrender --no-fading-openclose >"$OUT/picom.log" 2>&1 &
    compositor=$!
    sleep 2
    COMPOSITED=1
    shot="$OUT/screenshots/composited-TOP_LEFT.png"
    capture_single TOP_LEFT "$shot"
    COMPOSITED=0
    kill "$compositor" 2>/dev/null || true
    wait "$compositor" 2>/dev/null || true

    total=$(count_color '#FF0000' "$shot")
    black=$(count_color '#000000' "$shot")
    # Antialiased edges blend red into the background: pixels that are
    # neither (close to) red nor the background colour
    background=$(convert "$shot" -format '%[pixel:p{5,5}]' info:)
    blended=$(convert "$shot" -alpha opaque -fuzz 15% -transparent '#FF0000' \
        -transparent "$background" -alpha extract \
        -format '%[fx:int(mean*w*h+0.5)]' info:)
    if ((total > 200 && black * 10 < total && blended > 100)); then
        echo "ok - translucent antialiased text ($total text pixels," \
            "$blended blended, $black black)"
    else
        echo "not ok - translucent antialiased text ($total text pixels," \
            "$blended blended, $black black)"
        FAILED=1
    fi
fi

# Height in pixels of the text (pure red) in a screenshot
text_height() {
    local bbox
    bbox=$(convert "$1" -fuzz 25% -fill black +opaque '#FF0000' \
        -format '%@' info:)
    bbox=${bbox%%+*}
    echo "${bbox#*x}"
}

log "HiDPI test (192 DPI)"
case $PLATFORM in
linux) echo 'Xft.dpi: 192' | xrdb -merge ;;
wayland) swaymsg -q output HEADLESS-1 scale 2 ;;
windows)
    wine reg add 'HKCU\Control Panel\Desktop' /v LogPixels /t REG_DWORD \
        /d 192 /f >/dev/null 2>&1
    ;;
esac
shot="$OUT/screenshots/hidpi-TOP_LEFT.png"
capture_single TOP_LEFT "$shot"
base=$(text_height "$OUT/screenshots/0-TOP_LEFT.png")
scaled=$(text_height "$shot")
# Text must be about twice as tall as at 96 DPI
if ((base > 0 && scaled * 10 >= base * 17 && scaled * 10 <= base * 23)); then
    echo "ok - text scales with DPI ($base px -> $scaled px)"
else
    echo "not ok - text scales with DPI ($base px -> $scaled px)"
    FAILED=1
fi
case $PLATFORM in
linux) xrdb -remove ;;
wayland) swaymsg -q output HEADLESS-1 scale 1 ;;
windows)
    wine reg add 'HKCU\Control Panel\Desktop' /v LogPixels /t REG_DWORD \
        /d 96 /f >/dev/null 2>&1
    ;;
esac

# Last, as sway 1.7 can't remove the output again
if [[ $PLATFORM == wayland ]]; then
    log "Monitor selection test (two outputs)"
    swaymsg -q create_output
    swaymsg -q output HEADLESS-1 pos 0 0
    swaymsg -q output HEADLESS-2 mode "${SCREEN_W}x$SCREEN_H" \
        pos "$SCREEN_W" 0 bg '#FFFFFF' solid_color
    sleep 1
    check_text_x 50 $((SCREEN_W / 2)) monitor=0
    check_monitor_count 2
    check_text_x $((SCREEN_W + 50)) $((SCREEN_W * 3 / 2)) monitor=1
fi

kill "$XVFB_PID" 2>/dev/null || true

if ((FAILED)); then
    log "FAILED ($PLATFORM) - see build/$PLATFORM/"
    exit 1
fi
log "PASSED ($PLATFORM)"
