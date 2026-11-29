# Shared helpers for the in-container scripts. Source this after setting
# PLATFORM (linux|wayland|windows) and OUT (directory for build results).
# "wayland" is the Linux build, tested against a headless Wayland compositor
# (sway) instead of an X server.
#
# The repository is mounted at /src. It is copied to /work for building so
# host build products are never touched.

SRC=/src
WORK=/work
SCREEN_W=${SCREEN_W:-1280}
SCREEN_H=${SCREEN_H:-720}

case $PLATFORM in
linux | wayland)
    MAKE_ARGS=()
    EXE=
    RUN=()
    ;;
windows)
    MAKE_ARGS=(OS=Windows CC=x86_64-w64-mingw32-gcc)
    EXE=.exe
    RUN=(wine)
    ;;
*)
    echo "Unknown platform: $PLATFORM" >&2
    exit 2
    ;;
esac

log() { printf '\n=== %s\n' "$*"; }

# Give results back to the owner of the source tree (matters for rootful
# docker; harmless under rootless podman)
fix_ownership() {
    local path
    for path in "$@"; do
        chown -R "$(stat -c %u:%g "$SRC")" "$path" 2>/dev/null || true
    done
}

# Copies the sources to $WORK and builds everything, leaving the binaries in
# $WORK and copies (plus build.log) in $OUT.
build_sources() {
    rm -rf "$OUT" "$WORK"
    mkdir -p "$OUT/bin" "$WORK"

    log "Copying sources"
    tar -C "$SRC" \
        --exclude=./.git --exclude=./build --exclude=./docs \
        --exclude='*.o' --exclude='*.a' --exclude=./example \
        --exclude='*.exe' \
        --exclude=./tests/test_api --exclude=./tests/osd_show \
        -cf - . | tar -C "$WORK" -xf -
    cd "$WORK"

    log "Building ($PLATFORM)"
    make "${MAKE_ARGS[@]}" all tests 2>&1 | tee "$OUT/build.log"
    cp "example$EXE" "tests/test_api$EXE" "tests/osd_show$EXE" "$OUT/bin/"
}

# Starts Xvfb on :99 (sets DISPLAY and XVFB_PID). Extra arguments are passed
# to Xvfb.
start_xvfb() {
    log "Starting Xvfb"
    export DISPLAY=:99
    # -noreset: like a real desktop, keep the server up when the last client
    # disconnects (otherwise re-connecting straight away can fail)
    Xvfb "$DISPLAY" -screen 0 "${SCREEN_W}x${SCREEN_H}x24" -nolisten tcp -noreset \
        "$@" >"$OUT/xvfb.log" 2>&1 &
    XVFB_PID=$!
    for _ in $(seq 50); do
        xdpyinfo >/dev/null 2>&1 && return 0
        sleep 0.1
    done
    echo "Xvfb failed to start" >&2
    return 1
}

# Starts a headless sway (Wayland compositor with layer-shell) with a white
# background, and sets WAYLAND_DISPLAY. sway refuses to run as root, so it
# runs as an unprivileged user. Extra arguments are ignored.
start_sway() {
    log "Starting sway (headless)"
    export XDG_RUNTIME_DIR=/tmp/xdg-runtime
    mkdir -p -m 0700 "$XDG_RUNTIME_DIR"
    chown 1000:1000 "$XDG_RUNTIME_DIR"
    printf 'output HEADLESS-1 mode %sx%s bg #FFFFFF solid_color\n' \
        "$SCREEN_W" "$SCREEN_H" >/tmp/sway.conf
    WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 WLR_RENDERER=pixman \
        HOME=/tmp setpriv --reuid=1000 --regid=1000 --clear-groups \
        sway -c /tmp/sway.conf >"$OUT/sway.log" 2>&1 &
    XVFB_PID=$! # Stopped the same way as Xvfb
    local socket
    for _ in $(seq 50); do
        socket=$(cd "$XDG_RUNTIME_DIR" && ls wayland-* 2>/dev/null |
            grep -v lock | head -1) || true
        [[ -n $socket ]] && break
        sleep 0.2
    done
    if [[ -z $socket ]]; then
        echo "sway failed to start" >&2
        return 1
    fi
    export WAYLAND_DISPLAY=$socket
    unset DISPLAY
    sleep 1 # let the background appear
    SWAYSOCK=$(ls "$XDG_RUNTIME_DIR"/sway-ipc.*.sock 2>/dev/null |
        head -1) || true
    export SWAYSOCK
}

# Starts the display server for $PLATFORM: sway for wayland, Xvfb
# otherwise (passing on any arguments)
start_display() {
    if [[ $PLATFORM == wayland ]]; then
        start_sway
    else
        start_xvfb "$@"
    fi
}

# Saves a screenshot of the whole X display to the given PNG file. While a
# compositing manager is running (COMPOSITED=1), captures the Composite
# overlay window it draws into (see capture_overlay.c).
screenshot() {
    if [[ $PLATFORM == wayland ]]; then
        grim "$1"
    elif [[ ${COMPOSITED:-0} == 1 ]]; then
        if [[ ! -x /tmp/capture_overlay ]]; then
            cc -o /tmp/capture_overlay \
                "$SRC/scripts/in-container/capture_overlay.c" -lX11 -lXcomposite
        fi
        /tmp/capture_overlay | convert ppm:- "png:$1"
    else
        xwd -root -silent | convert xwd:- "png:$1"
    fi
}
