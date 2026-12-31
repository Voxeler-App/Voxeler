#!/bin/sh
# Makes the disk image people download. Usage: release_mac.sh <Voxeler.app> <image.dmg> [folder with the other renderers]
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
stage=$2.disk
app=$stage/Voxeler.app
resources=$app/Contents/Resources
rm -rf "$stage" "$2"
mkdir -p "$stage"
trap 'rm -rf "$stage"' EXIT
# Copies share their storage until one of them changes.
cp -Rc "$1" "$app"
mkdir -p "$resources"
cp "$root/LICENSE" "$resources/LICENSE.txt"
cp -R "$root/packaging/licenses" "$resources/licenses"
[ $# -lt 3 ] || cp -Rc "$3" "$resources/renderers"
codesign --force --sign - "$app"
codesign --verify --strict "$app"
ln -s /Applications "$stage/Applications"
hdiutil create -quiet -volname Voxeler -srcfolder "$stage" -format ULFO "$2"
