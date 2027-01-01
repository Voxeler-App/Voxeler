#!/bin/sh
# Makes the installer for Windows, with NSIS. Usage: windows_installer.sh <folder from release_folder.sh> <setup.exe> [more options for makensis]
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
folder=$(cd "$1" && pwd)
output=$(cd "$(dirname "$2")" && pwd)/$(basename "$2")
shift 2
version=$(sed -n 's/^project(Voxeler VERSION \([0-9.]*\).*/\1/p' "$root/CMakeLists.txt")
# On Windows, paths such as /c/folder mean nothing to NSIS.
if command -v cygpath > /dev/null; then
  folder=$(cygpath -w "$folder")
  output=$(cygpath -w "$output")
fi
makensis -V2 -WX "-DVERSION=$version" "-DFOLDER=$folder" "-DOUTPUT=$output" "$@" "$root/packaging/windows/installer.nsi"
