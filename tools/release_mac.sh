#!/bin/sh
# Makes the disk image people download. Usage: release_mac.sh <Voxeler.app> <image.dmg> [folder with the other renderers]
# With the SHA-1 of a Developer ID certificate in VOXELER_CERTIFICATE, it is signed and notarized, with the login that notarytool stored as "voxeler".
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
certificate=${VOXELER_CERTIFICATE:-}
if [ -n "$certificate" ]; then
    codesign --force --options runtime --timestamp --sign "$certificate" "$app/Contents/MacOS/voxeler_mcp" "$app"
else
    codesign --force --sign - "$app"
fi
codesign --verify --strict "$app"
# How Finder shows the window: an arrow from the app to the Applications folder.
mkdir "$stage/.background"
cp "$root/packaging/disk/background.tiff" "$stage/.background/background.tiff"
cp "$root/packaging/disk/DS_Store" "$stage/.DS_Store"
osascript -l JavaScript "$root/tools/applications_link.js" "$root/packaging/disk/Applications.icns" "$stage/Applications"
hdiutil create -volname Voxeler -srcfolder "$stage" -format ULFO "$2"
if [ -n "$certificate" ]; then
    codesign --timestamp --sign "$certificate" "$2"
    xcrun notarytool submit "$2" --keychain-profile voxeler --wait
    xcrun stapler staple "$2"
fi
