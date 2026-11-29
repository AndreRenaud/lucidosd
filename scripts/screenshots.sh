#!/usr/bin/env bash
# Regenerates the README screenshots in docs/screenshots/.
#
# Usage: scripts/screenshots.sh [--local] [linux] [windows] [macos]
#
# By default, fetches the screenshots taken by the GitHub Actions workflows
# (.github/workflows/<platform>.yml) for the current commit, so it works on
# any host. The commit must be pushed first; needs the gh CLI. If a workflow
# hasn't run for the commit it is started.
#
# With --local, captures on this machine instead (this is also what the
# Linux and macOS workflows run):
#   linux    in a container with an XFCE desktop (scripts/container.sh)
#   macos    natively - Mac only. Captures the real screen, so it needs
#            Screen Recording permission, and whatever is just above the
#            Dock will be in the picture
#   windows  not supported - Windows screenshots need a real Windows
#            desktop (scripts/windows/screenshot.ps1 runs on the CI runner)
#
# With no platforms, does all three (--local: linux, plus macos on a Mac).
#
# Each screenshot shows an OSD next to something that identifies the OS:
# the XFCE "Applications" menu on Linux, the Start button on Windows and the
# Dock on macOS.

set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
DEST=$ROOT/docs/screenshots

# Keep these in sync with scripts/in-container/screenshot.sh and
# scripts/windows/screenshot.ps1: a bar, with a speaker symbol (U+1F50A) as
# its label
TEXT=$'\xF0\x9F\x94\x8A'
COLOR=00FF00FF
FONT=Monaco
SIZE=36
BAR=bar=0.75

usage() {
    sed -n '2,24s/^# \{0,1\}//p' "$0" >&2
    exit 2
}

capture_macos_local() {
    echo "=== Capturing macOS screenshot"
    if [[ $(uname -s) != Darwin ]]; then
        echo "macOS screenshots can only be taken on a Mac" >&2
        return 1
    fi
    make -C "$ROOT" tests >/dev/null
    local out_dir=$ROOT/build/macos-screenshot
    mkdir -p "$DEST" "$out_dir"

    local out=$out_dir/osd_show.log
    # osd_show holds the OSD until its stdin closes, i.e. until sleep exits
    (sleep 8) | "$ROOT/tests/osd_show" "$TEXT" "$COLOR" "$FONT" "$SIZE" \
        BOTTOM_CENTER "$BAR" >"$out" 2>&1 &
    local pid=$!

    local i
    for i in $(seq 50); do
        grep -q '^SHOWN' "$out" && break
        sleep 0.1
    done
    if ! grep -q '^SHOWN' "$out"; then
        cat "$out" >&2
        echo "osd_show failed" >&2
        return 1
    fi
    sleep 1

    # Bottom centre of the main screen (in points): the OSD just above the
    # Dock. Retina screens give a 2x image.
    local screen w h
    screen=$(osascript -l JavaScript -e \
        'ObjC.import("AppKit"); var f = $.NSScreen.mainScreen.frame;
         f.size.width + " " + f.size.height')
    read -r w h <<<"$screen"
    w=${w%.*} h=${h%.*}
    local crop_w=520 crop_h=220
    rm -f "$DEST/macos.png"
    screencapture -x "$out_dir/full.png" || true
    screencapture -x -R "$(((w - crop_w) / 2)),$((h - crop_h)),$crop_w,$crop_h" \
        "$DEST/macos.png" || true
    wait "$pid" || true
    if [[ ! -s $DEST/macos.png ]]; then
        echo "screencapture failed - grant Screen Recording permission to" \
            "this terminal (System Settings > Privacy & Security)" >&2
        return 1
    fi
    echo "=== Saved docs/screenshots/macos.png"
}

capture_local() {
    case $1 in
    linux) "$ROOT/scripts/container.sh" linux screenshot ;;
    macos) capture_macos_local ;;
    windows)
        echo "Windows screenshots can't be taken locally - run without" \
            "--local to fetch them from GitHub Actions" >&2
        return 1
        ;;
    *) usage ;;
    esac
}

# Prints the id of the most recent run of a workflow for a commit
find_run() {
    gh run list --workflow "$1" --commit "$2" --limit 1 \
        --json databaseId -q '.[0].databaseId'
}

fetch_github() {
    local platform=$1 head=$2 branch=$3
    local workflow=$platform.yml run_id
    echo "=== Fetching $platform screenshot from GitHub Actions"

    # Pushing triggers a run; only start one if there isn't one already
    run_id=$(find_run "$workflow" "$head")
    if [[ -z $run_id ]]; then
        gh workflow run "$workflow" --ref "$branch"
        local i
        for i in $(seq 30); do
            sleep 2
            run_id=$(find_run "$workflow" "$head")
            [[ -n $run_id ]] && break
        done
        if [[ -z $run_id ]]; then
            echo "$workflow did not start" >&2
            return 1
        fi
    fi

    echo "Waiting for run $run_id"
    gh run watch "$run_id" --exit-status >/dev/null ||
        echo "Warning: run $run_id failed - using its screenshot anyway" >&2

    local tmp
    tmp=$(mktemp -d)
    gh run download "$run_id" -n "$platform-screenshot" -D "$tmp" || true
    if [[ ! -s $tmp/docs/screenshots/$platform.png ]]; then
        rm -rf "$tmp"
        echo "Run $run_id produced no $platform screenshot" >&2
        return 1
    fi
    mkdir -p "$DEST" "$ROOT/build/$platform-screenshot"
    cp "$tmp/docs/screenshots/$platform.png" "$DEST/$platform.png"
    if [[ -d $tmp/build/$platform-screenshot ]]; then
        cp -R "$tmp/build/$platform-screenshot/." \
            "$ROOT/build/$platform-screenshot/"
    fi
    rm -rf "$tmp"
    echo "=== Saved docs/screenshots/$platform.png"
}

local_mode=0
platforms=()
for arg in "$@"; do
    case $arg in
    --local) local_mode=1 ;;
    linux | windows | macos) platforms+=("$arg") ;;
    *) usage ;;
    esac
done
if ((${#platforms[@]} == 0)); then
    if ((local_mode)); then
        platforms=(linux)
        [[ $(uname -s) == Darwin ]] && platforms+=(macos)
    else
        platforms=(linux windows macos)
    fi
fi

failed=0
if ((local_mode)); then
    for platform in "${platforms[@]}"; do
        capture_local "$platform" || failed=1
    done
    exit $failed
fi

command -v gh >/dev/null || {
    echo "The gh CLI is required (or use --local)" >&2
    exit 1
}
cd "$ROOT"
branch=$(git rev-parse --abbrev-ref HEAD)
head=$(git rev-parse HEAD)
if [[ $(git ls-remote origin "refs/heads/$branch" | cut -f1) != "$head" ]]; then
    echo "HEAD is not pushed to origin/$branch - the screenshots are taken" \
        "by GitHub Actions from the pushed commit, so push first" >&2
    exit 1
fi
if [[ -n $(git status --porcelain -- . ':!docs/screenshots') ]]; then
    echo "Note: uncommitted changes are not included in the screenshots"
fi

for platform in "${platforms[@]}"; do
    fetch_github "$platform" "$head" "$branch" || failed=1
done
exit $failed
