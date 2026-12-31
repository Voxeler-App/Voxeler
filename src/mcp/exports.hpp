#pragma once

#include <cstddef>
#include <filesystem>
#include <vector>

#include "core/game_export.hpp"

namespace vxl::mcp {

struct ExportedFile {
    std::filesystem::path place;
    std::vector<std::byte> content;
};
using ExportedFiles = std::vector<ExportedFile>;

// Every visible voxel at this frame, with its own flat sides. The ending decides: .obj, .ply or .glb. An .obj may be rounded instead.
ExportedFiles mesh_files(const Document& doc, int frame, const std::filesystem::path& place, bool rounded);

struct GameOrder {
    GameOptions options;
    Pivot pivot = Pivot::Feet;
    float voxel_size = 0.1f;  // in meters
};
struct GameExport {
    ExportedFiles files;
    std::vector<size_t> triangles;  // of each level
    int texture_width = 0, texture_height = 0;
};
// The ending decides: .glb or .obj.
GameExport game_files(const Document& doc, int frame, const std::filesystem::path& place, const GameOrder& order);

}  // namespace vxl::mcp
