#!/bin/sh
# Makes the package for the Microsoft Store, which signs it. Needs makepri and makeappx of the Windows SDK.
# Usage: windows_package.sh <folder from release_folder.sh> <new folder> <file.msix>
# To try it without a signature, turn on the developer mode of Windows, then in PowerShell: Add-AppxPackage -Register <new folder>\AppxManifest.xml
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
source=$root/packaging/windows
version=$(sed -n 's/^project(Voxeler VERSION \([0-9.]*\).*/\1/p' "$root/CMakeLists.txt")
mkdir "$2"
cp -R "$source/images" "$2/images"
# The same icon for light and dark, but Windows puts a plate behind it unless there are files for both.
for icon in "$2"/images/*_altform-unplated.png; do
  cp "$icon" "${icon%_altform-unplated.png}_altform-lightunplated.png"
done
# The Store takes no version that starts with 0, and keeps the fourth number for itself: 0.1.0 is 1.1.0.0 there.
sed "s/@VERSION@/$((${version%%.*} + 1)).${version#*.}.0/" "$source/AppxManifest.xml.in" > "$2/AppxManifest.xml"
folder=$(cd "$2" && pwd)
output=$(cd "$(dirname "$3")" && pwd)/$(basename "$3")
settings=$source/priconfig.xml
if command -v cygpath > /dev/null; then
  PATH=$PATH:$(ls -d "/c/Program Files (x86)/Windows Kits/10/bin/10."*/x64 | sort -V | tail -1)
  folder=$(cygpath -w "$folder")
  output=$(cygpath -w "$output")
  settings=$(cygpath -w "$settings")
  # Or MSYS2 takes /d for a drive.
  export MSYS2_ARG_CONV_EXCL='*'
fi
makepri new /pr "$folder" /cf "$settings" /mn "$folder/AppxManifest.xml" /of "$folder/resources.pri" /o
# Only now, as the index is for the icons.
cp -R "$1/." "$2/"
makeappx pack /d "$folder" /p "$output" /o
