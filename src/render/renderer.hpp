#pragma once

#include <optional>
#include <string>

#include "atmosphere.hpp"
#include "camera.hpp"
#include "core/brickmap.hpp"
#include "core/render_settings.hpp"
#include "gpu/gpu.hpp"

namespace vxl {

enum class Transparency { Keep, Checkerboard };

struct EditViewOptions {
    bool show_walls = true;
    bool show_edges = true;
    Vec3f background{0.11f, 0.12f, 0.14f};
    float fade_surroundings = 0.0f;  // 0..1
};

struct VoxelTextures {
    gpu::TexturePtr index, atlas;
    Vec3i origin, bricks;
};
// Voxels and colors on the GPU, shared by the edit view and the path tracer.
struct SceneTextures : VoxelTextures {
    gpu::TexturePtr palette, materials, emitters;
    int emitter_count = 0;
};

class Renderer {
public:
    Renderer(gpu::Device& device, gpu::Format output_format);

    void set_voxels(const BrickMap& map);
    // For objects that only moved.
    void set_origin(Vec3i origin) { scene_.origin = origin; }
    // Extra voxels drawn by the edit view, around the ones being edited.
    void set_surroundings(const BrickMap& map);
    // Needs the voxels too, to find the light-emitting ones.
    void set_colors(const BrickMap& map, const Palette& palette, const std::array<Dict, 256>& materials);
    void set_sky_image(const SkyImage& image);
    bool has_sky_image() const { return has_sky_image_; }

    void draw_edit_view(const gpu::TexturePtr& target, const Camera& camera, Vec3i box_low, Vec3i box_high, const EditViewOptions& options);

    // Path tracing accumulates until the view, scene, settings or size change.
    void resize_render(int width, int height);
    void restart_render() { samples_ = 0; }
    void add_sample(const Camera& camera, const RenderSettings& settings);
    int samples() const { return samples_; }
    void draw_render(const gpu::TexturePtr& target, const RenderSettings& settings, bool denoise, Transparency transparency);
    Vec3i render_size() const { return render_size_; }
    std::vector<float> read_mean_light();

private:
    struct Accumulation {
        gpu::TexturePtr color, albedo, normal;
    };

    struct Sky {
        gpu::TexturePtr image, cdf;
    };

    void ensure(gpu::TexturePtr& texture, const gpu::TextureDesc& desc);
    void upload_voxels(VoxelTextures& voxels, const BrickMap& map);
    void upload_sky(Sky& sky, const SkyImage& image);
    float draw_bloom(const RenderSettings& settings);  // returns its strength

    gpu::Device& device_;
    gpu::PipelinePtr edit_view_, path_trace_, denoise_, resolve_, bloom_down_, bloom_up_, film_;
    SceneTextures scene_;
    VoxelTextures surroundings_;
    Sky picture_, air_;
    bool has_sky_image_ = false;
    std::optional<Atmosphere> baked_air_;
    gpu::TexturePtr no_bloom_;
    std::array<Accumulation, 2> sums_;
    std::array<gpu::TexturePtr, 2> filtered_;
    gpu::TexturePtr resolved_;
    std::vector<gpu::TexturePtr> bloom_levels_, bloom_sums_;
    Vec3i render_size_{};
    int samples_ = 0;
};

}  // namespace vxl
