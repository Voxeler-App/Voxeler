#!/bin/sh
# Stands in for the download: leaves a Python that is only a script.
list=$1 part=$2 target=$3
mkdir -p "$target.part/bin"
echo "@done 0.5"
[ "$part" != python ] || cp "$(dirname "$0")/renderer.sh" "$target.part/bin/python3"
grep "^$part " "$list" > "$target.part/files.txt"
mv "$target.part" "$target"
