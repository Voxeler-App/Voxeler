#pragma once

#include <bitset>
#include <optional>
#include <string>

#include "atmosphere.hpp"
#include "camera.hpp"
#include "core/brickmap.hpp"
#include "core/edit_ops.hpp"
#include "core/render_settings.hpp"
#include "gpu/gpu.hpp"

namespace vxl {

enum class Transparency { Keep, Checkerboard };

struct EditViewOptions {
    bool show_walls = true;
    bool show_ground = true;  // with the axes of the scene
    bool show_edges = true;
    Vec3f background{0.11f, 0.12f, 0.14f};
    float fade_surroundings = 0.0f;  // 0..1
    std::optional<WorkPlane> plane{};
    friend bool operator==(const EditViewOptions&, const EditViewOptions&) = default;
};
// Where the edited model stands in the scene.
struct Placement {
    Box bounds;
    Rotation rotation;
    friend bool operator==(const Placement&, const Placement&) = default;
};

using Vec4 = std::array<float, 4>;
using Vec4i = std::array<int32_t, 4>;
struct TraceUniforms {
    Vec4 eye, right, up, forward, resolution;
    Vec4i bricks, counters;
    Vec4 sun, sun_light, sky_light, ground, fog, fog_shape, backdrop, grid, edge, lens;
    friend bool operator==(const TraceUniforms&, const TraceUniforms&) = default;
};

// Palette colors by what they do to light.
struct LightColors {
    std::bitset<256> emitting, clear;
    friend bool operator==(const LightColors&, const LightColors&) = default;
};

struct LightImage {
    int width = 0, height = 0;
    std::vector<float> rgba;   // linear, color multiplied by coverage, top row first
    std::vector<float> noise;  // variance of each brightness. Empty for a clean image
};

// How a picture gets its light.
struct Sampling {
    static constexpr int kLeast = 16;  // before a part can be left out. Fewer can miss light that comes rarely
    int most = 64;                     // samples for each pixel
    bool denoise = true;
    bool even = true;                  // spread evenly instead of at random
    bool adaptive = true;              // no more for parts without visible noise
    friend bool operator==(const Sampling&, const Sampling&) = default;
};

// A path traced image in progress. Light adds up over samples until the view, scene or lighting change.
class Picture {
public:
    Picture() = default;
    Picture(Picture&&) = default;
    Picture& operator=(Picture&&) = default;

    Vec3i size() const { return size_; }
    int samples() const { return samples_; }
    // Whether it can go on like this.
    bool follows(const Sampling& s) const { return even_ == s.even && adaptive_ == s.adaptive; }
    // On its noisy parts only.
    bool focused() const { return checked_at_ > 0; }
    // Differs between pictures and changes when the light starts over.
    int take() const { return take_; }

private:
    friend class Renderer;
    struct Sums {
        gpu::TexturePtr color, albedo, normal;
    };
    Vec3i size_{};
    int samples_ = 0;
    int rows_ = 0;  // done of the next sample
    int take_ = 0;
    TraceUniforms shot_{};
    int scene_version_ = -1;
    bool in_air_ = false;  // lit by the computed atmosphere
    bool clean_ = false;   // never denoised
    bool even_ = true, adaptive_ = true;  // see Sampling
    int checked_at_ = 0;                  // the samples when noise was last looked for
    gpu::TexturePtr noisy_;               // a texel for 8 x 8 pixels
    std::array<Sums, 2> sums_;
    std::array<gpu::TexturePtr, 2> filtered_;  // the last pass writes the first, which leaves the second for the picture in linear light
    std::vector<gpu::TexturePtr> bloom_levels_, bloom_sums_;
};

class Renderer {
public:
    Renderer(gpu::Device& device, gpu::Format output_format);
    // After a failure of the device: everything has to be set again, and pictures start over.
    void forget_all();

    // Edit view
    void set_palette(const Palette& palette);
    // `marks` is not 0 on highlighted voxels. Both may be null.
    void set_model(ModelPtr model, ModelPtr marks);
    void set_surroundings(const BrickMap& map);
    void draw_edit_view(const gpu::TexturePtr& target, const Camera& camera, const Placement& placement, const EditViewOptions& options);

    // Path tracing, with the same palette
    void set_scene(const BrickMap& map, const Materials& materials);
    // Of the same voxels. False when others than before give light or let it through. Then the scene has to be set again.
    bool set_materials(const Materials& materials);
    void set_sky_image(const SkyImage& image);
    void drop_sky_image();
    bool has_sky_image() const { return has_sky_image_; }
    Picture create_picture(int width, int height, const Sampling& sampling = {});
    // Sets what the picture shows. True when that is new, so the light starts over.
    bool aim(Picture& picture, const Camera& camera, const RenderSettings& settings);
    // Looks for noise that shows, now and then when the picture has enough samples to tell. Only those parts are traced from then on.
    void find_noise(Picture& picture, const RenderSettings& settings, const Sampling& sampling);
    // Traces the next rows, at most to the end of a sample. Returns how many.
    int trace(Picture& picture, int rows);
    void add_sample(Picture& picture, const Camera& camera, const RenderSettings& settings);
    // A finished picture from elsewhere, of what the renderer has now.
    Picture picture_of(const LightImage& light, const Camera& camera, const RenderSettings& settings);
    // False once the view, scene or lighting are no longer those of the picture.
    bool still_shows(const Picture& picture, const Camera& camera, const RenderSettings& settings) const;
    void draw_picture(const gpu::TexturePtr& target, Picture& picture, const RenderSettings& settings, bool denoise, Transparency transparency);
    std::vector<float> read_mean_light(const Picture& picture);

private:
    struct VoxelTextures {
        gpu::TexturePtr index, atlas;
        Vec3i origin, bricks;
    };
    struct Sky {
        gpu::TexturePtr image, columns, rows;
        Vec3f plain;  // lights the ground as much
    };

    void ensure(gpu::TexturePtr& texture, const gpu::TextureDesc& desc);
    void upload_index(VoxelTextures& voxels, const BrickMap& map, const Box& changed);
    void upload_bricks(const gpu::TexturePtr& atlas, const BrickMap& map, std::span<const uint32_t> ids);
    void upload_voxels(VoxelTextures& voxels, const BrickMap& map, size_t room);  // room for this many bricks
    void upload_sky(Sky& sky, const SkyImage& image);
    TraceUniforms uniforms_for(const Picture& picture, const Camera& camera, const RenderSettings& settings) const;
    gpu::TexturePtr denoised(Picture& picture);  // mean light divided by surface color, with its variance
    float draw_bloom(Picture& picture, const RenderSettings& settings);  // returns its strength
    const gpu::TexturePtr& target_in(gpu::TexturePtr& place, Vec3i size);  // made when first used, as each takes 16 bytes per pixel

    gpu::Device& device_;
    gpu::PipelinePtr edit_view_, path_trace_, noise_, denoise_, resolve_, bloom_down_, bloom_up_, film_;
    gpu::TexturePtr palette_, materials_, emitters_, black_;
    int emitter_count_ = 0;
    LightColors light_colors_;  // of the scene
    ModelBricks model_bricks_;
    VoxelTextures model_, surroundings_, scene_;
    Sky picture_, air_;
    bool has_sky_image_ = false;
    std::optional<Atmosphere> baked_air_;
    int scene_version_ = 0;  // grows with every change to what is traced
    int takes_ = 0;
};

}  // namespace vxl
