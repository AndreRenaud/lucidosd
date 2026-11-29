#!/usr/bin/env bash
# Builds and tests LucidOSD for a non-native platform inside a container.
#
# Usage: scripts/container.sh <linux> [test|build|shell]
#
#   test   build, then run the API and screenshot tests (default)
#   build  build only
#   shell  open an interactive shell in the container (repo at /src)
#
# Uses podman if available, otherwise docker; override with
# CONTAINER_ENGINE=docker. Results go to build/<platform>/.

set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
PLATFORM=${1:-}
ACTION=${2:-test}

usage() {
    sed -n '2,13s/^# \{0,1\}//p' "$0" >&2
    exit 2
}

case $(uname -m) in
arm64 | aarch64) NATIVE_ARCH=arm64 ;;
*) NATIVE_ARCH=amd64 ;;
esac

case $PLATFORM in
linux) PLATFORM_ARGS=(--platform "linux/$NATIVE_ARCH") ;;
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

IMAGE=lucidosd-$PLATFORM
echo "=== Preparing $IMAGE image ($ENGINE)"
"$ENGINE" build "${PLATFORM_ARGS[@]}" -t "$IMAGE" \
    -f "$ROOT/scripts/containers/$PLATFORM.Containerfile" \
    "$ROOT/scripts/containers"

RUN_ARGS=(--rm "${PLATFORM_ARGS[@]}" -v "$ROOT:/src")
RUNNER=/src/scripts/in-container/run-tests.sh

case $ACTION in
test) exec "$ENGINE" run "${RUN_ARGS[@]}" "$IMAGE" "$RUNNER" "$PLATFORM" ;;
build)
    exec "$ENGINE" run "${RUN_ARGS[@]}" "$IMAGE" "$RUNNER" "$PLATFORM" \
        --build-only
    ;;
shell) exec "$ENGINE" run -it "${RUN_ARGS[@]}" -w /src "$IMAGE" bash ;;
*) usage ;;
esac
