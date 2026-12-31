#pragma once

#include "format/document.hpp"

namespace vxl {

// The largest model a .vox file can hold.
inline constexpr int kMaxTileSize = 256;

// Cuts larger models into tiles. The object becomes a group of them, which other programs can show, and remembers its size.
Document with_tiles(const Document& doc);
// Makes such groups one object again. Those that another program changed stay groups.
Document without_tiles(const Document& doc);

}  // namespace vxl
