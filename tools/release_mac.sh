#!/bin/sh
# Makes the app people download. Usage: release_mac.sh <Voxeler.app> <renderers> <output folder>
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
stage=$3/disk
app=$stage/Voxeler.app
resources=$app/Contents/Resources
rm -rf "$stage" "$3/Voxeler.app" "$3/Voxeler.dmg"
mkdir -p "$stage"
# Copies share their storage until one of them changes.
cp -Rc "$1" "$app"
rm "$resources/renderers"
cp -Rc "$2" "$resources/renderers"
cp -R "$root/packaging/licenses" "$resources/licenses"
codesign --force --sign - "$app"
codesign --verify --strict "$app"
ln -s /Applications "$stage/Applications"
hdiutil create -quiet -volname Voxeler -srcfolder "$stage" -format ULFO "$3/Voxeler.dmg"
rm "$stage/Applications"
mv "$app" "$3/"
rmdir "$stage"
