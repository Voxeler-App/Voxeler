#pragma once

#include <span>

#include "reduce.hpp"

namespace vxl {

struct Uv {
    float x = 0.0f, y = 0.0f;  // 0..1, from the top left of the image
};
// Flat shaded, with vertices split where normals or texture pieces meet.
struct TexturedMesh {
    std::vector<Vec3f> points, normals;
    std::vector<Uv> uvs;
    std::vector<uint32_t> indices;
};
struct TextureSource {
    TriangleMesh mesh;              // from the origin of the map
    const BrickMap* map = nullptr;  // where its colors come from
    std::array<bool, 256> inside{};
};
struct Unwrapped {
    int width = 0, height = 0;
    std::vector<uint8_t> colors;  // of every texel. Free space repeats what is near, so that smaller versions of the image stay clean
    std::vector<TexturedMesh> meshes;
};

// Lays the surfaces out flat in one image, without overlaps, and fills it with the colors of the nearest voxels.
Unwrapped unwrap(std::span<const TextureSource> sources, int texels_per_voxel, const StopFlag& stop);

}  // namespace vxl
