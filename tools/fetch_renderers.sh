#!/bin/sh
# Downloads one part of the other renderers into a new folder. "python" comes first, the others need it beside them.
# Usage: fetch_renderers.sh <renderers.txt> <part> <folder>
# The app runs this as well. Lines starting with @ are its progress.
set -eu
# The tools of the system first. Others of the same name take other arguments.
PATH=/usr/bin:/bin:/usr/sbin:/sbin:$PATH
list=$1 part=$2 target=$3
work=$target.part
command -v curl > /dev/null || { echo "Downloads need the program curl. Install it the way your system installs programs, then try again." >&2; exit 1; }
rm -rf "$work"
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/files" "$work/made"
total=$(awk -v part="$part" '$1 == part { sum += $2 } END { print sum + 0 }' "$list")
[ "$total" -gt 0 ] || { echo "There is no part called $part." >&2; exit 1; }

size_of() { if [ -f "$1" ]; then wc -c < "$1"; else echo 0; fi; }
is_intact() {
  if [ "$(uname)" = Darwin ]; then shasum -a 256 --check --status; else sha256sum --check --status; fi
}

got=0
while read -r name bytes checksum address; do
  [ "$name" = "$part" ] || continue
  file=$work/files/${address##*/}
  curl -q --fail --silent --show-error --location --proto '=https' --tlsv1.2 --retry 2 --connect-timeout 20 --speed-limit 1000 --speed-time 60 \
    --max-filesize "$bytes" --output "$file" "$address" < /dev/null &
  download=$!
  while kill -0 "$download" 2> /dev/null; do
    LC_ALL=C awk -v got="$((got + $(size_of "$file")))" -v total="$total" 'BEGIN { printf "@done %.4f\n", got / total }'
    sleep 0.25
  done
  # Some versions of curl report success after a failure when they may retry, so the size counts too.
  { wait "$download" && [ "$(size_of "$file")" -eq "$bytes" ]; } || { echo "The download from $(echo "$address" | cut -d/ -f3) failed. Check the connection and try again." >&2; exit 1; }
  echo "$checksum  $file" | is_intact || { echo "${address##*/} is not the file Voxeler was tested with, so it was thrown away." >&2; exit 1; }
  got=$((got + bytes))
done < "$list"

# Not every tar can read these.
unpack_into() {
  for wheel in "$work"/files/*.whl; do "$python" -E -s -B -m zipfile -e "$wheel" "$1"; done
}

echo "@doing Unpacking"
library=$work/made
python=$(dirname "$target")/python/bin/python3
if [ "$part" = python ]; then
  python=$work/made/bin/python3
  tar -xzf "$work"/files/*.tar.gz -C "$work/made" --strip-components 1
  library=$work/made/lib/python3.13
  # Nothing here is used to make a picture.
  rm -rf "$work"/made/include "$work"/made/share "$work"/made/lib/*tcl* "$work"/made/lib/*tk* "$work"/made/lib/itcl* "$work"/made/lib/thread* "$work"/made/lib/pkgconfig
  rm -rf "$library"/test "$library"/idlelib "$library"/tkinter "$library"/turtledemo "$library"/ensurepip "$library"/lib-dynload/_tkinter* "$library"/site-packages/*
  find "$work/made/bin" -mindepth 1 ! -name 'python3*' -delete
  unpack_into "$library/site-packages"
else
  unpack_into "$library"
  rm -rf "$library"/pyluxcoretest "$library"/pyluxcoretools "$library"/bpy/*/python/lib/python3.13/site-packages/pxr "$library"/bpy/*/datafiles/assets "$library"/bpy/*/datafiles/studiolights
fi
rm -rf "$work/files"
# A signed app must not change later, so everything is compiled now.
"$python" -E -s -m compileall -q --invalidation-mode unchecked-hash "$library"
# Tells which version this is.
awk -v part="$part" '$1 == part' "$list" > "$work/made/files.txt"
rm -rf "$target"
mv "$work/made" "$target"
