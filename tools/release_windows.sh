#!/bin/sh
# Makes the installer and the archive for Windows on x64 processors, with mingw-w64 and NSIS. Usage: release_windows.sh <build dir> <setup.exe> <archive.zip>
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
cmake -S "$root" -B "$1" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$root/tools/mingw.cmake" > /dev/null
cmake --build "$1" --target voxeler voxeler_mcp
rm -rf "$1/Voxeler" "$1/release.zip"
STRIP=x86_64-w64-mingw32-strip "$root/tools/release_folder.sh" "$1" "$1/Voxeler"
(cd "$1" && zip -qr release.zip Voxeler)
"$root/tools/windows_installer.sh" "$1/Voxeler" "$2"
mv "$1/release.zip" "$3"
