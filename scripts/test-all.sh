#!/usr/bin/env bash
# Builds and tests LucidOSD on every platform: the native one (macOS only,
# via `make check`) plus Linux (X11 and Wayland) and Windows in containers.
#
# Usage: scripts/test-all.sh

set -uo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
summary=()
failed=0

run() {
    local name=$1
    shift
    echo "##### $name"
    if "$@"; then
        summary+=("PASS  $name")
    else
        summary+=("FAIL  $name")
        failed=1
    fi
}

if [[ $(uname -s) == Darwin ]]; then
    run macos make -C "$ROOT" all check
fi
run linux "$ROOT/scripts/container.sh" linux test
run wayland "$ROOT/scripts/container.sh" wayland test
run windows "$ROOT/scripts/container.sh" windows test

echo
echo "##### Summary"
printf '%s\n' "${summary[@]}"
exit $failed
