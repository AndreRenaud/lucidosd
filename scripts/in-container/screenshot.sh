#!/usr/bin/env bash
# Captures the README screenshot for a platform inside its desktop container.
# Invoked by scripts/container.sh (via scripts/screenshots.sh) - not intended
# to be run directly on the host.
#
# Usage: screenshot.sh linux
#
# Starts an XFCE desktop, shows an OSD next to a recognisable piece of it and
# saves a cropped screenshot to /src/docs/screenshots/linux.png. The
# uncropped screenshot is kept in /src/build/linux-screenshot/.
#
# (Windows screenshots come from a real Windows desktop in GitHub Actions -
# Wine draws an opaque box behind layered windows, so it isn't
# representative. See scripts/windows/screenshot.ps1.)

set -euo pipefail

PLATFORM=${1:?platform required}

OUT=/src/build/$PLATFORM-screenshot
# shellcheck source=common.sh
source "$(dirname "$0")/common.sh"
DEST=$SRC/docs/screenshots
trap 'fix_ownership "$SRC/build" "$DEST"' EXIT

# Keep these in sync with scripts/screenshots.sh
TEXT=$'\xF0\x9F\x94\x8A'
COLOR=00FF00FF
FONT=Monaco
SIZE=36
BAR=bar=0.75

build_sources
mkdir -p "$DEST"
start_xvfb

case $PLATFORM in
linux)
    log "Starting XFCE desktop"
    eval "$(dbus-launch --sh-syntax)"
    conf=$HOME/.config/xfce4/xfconf/xfce-perchannel-xml
    mkdir -p "$conf"
    cp /etc/xdg/xfce4/panel/default.xml "$conf/xfce4-panel.xml"
    # No desktop icons - they would sit underneath the OSD
    cat >"$conf/xfce4-desktop.xml" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<channel name="xfce4-desktop" version="1.0">
  <property name="desktop-icons" type="empty">
    <property name="style" type="int" value="0"/>
  </property>
</channel>
EOF
    xfwm4 >"$OUT/xfwm4.log" 2>&1 &
    xfdesktop >"$OUT/xfdesktop.log" 2>&1 &
    xfce4-panel >"$OUT/xfce4-panel.log" 2>&1 &
    sleep 5 # let the panel and wallpaper appear
    # xfwm4 is a compositing manager, so capture its composited output
    COMPOSITED=1

    # Top-left: the OSD under the "Applications" menu
    POSITION=TOP_LEFT
    CROP=520x190+0+0
    ;;
*)
    echo "Screenshots in containers are only supported for linux" >&2
    exit 2
    ;;
esac

log "Showing OSD ($POSITION)"
coproc OSD {
    "${RUN[@]}" "./tests/osd_show$EXE" "$TEXT" "$COLOR" "$FONT" "$SIZE" \
        "$POSITION" "$BAR" 2>&1
}
shown=0
while IFS= read -r line <&"${OSD[0]}"; do
    line=${line%$'\r'}
    echo "osd_show: $line"
    if [[ $line == SHOWN* ]]; then
        shown=1
        break
    fi
done
if ((!shown)); then
    echo "osd_show failed" >&2
    exit 1
fi

sleep 2 # let the desktop finish drawing
screenshot "$OUT/full.png"
convert "$OUT/full.png" -crop "$CROP" +repage "$DEST/$PLATFORM.png"

echo >&"${OSD[1]}"
wait "$OSD_PID" || true
kill "$XVFB_PID" 2>/dev/null || true

log "Saved docs/screenshots/$PLATFORM.png"
