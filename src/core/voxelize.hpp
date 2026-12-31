#pragma once

#include <array>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "import.hpp"

namespace vxl {

inline constexpr int kMaxMeshSide = 4096;
inline constexpr size_t kMaxPicturePixels = size_t{1} << 26;  // of all pictures of a mesh together

struct MeshSurface {
    std::string name;
    Rgba color{200, 200, 200, 255};
    std::string picture;  // name of its file, empty without one
};
struct ColoredMesh {
    struct Triangle {
        std::array<int, 3> points{};
        std::array<int, 3> places{-1, -1, -1};  // on the picture
        int surface = 0;
    };
    std::vector<Vec3f> points;
    std::vector<Rgba> point_colors;  // one per point, or none at all
    std::vector<std::array<float, 2>> places;
    std::vector<Triangle> triangles;
    std::vector<MeshSurface> surfaces;
    std::vector<std::string> libraries;  // files that describe the surfaces
    bool in_voxels = false;              // one unit is one voxel, as Voxeler writes them
};

// Wavefront .obj.
ColoredMesh read_obj(const std::string& text);
// Fills in colors and pictures from the text of an .mtl file.
ColoredMesh with_library(ColoredMesh mesh, const std::string& text);
// Stands a mesh upright whose y points up.
ColoredMesh with_z_up(ColoredMesh mesh);

// A file that another one names. It only counts when it lies in the same folder or below, wherever links lead.
std::optional<std::filesystem::path> file_beside(const std::filesystem::path& file, const std::string& name);
// Halved until it has no more than so many pixels.
Image at_most(Image picture, size_t pixels);

// The size to import a mesh at when nothing else is asked for. One voxel per unit, unless that makes a foreign mesh tiny or huge.
int usual_mesh_size(const ColoredMesh& mesh);

// The voxels its surface goes through, as thin as it can be without letting anything pass from one side to the other.
// Pictures go by the name the mesh uses. Surfaces whose picture is missing show their plain color.
std::vector<ColoredVoxel> voxels_from_mesh(const ColoredMesh& mesh, std::map<std::string, Image> pictures, int longest_side);

}  // namespace vxl
