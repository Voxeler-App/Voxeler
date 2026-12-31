#pragma once

#include <cstddef>
#include <filesystem>
#include <span>
#include <string_view>
#include <vector>

#include "format/document.hpp"

namespace vxl {

// Objects larger than a model can be in the file are cut into tiles, and put together again.
Document read_vox(std::span<const std::byte> bytes);
std::vector<std::byte> write_vox(const Document& doc);

// Reads a .vxlr or a .vox file, whichever it is.
Document read_scene(std::span<const std::byte> bytes);

std::vector<std::byte> read_file(const std::filesystem::path& path);
// Writes to a sibling temp file, then renames, so a failed save never truncates the original. Links and access rights stay.
void write_file(const std::filesystem::path& path, std::span<const std::byte> bytes);
void write_text(const std::filesystem::path& path, std::string_view text);

}  // namespace vxl
