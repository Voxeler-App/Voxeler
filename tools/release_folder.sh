#!/bin/sh
# Puts what people get on Linux and Windows into a new folder. Usage: release_folder.sh <build dir> <folder>
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
mkdir "$2"
for program in voxeler voxeler_mcp; do
  # The .exe first, since shells on Windows also find it without its ending.
  file=$1/$program.exe
  [ -f "$file" ] || file=$1/$program
  cp "$file" "$2/"
  "${STRIP:-strip}" "$2/$(basename "$file")"
done
cp "$root/LICENSE" "$2/LICENSE.txt"
cp -R "$root/packaging/licenses" "$2/licenses"
