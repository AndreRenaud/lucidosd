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
cell_w=$((SCREEN_W / 3))
cell_h=$((SCREEN_H / 3))
coproc OSD { "${RUN[@]}" "./tests/osd_show$EXE" LucidOSD FF0000FF Monaco 48 2>&1; }
shots=()
while IFS= read -r line <&"${OSD[0]}"; do
    line=${line%$'\r'}
    case $line in
    SHOWN*)
        read -r _ idx name <<<"$line"
        sleep 0.5 # let the X server / Wine settle
        shot="$OUT/screenshots/$idx-$name.png"
        screenshot "$shot"
        shots+=("$shot")

        col=$((idx % 3))
        row=$((idx / 3))
        crop="${cell_w}x${cell_h}+$((col * cell_w))+$((row * cell_h))"
        inside=$(count_color '#FF0000' "$shot" "$crop")
        total=$(count_color '#FF0000' "$shot")
        black=$(count_color '#000000' "$shot")
        # Most text pixels must be in the expected ninth of the screen
        if ((inside > 200 && inside * 100 >= total * 95)); then
            echo "ok - $name: $inside/$total text pixels in expected region"
        else
            echo "not ok - $name: $inside/$total text pixels in expected region"
            FAILED=1
        fi
        # Only the text should be drawn - no box around it
        if ((black * 10 < total)); then
            echo "ok - $name: no background box ($black black pixels)"
        elif [[ $PLATFORM == windows ]]; then
            # Wine on Xvfb ignores per-pixel alpha on layered windows (and
            # window regions on them), so it always draws a black box
            echo "ok - $name: background box drawn ($black black pixels)" \
                "# TODO known Wine limitation"
        else
            echo "not ok - $name: background box drawn ($black black pixels)"
            FAILED=1
        fi
        echo >&"${OSD[1]}"
        ;;
    DONE)
        break
        ;;
    *)
        echo "osd_show: $line"
        [[ $line == ERROR* ]] && FAILED=1
        ;;
    esac
done
wait "$OSD_PID" 2>/dev/null || FAILED=1

if ((${#shots[@]} > 0)); then
    montage "${shots[@]}" -tile 3x3 -geometry 426x240+2+2 \
        -background black "$OUT/screenshots/all-positions.png"
fi
if ((${#shots[@]} != 9)); then
    echo "not ok - expected 9 screenshots, got ${#shots[@]}"
    FAILED=1
fi

# Shows text at one position and saves a screenshot of it
capture_single() {
    local position=$1 file=$2 line
    coproc ONE {
        "${RUN[@]}" "./tests/osd_show$EXE" LucidOSD FF0000FF Monaco 48 \
            "$position" 2>&1
    }
    while IFS= read -r line <&"${ONE[0]}"; do
        [[ ${line%$'\r'} == SHOWN* ]] && break
    done
    sleep 0.5
    screenshot "$file"
    echo >&"${ONE[1]}"
    wait "$ONE_PID" 2>/dev/null || true
}

if [[ $PLATFORM == linux ]]; then
    log "Screen geometry test (two monitors, top panel)"
    # Two side-by-side monitors with the right one primary (the '*'), and a
    # 40px panel along the top advertised by the "window manager"
    half=$((SCREEN_W / 2))
    xrandr --setmonitor LEFT "$half/170x$SCREEN_H/190+0+0" none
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

kill "$XVFB_PID" 2>/dev/null || true

if ((FAILED)); then
    log "FAILED ($PLATFORM) - see build/$PLATFORM/"
    exit 1
fi
log "PASSED ($PLATFORM)"
