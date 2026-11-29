# Windows build & test environment for LucidOSD: cross-compiles with
# mingw-w64 and runs the result under Wine on a virtual X display.
# Wine needs x86-64, so this image is always amd64 (emulated on arm64 hosts).
FROM --platform=linux/amd64 docker.io/library/debian:bookworm-slim AS test

RUN apt-get update && \
    DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        make gcc-mingw-w64-x86-64 \
        wine wine64 \
        fonts-dejavu-core \
        xvfb xauth x11-apps x11-utils imagemagick python3-pil && \
    rm -rf /var/lib/apt/lists/*

ENV WINEPREFIX=/opt/wine \
    WINEDEBUG=-all \
    WINEDLLOVERRIDES="mscoree,mshtml="

# Create the Wine prefix up-front so test runs don't pay for it
RUN xvfb-run -a wine wineboot --init && wineserver -w
