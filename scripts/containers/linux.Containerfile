# Linux (X11) build & test environment for LucidOSD.
# Runs natively on the host architecture.
#
# Stages:
#   test     build tools, Xvfb and screenshot tools (used by the tests)
#   desktop  test + an XFCE desktop, for README screenshots
FROM docker.io/library/debian:bookworm-slim AS test

RUN apt-get update && \
    DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        build-essential pkg-config \
        libx11-dev libxext-dev libxrandr-dev libxft-dev libxcomposite-dev \
        libwayland-dev wayland-protocols \
        fonts-dejavu-core fonts-symbola \
        xvfb x11-apps x11-utils x11-xserver-utils picom imagemagick \
        sway swaybg grim python3-pil && \
    rm -rf /var/lib/apt/lists/*

FROM test AS desktop

RUN apt-get update && \
    DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        xfce4-panel xfwm4 xfdesktop4 xfconf dbus-x11 \
        desktop-base elementary-xfce-icon-theme adwaita-icon-theme \
        fonts-dejavu && \
    rm -rf /var/lib/apt/lists/*
