#!/usr/bin/env bash
# Saves a screenshot of the display to the PNG file given as the last
# argument. visual_test.py runs this in the containers (--grab). Needs
# PLATFORM, and COMPOSITED while a compositing manager runs.
set -euo pipefail
OUT=${OUT:-/tmp}
# shellcheck source=common.sh
source "$(dirname "$0")/common.sh"
screenshot "${!#}"
