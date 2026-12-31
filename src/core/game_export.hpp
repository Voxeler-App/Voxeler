#pragma once

#include <string>

#include "colors.hpp"
#include "scene.hpp"
#include "unwrap.hpp"

namespace vxl {

struct GameOptions {
    float detail = 1.0f;  // share of the triangles the exact shape needs
    int levels = 1;       // each with half the triangles of the one before
    int texels = 1;       // per voxel
    bool separate = false;  // keep the objects of the scene apart
    bool animated = false;  // all frames instead of one
    friend bool operator==(const GameOptions&, const GameOptions&) = default;
};

struct GameLevel {
    TexturedMesh solid, clear;  // clear is glass
    float error = 0.0f;         // about how far it strays from the exact shape, in voxels
    size_t triangles() const { return (solid.indices.size() + clear.indices.size()) / 3; }
};
// In voxels, z up, around its pivot.
struct GameObject {
    // From this frame until the next one in the list.
    struct Stand {
        int frame = 0;
        Vec3f at;
        bool shown = true;
        friend bool operator==(const Stand&, const Stand&) = default;
    };
    struct Place {
        std::string name;
        int node = 0;               // what is shown there. It has several places when its voxels change, one in each mesh
        std::vector<Stand> stands;  // the first is for frame 0
        const Stand& stand(int frame) const;
    };
    std::vector<Place> places;  // where the scene shows it
    std::vector<GameLevel> levels;
    Vec3f scene_pivot;
    size_t plain_triangles = 0;  // two for each visible side of a voxel
};
struct GameModel {
    std::vector<GameObject> objects;
    int width = 0, height = 0;    // of the textures
    std::vector<uint8_t> colors;  // of each texel
    bool separate = false;
    int frames = 1, rate = kUsualRate;  // more than one is an animation, with this many in a second
};
// What the scene shows at this frame, or in all of them, each object around the middle of its underside. Copies of an object share their mesh.
// Voxels that change have a mesh for each of their looks, shown in turn.
GameModel game_model(const Document& doc, int frame, const GameOptions& options, const StopFlag& stop);

enum class Pivot { Feet, Center, Scene };  // middle of the underside, middle, or the scene's own origin
// `model` is one from above.
GameModel with_pivot(GameModel model, Pivot pivot);
// Those shown at this frame.
size_t triangles_of(const GameModel& model, size_t level, int frame = 0);
size_t plain_triangles_of(const GameModel& model, int frame = 0);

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
// Refers to the pictures by name. An empty one is left out. Throws when the model is animated.
struct ObjFiles {
    std::string model, material;
};
ObjFiles game_obj(const GameModel& model, const std::string& material_file, const std::string& color_file, const std::string& glow_file, float voxel_size);

}  // namespace vxl
