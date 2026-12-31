# Builds for Linux on x64 processors, on a machine of any kind. The oldest Debian with a compiler that is new enough, so that the
# programs run on many systems.
FROM debian:bookworm-slim
RUN dpkg --add-architecture amd64 && apt-get update && apt-get install -y --no-install-recommends cmake ninja-build git ca-certificates pkg-config \
    $([ "$(dpkg --print-architecture)" = amd64 ] && echo g++ || echo g++-x86-64-linux-gnu) libwayland-bin libwayland-dev:amd64 libxkbcommon-dev:amd64 libx11-dev:amd64 libxrandr-dev:amd64 libxinerama-dev:amd64 \
    libxcursor-dev:amd64 libxi-dev:amd64 && rm -rf /var/lib/apt/lists/*
