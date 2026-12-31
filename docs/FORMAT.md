# The .vxlr file format

Version 1. Written and read by `src/format/vxlr_io.cpp`; voxels are packed in `src/format/voxel_coder.cpp`. Other programs can use the library
`voxeler_format`, which needs only the standard library.

All numbers are little endian. `i32` and `u32` have 4 bytes, `u64` has 8. Z points up.

| Kind | Bytes |
|---|---|
| `string` | `i32` length, then the bytes, UTF-8 |
| `dict` | `i32` count, then a `string` key and a `string` value for each. The keys are those of `.vox` files, and Voxeler's own begin with `_vxl_` |
| `vector` | `i32` x, y, z |
| `short` | 1 to 5 bytes with 7 bits each, the lowest first. All but the last byte have the eighth bit set |

## File

The 4 letters `VXLR`, `i32` version, then parts up to and including `END `. Each part:

| Bytes | |
|---|---|
| 4 | Name |
| 8 | `u64` size of the content |
| 4 | `u32` CRC-32 of name, size and content, as in PNG |
| | Content |

A reader refuses a file with another version, a wrong checksum, a part it does not know, or bytes after `END `. The version only changes when known
parts change. `PALT`, `MATL`, `NODE` and at least one `MODL` have to be there. Only `MODL` can be there several times. The order does not matter,
but for that of the models, which are numbered from 0.

## Parts

**`PALT`**: 256 colors, 4 bytes each: red, green, blue, alpha. Color 0 is empty space and never shown.

**`MATL`**: `i32` count, that many `dict`, then 256 bytes: which of them each color has.

**`NODE`**: `i32` count, then for each node `i32` id, 1 letter, `dict` attributes, and:

| Letter | Node | Content |
|---|---|---|
| `T` | Transform | `i32` child, `i32` count of keys, at least 1. Each key: `i32` frame, 1 byte rotation, `vector` translation, `dict` |
| `G` | Group | `i32` count, `i32` id of each child, which are transforms |
| `S` | Shape | `i32` count of keys, at least 1. Each key: `i32` frame, `i32` model, `dict` |

Attributes that Voxeler knows: `_name`, `_hidden` (1 when it is), `_vxl_tags` (one per line), and on the root `_vxl_rate` (frames per second of the
animation, 1 to 60, 8 without it).

Node 0 is the root, a transform. The child of a transform is a group or a shape. Every node has one parent. A key holds until the next one; the first
one also holds before its own frame.

The rotation byte is that of `.vox` files. Bits 0-1 and 2-3 are the columns of the entries in the first and second row that are not zero, the third row has
the column that is left. Bits 4, 5 and 6 are set when the entry of the first, second and third row is -1.

A model turns around the point `size / 2`, rounded down along each axis, and the translation is where that point lands.

**`MODL`**: one model, in blocks of 16x16x16 cells.

- `vector` size, 1 to 16384 each, and at most 2^35 cells
- `i32` count of blocks. Those without voxels are left out
- For each block a `short`: how many blocks are skipped since the one before. Blocks are numbered along x, then y, then z
- For each group of 64 blocks, the last one can have fewer: `i32` size in bytes
- The groups, packed as described below

**`RSET`**: `i32` count, then a `dict` each: light, camera, film and so on.

**`VIEW`**: `i32` count, then `i32` id and a `dict` each: stored views.

**`VOXF`**: what only `.vox` files have. `i32` version, `i32` count of chunks, for each 4 letters, `i32` size and content, `i32` size and children.

## Packed voxels

Each group stands for itself. Cells go along x, then y, then z in their block, one block after the other. Each is one byte: its color, or 0.

**Bits.** A range decoder like that of LZMA, with odds of 12 bits. `range` starts as 2^32 - 1, `code` as the first 5 bytes, highest first, of which
the first drops out. To read a bit with the odds `p`, which start as 2048:

    zero = (range >> 12) * p
    if code < zero:  bit = 0, range = zero,                 p += (4096 - p) >> 4
    else:            bit = 1, range -= zero, code -= zero,  p -= p >> 4
    while range < 2^24:  range <<= 8, code = code << 8 | next byte

After the last cell all bytes are used and `code` is 0.

**Cells.** `x`, `y` and `z` are the cells before this one along each axis, `xy`, `xz`, `yz` and `xyz` those before it along several. Cells outside of the
block count as 0.

    filled = (x != 0) | (y != 0) << 1 | (z != 0) << 2 | (xy != 0) << 3 | (xz != 0) << 4 | (yz != 0) << 5 | (xyz != 0) << 6
    same   = (x == y) | (x == z) << 1 | (y == z) << 2

1. The guesses are `y` if `y == z`, otherwise `x`; then `x`, `y`, `z`. One that was tried before is left out.
2. For each guess, read a bit with the odds `guess[number of guesses before][filled][same]`. If it is 1, the cell has that color.
3. If none was right, the color follows with its highest bit first. Start with `n = 1`, and 8 times read a bit with the odds `color[n]` and set
   `n = n * 2 + bit`. The color is `n - 256`.
