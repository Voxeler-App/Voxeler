#!/bin/sh
# Stands in for Python: reads the picture's size and leaves an even gray picture.
for folder; do :; done
pixels=$(sed 's/^{"width":\([0-9]*\),"height":\([0-9]*\),.*/\1 * \2/' "$folder/scene.json")
echo "some words of its own"
echo "@doing Building the scene"
echo "@done 0.5"
[ -s "$folder/corners.raw" ] || { echo "no voxels" >&2; exit 4; }
# Four bytes of '?' make the number 0.747.
tr '\0' '?' < /dev/zero | head -c $(($pixels * 16)) > "$folder/picture.raw"
echo "@done 1"
