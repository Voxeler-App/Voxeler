#!/bin/sh
# Makes the archive for Linux on x64 processors, in a container. Usage: release_linux.sh <archive.tar.gz>
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
docker build -q -t voxeler-linux-release - < "$root/tools/linux_release.Dockerfile" > /dev/null
docker run --rm -v "$root":/src:ro voxeler-linux-release sh -euc '
  export PKG_CONFIG_LIBDIR=/usr/lib/x86_64-linux-gnu/pkgconfig:/usr/share/pkgconfig
  cmake -S /src -B /build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=x86_64 \
    -DCMAKE_C_COMPILER=x86_64-linux-gnu-gcc -DCMAKE_CXX_COMPILER=x86_64-linux-gnu-g++ -DCMAKE_EXE_LINKER_FLAGS="-static-libstdc++ -static-libgcc" >&2
  cmake --build /build --target voxeler voxeler_mcp >&2
  STRIP=x86_64-linux-gnu-strip /src/tools/release_folder.sh /build /build/Voxeler
  tar -C /build -cz Voxeler' > "$1.part"
mv "$1.part" "$1"
