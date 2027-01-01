FROM debian:trixie-slim
RUN apt-get update && apt-get install -y --no-install-recommends g++ cmake ninja-build git curl ca-certificates \
    mesa-vulkan-drivers pkg-config libwayland-dev libxkbcommon-dev xorg-dev libwayland-bin vulkan-validationlayers libvulkan1 && rm -rf /var/lib/apt/lists/*
