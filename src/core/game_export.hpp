#pragma once

#include <string>

#include "colors.hpp"
#include "unwrap.hpp"

namespace vxl {

struct GameOptions {
    float detail = 1.0f;  // share of the triangles the exact shape needs
    int levels = 1;       // each with half the triangles of the one before
    int texels = 1;       // per voxel
    bool separate = false;  // keep the objects of the scene apart
    friend bool operator==(const GameOptions&, const GameOptions&) = default;
};

struct GameLevel {
    TexturedMesh solid, clear;  // clear is glass
    size_t triangles() const { return (solid.indices.size() + clear.indices.size()) / 3; }
};
// In voxels, z up, around its pivot.
struct GameObject {
    struct Place {
        std::string name;
        Vec3f at;
    };
    std::vector<Place> places;  // where the scene shows it
    std::vector<GameLevel> levels;
    Vec3f scene_pivot;
};
struct GameModel {
    std::vector<GameObject> objects;
    int width = 0, height = 0;    // of the textures
    std::vector<uint8_t> colors;  // of each texel
    size_t plain_triangles = 0;   // two for each visible side of a voxel
    bool separate = false;
};
// What the scene shows at this frame, each object around the middle of its underside. Copies of an object share their mesh.
GameModel game_model(const Document& doc, int frame, const GameOptions& options, const StopFlag& stop);

enum class Pivot { Feet, Center, Scene };  // middle of the underside, middle, or the scene's own origin
// `model` is one from above.
GameModel with_pivot(GameModel model, Pivot pivot);
size_t triangles_of(const GameModel& model, size_t level);

struct GameTextures {
    Image color;    // alpha is below 255 on glass
    Image surface;  // green: roughness, blue: metal
    Image glow;     // empty when nothing glows
    float glow_strength = 1.0f;
};
GameTextures textures_of(const GameModel& model, const Palette& palette, const Materials& materials);

struct GamePictures {
    std::vector<std::byte> color, surface, glow;  // PNG files. The glow may be empty
};
// Y up and in meters, as engines expect.
std::vector<std::byte> game_glb(const GameModel& model, const GamePictures& pictures, float glow_strength, float voxel_size);
// Refers to the pictures by name. An empty one is left out.
struct ObjFiles {
    std::string model, material;
};
ObjFiles game_obj(const GameModel& model, const std::string& material_file, const std::string& color_file, const std::string& glow_file, float voxel_size);

}  // namespace vxl
