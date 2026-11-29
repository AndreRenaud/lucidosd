#!/usr/bin/env bash
# Builds and tests LucidOSD for a non-native platform inside a container.
#
# Usage: scripts/container.sh <linux|wayland|windows> [test|build|screenshot|shell]
#
# "wayland" uses the Linux image, but tests against a headless Wayland
# compositor (sway) instead of an X server.
#
#   test        build, then run the API and screenshot tests (default)
#   build       build only
#   screenshot  capture the README screenshot on a desktop (linux only;
#               see scripts/screenshots.sh) into docs/screenshots/
#   shell       open an interactive shell in the container (repo at /src)
#
# Uses podman if available, otherwise docker; override with
# CONTAINER_ENGINE=docker. Results go to build/<platform>/.

set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
PLATFORM=${1:-}
ACTION=${2:-test}

usage() {
    sed -n '2,18s/^# \{0,1\}//p' "$0" >&2
    exit 2
}

case $(uname -m) in
arm64 | aarch64) NATIVE_ARCH=arm64 ;;
*) NATIVE_ARCH=amd64 ;;
esac

# The Containerfile (and image) for each platform
IMAGE_PLATFORM=$PLATFORM
case $PLATFORM in
linux) PLATFORM_ARGS=(--platform "linux/$NATIVE_ARCH") ;;
wayland)
    PLATFORM_ARGS=(--platform "linux/$NATIVE_ARCH")
    IMAGE_PLATFORM=linux
    ;;
windows) PLATFORM_ARGS=(--platform linux/amd64) ;;
*) usage ;;
esac

ENGINE=${CONTAINER_ENGINE:-}
if [[ -z $ENGINE ]]; then
    if command -v podman >/dev/null; then
        ENGINE=podman
    elif command -v docker >/dev/null; then
        ENGINE=docker
    else
        echo "Neither podman nor docker found" >&2
        exit 1
    fi
fi

# Screenshots need the (larger) desktop image; everything else uses the
# test image
if [[ $ACTION == screenshot ]]; then
    if [[ $PLATFORM != linux ]]; then
        echo "Container screenshots are linux only - Windows screenshots" \
            "come from GitHub Actions (scripts/screenshots.sh windows)" >&2
        exit 2
    fi
    STAGE=desktop
    IMAGE=lucidosd-$IMAGE_PLATFORM-desktop
else
    STAGE=test
    IMAGE=lucidosd-$IMAGE_PLATFORM
fi
echo "=== Preparing $IMAGE image ($ENGINE)"
"$ENGINE" build "${PLATFORM_ARGS[@]}" --target "$STAGE" -t "$IMAGE" \
    -f "$ROOT/scripts/containers/$IMAGE_PLATFORM.Containerfile" \
    "$ROOT/scripts/containers"

RUN_ARGS=(--rm "${PLATFORM_ARGS[@]}" -v "$ROOT:/src")
RUNNER=/src/scripts/in-container/run-tests.sh

case $ACTION in
test) exec "$ENGINE" run "${RUN_ARGS[@]}" "$IMAGE" "$RUNNER" "$PLATFORM" ;;
build)
    exec "$ENGINE" run "${RUN_ARGS[@]}" "$IMAGE" "$RUNNER" "$PLATFORM" \
        --build-only
    ;;
screenshot)
    exec "$ENGINE" run "${RUN_ARGS[@]}" "$IMAGE" \
        /src/scripts/in-container/screenshot.sh "$PLATFORM"
    ;;
shell) exec "$ENGINE" run -it "${RUN_ARGS[@]}" -w /src "$IMAGE" bash ;;
*) usage ;;
esac
