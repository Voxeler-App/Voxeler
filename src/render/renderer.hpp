#pragma once

#include <optional>
#include <string>

#include "camera.hpp"
#include "core/brickmap.hpp"
#include "core/render_settings.hpp"
#include "gpu/gpu.hpp"

namespace vxl {

struct SkyImage {
    int width = 0, height = 0;
    std::vector<float> rgb;
};

struct EditViewOptions {
    bool show_walls = true;
    bool show_edges = true;
    Vec3f background{0.11f, 0.12f, 0.14f};
};

// Voxels and colors on the GPU, shared by the edit view and the path tracer.
struct SceneTextures {
    gpu::TexturePtr index, atlas, palette, materials, emitters;
    Vec3i origin, bricks;
    int emitter_count = 0;
};

class Renderer {
public:
    Renderer(gpu::Device& device, gpu::Format output_format);

    void set_voxels(const BrickMap& map);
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
    void draw_render(const gpu::TexturePtr& target, const RenderSettings& settings, bool denoise);
    Vec3i render_size() const { return render_size_; }
    std::vector<float> read_mean_light();

private:
    struct Accumulation {
        gpu::TexturePtr color, albedo, normal;
    };

    void ensure(gpu::TexturePtr& texture, const gpu::TextureDesc& desc);

    gpu::Device& device_;
    gpu::PipelinePtr edit_view_, path_trace_, denoise_, film_;
    SceneTextures scene_;
    gpu::TexturePtr sky_image_, sky_cdf_;
    bool has_sky_image_ = false;
    std::array<Accumulation, 2> sums_;
    std::array<gpu::TexturePtr, 2> filtered_;
    Vec3i render_size_{};
    int samples_ = 0;
};

}  // namespace vxl
