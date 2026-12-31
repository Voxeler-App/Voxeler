#pragma once

#include <array>
#include <map>
#include <string>
#include <vector>

#include "import.hpp"

namespace vxl {

inline constexpr int kMaxMeshSide = 4096;

struct MeshSurface {
    std::string name;
    Rgba color{200, 200, 200, 255};
    std::string picture;  // file name, empty without one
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
};

// Wavefront .obj. Points come out with z up.
ColoredMesh read_obj(const std::string& text, bool y_is_up);
// Fills in colors and pictures from the text of an .mtl file.
ColoredMesh with_library(ColoredMesh mesh, const std::string& text);

// The size to import an .obj file at when nothing else is asked for. One voxel per unit, as Voxeler writes them, unless that makes a foreign mesh tiny or huge.
int usual_mesh_size(const std::string& text);

// The voxels its surface goes through, as thin as it can be without letting anything pass from one side to the other.
// Pictures go by the name the mesh uses. Surfaces whose picture is missing show their plain color.
std::vector<ColoredVoxel> voxels_from_mesh(const ColoredMesh& mesh, const std::map<std::string, Image>& pictures, int longest_side);

}  // namespace vxl
