#!/usr/bin/env bash
# Builds and tests LucidOSD inside a platform container. Invoked by
# scripts/container.sh - not intended to be run directly on the host.
#
# Usage: run-tests.sh <linux> [--build-only]
#
# The repository is mounted at /src. It is copied to /work for building so
# host build products are never touched; results (binaries, logs and
# screenshots) are written to /src/build/<platform>/.

set -euo pipefail

PLATFORM=${1:?platform required}
BUILD_ONLY=${2:-}

SRC=/src
WORK=/work
OUT=$SRC/build/$PLATFORM
SCREEN_W=1280
SCREEN_H=720

case $PLATFORM in
linux)
    MAKE_ARGS=()
    EXE=
    RUN=()
    ;;
*)
    echo "Unknown platform: $PLATFORM" >&2
    exit 2
    ;;
esac

log() { printf '\n=== %s\n' "$*"; }

fix_ownership() {
    # Give results back to the owner of the source tree (matters for
    # rootful docker; harmless under rootless podman)
    chown -R "$(stat -c %u:%g "$SRC")" "$SRC/build" 2>/dev/null || true
}
trap fix_ownership EXIT

rm -rf "$OUT" "$WORK"
mkdir -p "$OUT/bin" "$OUT/screenshots" "$WORK"

log "Copying sources"
tar -C "$SRC" \
    --exclude=./.git --exclude=./build --exclude=./RoundWindow \
    --exclude='*.o' --exclude='*.a' --exclude=./example \
    --exclude=./tests/test_api --exclude=./tests/osd_show \
    -cf - . | tar -C "$WORK" -xf -
cd "$WORK"

log "Building ($PLATFORM)"
make "${MAKE_ARGS[@]}" all tests 2>&1 | tee "$OUT/build.log"
cp "example$EXE" "tests/test_api$EXE" "tests/osd_show$EXE" "$OUT/bin/"

if [[ $BUILD_ONLY == --build-only ]]; then
    log "Build OK - binaries in build/$PLATFORM/bin"
    exit 0
fi

log "Starting Xvfb"
export DISPLAY=:99
Xvfb "$DISPLAY" -screen 0 "${SCREEN_W}x${SCREEN_H}x24" -br -nolisten tcp \
    >"$OUT/xvfb.log" 2>&1 &
XVFB_PID=$!
for _ in $(seq 50); do
    xdpyinfo >/dev/null 2>&1 && break
    sleep 0.1
done
xdpyinfo >/dev/null 2>&1 || {
    echo "Xvfb failed to start" >&2
    exit 1
}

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

# Counts the pixels of a screenshot (optionally cropped) that match the
# test colour (pure red), allowing for antialiasing.
count_red() {
    local image=$1 crop=${2:-}
    local args=("$image")
    [[ -n $crop ]] && args+=(-crop "$crop" +repage)
    convert "${args[@]}" -fuzz 25% \
        -fill black +opaque '#FF0000' -fill white -opaque '#FF0000' \
        -colorspace gray -format '%[fx:int(mean*w*h+0.5)]' info:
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
        sleep 0.5 # let the X server settle
        shot="$OUT/screenshots/$idx-$name.png"
        xwd -root -silent | convert xwd:- "png:$shot"
        shots+=("$shot")

        col=$((idx % 3))
        row=$((idx / 3))
        crop="${cell_w}x${cell_h}+$((col * cell_w))+$((row * cell_h))"
        inside=$(count_red "$shot" "$crop")
        total=$(count_red "$shot")
        # Most text pixels must be in the expected ninth of the screen
        if ((inside > 200 && inside * 100 >= total * 95)); then
            echo "ok - $name: $inside/$total text pixels in expected region"
        else
            echo "not ok - $name: $inside/$total text pixels in expected region"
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
    convert "${shots[@]}" -background black -compose lighten -flatten \
        "$OUT/screenshots/all-positions.png"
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
