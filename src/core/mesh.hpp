#pragma once

#include <string>
#include <vector>

#include "brickmap.hpp"
#include "format/document.hpp"

namespace vxl {

// Axis-aligned rectangle of same-colored faces. Corners are counter-clockwise seen from outside.
struct Quad {
    std::array<Vec3i, 4> corners;
    Vec3i normal;
    uint8_t color = 0;
};

std::vector<Quad> greedy_mesh(const VoxelModel& model);
std::vector<Quad> scene_mesh(const Document& doc, int frame);

enum class Body : uint8_t { Solid, Clear, Cloudy };
struct SceneFaces {
    std::vector<Quad> open;
    // Closes off a clear or cloudy body against a neighbor. Hidden, and in the same place as the neighbor's own.
    std::vector<Quad> touching;
};
// Faces light can reach, in world cells. Solid voxels show through clear ones.
SceneFaces faces_of(const BrickMap& map, const std::array<Body, 256>& bodies);
// Rectangles all around the voxels of these colors. Colors do not split them, so theirs are meaningless.
std::vector<Quad> outline(const BrickMap& map, const std::array<bool, 256>& inside);

// The surface of the voxels with its steps relaxed. Points move by less than a voxel, and by less still where the body or a gap is thin.
struct SmoothMesh {
    struct Face {
        std::array<int, 4> points{};
        uint8_t color = 0;
    };
    std::vector<Vec3f> points, normals;
    std::vector<Face> faces;
};
SmoothMesh smooth_mesh(const BrickMap& map);

// Refuses to write a file without a single face.
void check_not_empty(size_t faces);
// Opens every .obj file of voxels, so that they come back at their own size.
inline const std::string kVoxelUnits = "# One unit is one voxel\n";
// Z-up voxel space becomes Y-up. Colors come from a 256x1 palette image referenced by the material.
std::string obj_text(const std::vector<Quad>& quads, const std::string& material_file);
std::string obj_text(const SmoothMesh& mesh, const std::string& material_file);
std::string mtl_text(const std::string& palette_image);
std::string ply_text(const std::vector<Quad>& quads, const Palette& palette);

}  // namespace vxl
