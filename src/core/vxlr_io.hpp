#pragma once

#include <cstddef>
#include <span>
#include <vector>

#include "document.hpp"

namespace vxl {

// Voxeler's own files, described in docs/FORMAT.md. They hold everything a document has, with objects of any size in one piece.
Document read_vxlr(std::span<const std::byte> bytes);
std::vector<std::byte> write_vxlr(const Document& doc);

// Reads a .vxlr or a .vox file, whichever it is.
Document read_scene(std::span<const std::byte> bytes);

}  // namespace vxl
