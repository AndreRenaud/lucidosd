# Linux (X11) build & test environment for LucidOSD.
# Runs natively on the host architecture.
FROM docker.io/library/debian:bookworm-slim

RUN apt-get update && \
    DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        build-essential pkg-config \
        libx11-dev libxext-dev libxft-dev \
        fonts-dejavu-core \
        xvfb x11-apps x11-utils imagemagick && \
    rm -rf /var/lib/apt/lists/*
