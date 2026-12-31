#pragma once

#include <filesystem>

#include "format/document.hpp"

// The one place that knows which files hold scenes.
namespace vxl::mcp {

// Both formats, by the ending. A sky image is only named, never opened.
Document read_scene(const std::filesystem::path& path);
void write_scene(const std::filesystem::path& path, const Document& doc);

}  // namespace vxl::mcp
