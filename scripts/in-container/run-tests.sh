#!/usr/bin/env bash
# Builds and tests LucidOSD inside a platform container. Invoked by
# scripts/container.sh - not intended to be run directly on the host.
#
# Usage: run-tests.sh <linux|windows> [--build-only]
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
start_xvfb -wr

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

kill "$XVFB_PID" 2>/dev/null || true

if ((FAILED)); then
    log "FAILED ($PLATFORM) - see build/$PLATFORM/"
    exit 1
fi
log "PASSED ($PLATFORM)"
