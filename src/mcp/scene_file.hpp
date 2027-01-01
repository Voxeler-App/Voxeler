#pragma once

#include <filesystem>

#include "format/document.hpp"

// The one place that knows which files hold scenes.
namespace vxl::mcp {

bool is_scene(const std::filesystem::path& path);
// A .vxlr or .vox file. A sky image is only named, never opened.
Document read_scene(const std::filesystem::path& path);
// As .vxlr.
void write_scene(const std::filesystem::path& path, const Document& doc);
// For other programs.
void write_vox_scene(const std::filesystem::path& path, const Document& doc);

}  // namespace vxl::mcp
