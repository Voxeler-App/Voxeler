#!/bin/sh
# Puts a Python with Cycles, LuxCore and Mitsuba into a new folder. Usage: fetch_renderers.sh <folder>
# Every download has a fixed version and checksum. macOS on Apple silicon only.
set -eu
packaging=$(cd "$(dirname "$0")/../packaging" && pwd)
release=20261215
archive=cpython-3.13.18+$release-aarch64-apple-darwin-install_only_stripped.tar.gz
checksum=d48c41b0e03bb060c3a87e18b00e4b1947671fb0286fa6c9066e1637f40c82c8

work=$1.part
rm -rf "$work"
mkdir -p "$work"
curl --fail --silent --show-error --location --proto '=https' --output "$work/python.tar.gz" "https://github.com/astral-sh/python-build-standalone/releases/download/$release/$archive"
echo "$checksum  $work/python.tar.gz" | shasum -a 256 --check --quiet
tar -xzf "$work/python.tar.gz" -C "$work"
root=$work/python
library=$root/lib/python3.13
packages=$library/site-packages
"$root/bin/python3" -E -s -m pip install --quiet --disable-pip-version-check --no-cache-dir --no-deps --only-binary :all: --require-hashes --requirement "$packaging/renderers.txt"

# Nothing here is used to make a picture.
rm -rf "$root/include" "$root/share" "$root"/lib/*tcl* "$root"/lib/*tk* "$root"/lib/itcl* "$root"/lib/thread* "$root/lib/pkgconfig"
rm -rf "$library/test" "$library/idlelib" "$library/tkinter" "$library/turtledemo" "$library/ensurepip" "$library"/lib-dynload/_tkinter*
rm -rf "$packages"/pip "$packages"/pip-* "$packages/pyluxcoretest" "$packages/pyluxcoretools"
blender=$(echo "$packages"/bpy/[0-9]*)
rm -rf "$blender/python/lib/python3.13/site-packages/pxr" "$blender/datafiles/assets" "$blender/datafiles/studiolights"
find "$root/bin" -mindepth 1 ! -name 'python3*' -delete
find "$root" -name __pycache__ -prune -exec rm -rf {} +
# The app must not change once it is signed, so everything is compiled now.
"$root/bin/python3" -E -s -m compileall -q --invalidation-mode unchecked-hash "$library"

rm -rf "$1"
mv "$root" "$1"
rm -rf "$work"
