#include "renderer.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "core/errors.hpp"
#include "core/material.hpp"
#include "generated/shaders.hpp"

namespace vxl {
namespace {

using Vec4 = std::array<float, 4>;
using Vec4i = std::array<int32_t, 4>;

constexpr int kEmitterRow = 2048;

Vec4 vec4(Vec3f v, float w) { return {v.x, v.y, v.z, w}; }

struct EditUniforms {
    Vec4 eye, right, up, forward, resolution;
    Vec4i bricks;
    Vec4 box_low, box_high, background;
    Vec4i other_bricks;
    Vec4 other_shift;
};
struct TraceUniforms {
    Vec4 eye, right, up, forward, resolution;
    Vec4i bricks, counters;
    Vec4 sun, sun_light, sky_light, ground, fog, fog_shape, backdrop, grid, edge, lens;
};
struct DenoiseUniforms {
    Vec4i step;
};
struct PassUniforms {
    Vec4 values;
};
struct FilmUniforms {
    Vec4 film, placement, shown;
};

template <typename T>
std::span<const std::byte> bytes(const std::vector<T>& v) {
    return std::as_bytes(std::span<const T>(v));
}

std::vector<Vec4> material_rows(const std::array<Dict, 256>& materials) {
    std::vector<Vec4> rows(512);
    for (size_t i = 0; i < 256; ++i) {
        const Material m = material_from(materials[i]);
        rows[i] = {static_cast<float>(m.kind), std::clamp(m.roughness, 0.0f, 1.0f), std::clamp(m.metalness, 0.0f, 1.0f), std::max(m.refraction, 1.0f)};
        rows[i + 256] = {std::clamp(m.transparency, 0.0f, 1.0f), std::max(m.density, 0.0f), radiance_of(m), 0.0f};
    }
    return rows;
}

// Every emissive voxel with an open side, so light sampling and random hits agree on the light set.
std::vector<Vec4> emitter_list(const BrickMap& map, const std::array<Dict, 256>& materials) {
    std::array<bool, 256> emits{}, clear{};
    clear[0] = true;
    for (size_t i = 1; i < 256; ++i) {
        const Material m = material_from(materials[i]);
        emits[i] = radiance_of(m) > 0.0f;
        clear[i] = m.kind == MaterialKind::Glass;
    }
    std::vector<Vec4> out;
    if (std::none_of(emits.begin(), emits.end(), [](bool e) { return e; })) return out;
    const Vec3i size = map.bricks * kBrickSize;
    const auto color_at = [&](Vec3i p) {
        const bool outside = p.x < 0 || p.y < 0 || p.z < 0 || p.x >= size.x || p.y >= size.y || p.z >= size.z;
        return outside ? size_t{0} : size_t{texel_at(map, p).color};
    };
    size_t entry = 0;
    for_each_cell(map.bricks, [&](Vec3i b) {
        if (!(map.index[entry++] & kBrickOccupied)) return;
        for_each_cell({kBrickSize, kBrickSize, kBrickSize}, [&](Vec3i q) {
            const Vec3i p = b * kBrickSize + q;
            const size_t color = color_at(p);
            if (!emits[color]) return;
            for (int a = 0; a < 3; ++a)
                if (clear[color_at(p + unit_axis(a))] || clear[color_at(p - unit_axis(a))]) {
                    out.push_back(vec4(to_float(p), static_cast<float>(color)));
                    return;
                }
        });
    });
    return out;
}

Vec3f sun_direction(const RenderSettings& s) {
    constexpr float kDegrees = std::numbers::pi_v<float> / 180.0f;
    const float e = s.sun_elevation * kDegrees, a = s.sun_azimuth * kDegrees;
    return {std::cos(e) * std::cos(a), std::cos(e) * std::sin(a), std::sin(e)};
}

}  // namespace

Renderer::Renderer(gpu::Device& device, gpu::Format output_format) : device_(device) {
    using gpu::Format;
    edit_view_ = device.create_fullscreen_pipeline({shaders::fullscreen_vert, shaders::edit_view_frag, {output_format}, 5});
    path_trace_ = device.create_fullscreen_pipeline({shaders::fullscreen_vert, shaders::path_trace_frag, {Format::RGBA32F, Format::RGBA32F, Format::RGBA32F}, 10});
    denoise_ = device.create_fullscreen_pipeline({shaders::fullscreen_vert, shaders::denoise_frag, {Format::RGBA32F}, 3});
    resolve_ = device.create_fullscreen_pipeline({shaders::fullscreen_vert, shaders::resolve_frag, {Format::RGBA32F}, 2});
    bloom_down_ = device.create_fullscreen_pipeline({shaders::fullscreen_vert, shaders::bloom_down_frag, {Format::RGBA32F}, 1});
    bloom_up_ = device.create_fullscreen_pipeline({shaders::fullscreen_vert, shaders::bloom_up_frag, {Format::RGBA32F}, 2});
    film_ = device.create_fullscreen_pipeline({shaders::fullscreen_vert, shaders::film_frag, {output_format}, 2});
    upload_sky(picture_, {1, 1, {0.0f, 0.0f, 0.0f}});
    no_bloom_ = device.create_texture({{1, 1, 1}, Format::RGBA32F});
    device.upload(no_bloom_, bytes(std::vector<Vec4>(1)));
    set_surroundings(brickmap_of_instances({}, {}));
}

void Renderer::ensure(gpu::TexturePtr& texture, const gpu::TextureDesc& desc) {
    if (!texture || texture->desc().size != desc.size) texture = device_.create_texture(desc);
}

void Renderer::upload_voxels(VoxelTextures& voxels, const BrickMap& map) {
    ensure(voxels.index, {map.bricks, gpu::Format::R32Uint, true});
    ensure(voxels.atlas, {map.atlas_size, gpu::Format::RG8Uint, true});
    device_.upload(voxels.index, bytes(map.index));
    device_.upload(voxels.atlas, bytes(map.atlas));
    voxels.origin = map.origin;
    voxels.bricks = map.bricks;
}

void Renderer::set_voxels(const BrickMap& map) {
    upload_voxels(scene_, map);
    restart_render();
}

void Renderer::set_surroundings(const BrickMap& map) { upload_voxels(surroundings_, map); }

void Renderer::set_colors(const BrickMap& map, const Palette& palette, const std::array<Dict, 256>& materials) {
    ensure(scene_.palette, {{256, 1, 1}, gpu::Format::RGBA8});
    ensure(scene_.materials, {{256, 2, 1}, gpu::Format::RGBA32F});
    device_.upload(scene_.palette, std::as_bytes(std::span(palette)));
    device_.upload(scene_.materials, bytes(material_rows(materials)));
    std::vector<Vec4> emitters = emitter_list(map, materials);
    scene_.emitter_count = static_cast<int>(emitters.size());
    const int rows = std::max(1, (scene_.emitter_count + kEmitterRow - 1) / kEmitterRow);
    emitters.resize(static_cast<size_t>(rows) * kEmitterRow);
    ensure(scene_.emitters, {{kEmitterRow, rows, 1}, gpu::Format::RGBA32F});
    device_.upload(scene_.emitters, bytes(emitters));
    restart_render();
}

void Renderer::upload_sky(Sky& sky, const SkyImage& image) {
    if (image.width < 1 || image.height < 1 || image.rgb.size() != static_cast<size_t>(image.width) * static_cast<size_t>(image.height) * 3)
        throw InvalidArgument("sky image has the wrong size");
    const auto w = static_cast<size_t>(image.width), h = static_cast<size_t>(image.height);
    std::vector<Vec4> texels(w * h), cdf(w * h);
    std::vector<double> row_sums(h);
    double total = 0.0;
    const auto importance = [&](size_t x, size_t y) {
        const float* c = &image.rgb[(y * w + x) * 3];
        const double sine = std::sin(std::numbers::pi * (static_cast<double>(y) + 0.5) / static_cast<double>(h));
        return (0.2126 * static_cast<double>(c[0]) + 0.7152 * static_cast<double>(c[1]) + 0.0722 * static_cast<double>(c[2]) + 1e-6) * sine;
    };
    for (size_t y = 0; y < h; ++y) {
        for (size_t x = 0; x < w; ++x) {
            row_sums[y] += importance(x, y);
            cdf[y * w + x][0] = static_cast<float>(row_sums[y]);
        }
        for (size_t x = 0; x < w; ++x) cdf[y * w + x][0] = static_cast<float>(static_cast<double>(cdf[y * w + x][0]) / row_sums[y]);
        cdf[y * w + w - 1][0] = 1.0f;
        total += row_sums[y];
    }
    double running = 0.0;
    for (size_t y = 0; y < h; ++y) {
        running += row_sums[y];
        cdf[y * w][1] = y + 1 == h ? 1.0f : static_cast<float>(running / total);
        for (size_t x = 0; x < w; ++x) {
            const float* c = &image.rgb[(y * w + x) * 3];
            texels[y * w + x] = {c[0], c[1], c[2], static_cast<float>(importance(x, y) / total * static_cast<double>(w * h))};
        }
    }
    const Vec3i size{image.width, image.height, 1};
    ensure(sky.image, {size, gpu::Format::RGBA32F});
    ensure(sky.cdf, {size, gpu::Format::RGBA32F});
    device_.upload(sky.image, bytes(texels));
    device_.upload(sky.cdf, bytes(cdf));
}

void Renderer::set_sky_image(const SkyImage& image) {
    upload_sky(picture_, image);
    has_sky_image_ = true;
    restart_render();
}

void Renderer::draw_edit_view(const gpu::TexturePtr& target, const Camera& camera, Vec3i box_low, Vec3i box_high, const EditViewOptions& options) {
    const Vec3i size = target->desc().size;
    const CameraFrame f = camera_frame(camera, static_cast<float>(size.x) / static_cast<float>(size.y));
    const Vec3f origin = to_float(scene_.origin);
    const EditUniforms u{vec4(f.eye - origin, f.orthographic ? 1.0f : 0.0f), vec4(f.right, 0.0f), vec4(f.up, 0.0f), vec4(f.forward, 0.0f),
                         {static_cast<float>(size.x), static_cast<float>(size.y), 0.0f, 0.0f},
                         {scene_.bricks.x, scene_.bricks.y, scene_.bricks.z, 0},
                         vec4(to_float(box_low) - origin, options.show_walls ? 1.0f : 0.0f),
                         vec4(to_float(box_high) - origin, options.show_edges ? 1.0f : 0.0f), vec4(options.background, 1.0f),
                         {surroundings_.bricks.x, surroundings_.bricks.y, surroundings_.bricks.z, 0},
                         vec4(origin - to_float(surroundings_.origin), options.fade_surroundings)};
    device_.draw_fullscreen(std::array{target}, *edit_view_, std::array{scene_.index, scene_.atlas, scene_.palette, surroundings_.index, surroundings_.atlas}, gpu::bytes_of(u));
}

void Renderer::resize_render(int width, int height) {
    const Vec3i size{width, height, 1};
    if (size == render_size_) return;
    if (width < 1 || height < 1 || width > 16384 || height > 16384) throw InvalidArgument("render size out of range: " + std::to_string(width) + "x" + std::to_string(height));
    const gpu::TextureDesc d{size, gpu::Format::RGBA32F, false, true};
    for (Accumulation& s : sums_) s = {device_.create_texture(d), device_.create_texture(d), device_.create_texture(d)};
    for (gpu::TexturePtr& t : filtered_) t = device_.create_texture(d);
    resolved_ = device_.create_texture(d);
    bloom_levels_.clear();
    bloom_sums_.clear();
    for (Vec3i level{(width + 1) / 2, (height + 1) / 2, 1};; level = {(level.x + 1) / 2, (level.y + 1) / 2, 1}) {
        const gpu::TextureDesc half{level, gpu::Format::RGBA32F, false, true};
        bloom_levels_.push_back(device_.create_texture(half));
        bloom_sums_.push_back(device_.create_texture(half));
        if (std::min(level.x, level.y) <= 4) break;
    }
    render_size_ = size;
    restart_render();
}

void Renderer::add_sample(const Camera& camera, const RenderSettings& s) {
    const bool panorama = camera.projection == Projection::Panorama;
    const CameraFrame f = panorama ? panorama_frame(camera) : camera_frame(camera, static_cast<float>(render_size_.x) / static_cast<float>(render_size_.y));
    const float focus = f.orthographic ? camera.distance + 4096.0f : camera.distance;
    const Vec3f extent = to_float(scene_.bricks * kBrickSize), eye = f.eye - to_float(scene_.origin);
    const float scene_size = length(extent);
    const float gap = std::max(dot(extent * 0.5f - eye, f.forward) - scene_size * 0.5f, 0.0f);

    const Sky* sky = &picture_;
    Vec3f sunlight = s.sun_color * (s.sun_intensity * std::numbers::pi_v<float>), sky_light = s.sky_color * s.sky_intensity;
    float turn = 0.0f;
    const bool picture = s.sky == SkyKind::Image && has_sky_image_, air = s.sky == SkyKind::Atmosphere;
    if (picture) {
        sky_light = Vec3f{1.0f, 1.0f, 1.0f} * s.image_intensity;
        turn = s.image_rotation;
    }
    if (air) {
        const Atmosphere a = atmosphere_of(s);
        if (baked_air_ != a) {
            upload_sky(air_, sky_of(a));
            baked_air_ = a;
        }
        sky = &air_;
        sky_light = sunlight;
        turn = -s.sun_azimuth / 360.0f;
        sunlight = sunlight * sun_tint(a);
    }
    const float backdrop = s.backdrop == Backdrop::Sky ? 0.0f : (s.backdrop == Backdrop::Color ? 1.0f : 2.0f);
    const TraceUniforms u{vec4(eye, panorama ? 2.0f : (f.orthographic ? 1.0f : 0.0f)), vec4(f.right, 0.0f), vec4(f.up, 0.0f), vec4(f.forward, 0.0f),
                          {static_cast<float>(render_size_.x), static_cast<float>(render_size_.y), s.aperture, focus},
                          {scene_.bricks.x, scene_.bricks.y, scene_.bricks.z, s.bounces},
                          {samples_, scene_.emitter_count, picture || air ? 1 : 0, s.ground ? 1 : 0},
                          vec4(sun_direction(s), std::cos(0.005f + 0.45f * std::clamp(s.sun_size, 0.0f, 1.0f))),
                          vec4(sunlight, s.sun_intensity > 0.0f ? 1.0f : 0.0f),
                          vec4(sky_light, turn), vec4(s.ground_color, 0.0f),
                          vec4(s.fog_color, 4.0f * s.fog * s.fog / scene_size),
                          {s.fog_height * scene_size, std::clamp(s.fog_forward, -0.95f, 0.95f), static_cast<float>(s.scatter_bounces), s.sun_disk ? 1.0f : 0.0f},
                          vec4(s.backdrop_color, backdrop),
                          vec4(s.grid_color, s.show_grid ? s.grid_width : 0.0f), vec4(s.edge_color, s.show_edges ? s.edge_width : 0.0f),
                          {static_cast<float>(s.blades), s.blade_rotation * 2.0f * std::numbers::pi_v<float>, s.grid_spacing, gap}};
    const Accumulation& from = sums_[static_cast<size_t>(samples_ % 2)];
    const Accumulation& to = sums_[static_cast<size_t>((samples_ + 1) % 2)];
    device_.draw_fullscreen(std::array{to.color, to.albedo, to.normal}, *path_trace_,
                            std::array{scene_.index, scene_.atlas, scene_.palette, scene_.materials, scene_.emitters, sky->image, sky->cdf, from.color, from.albedo, from.normal},
                            gpu::bytes_of(u));
    ++samples_;
}

float Renderer::draw_bloom(const RenderSettings& s) {
    if (s.bloom_size <= 0.0f || s.bloom_mix <= 0.0f) return 0.0f;
    const size_t levels = bloom_levels_.size();
    for (size_t i = 0; i < levels; ++i) {
        const PassUniforms u{{i == 0 ? s.bloom_threshold : 0.0f, s.bloom_stretch, 0.0f, 0.0f}};
        device_.draw_fullscreen(std::array{bloom_levels_[i]}, *bloom_down_, std::array{i == 0 ? resolved_ : bloom_levels_[i - 1]}, gpu::bytes_of(u));
    }
    // Each level blurs over a known share of the image height, so previews and large exports glow alike.
    const auto weight = [&](size_t i) {
        const float radius = std::exp2(static_cast<float>(i + 1)) / static_cast<float>(render_size_.y);
        const float off = std::log2(radius / (0.25f * s.bloom_size)) / 1.2f;
        return std::exp(-0.5f * off * off) + 1e-4f;
    };
    float total = weight(levels - 1);
    gpu::TexturePtr sum = bloom_levels_.back();
    for (size_t i = levels - 1; i-- > 0;) {
        const PassUniforms u{{weight(i), i + 2 == levels ? weight(levels - 1) : 1.0f, 0.0f, 0.0f}};
        device_.draw_fullscreen(std::array{bloom_sums_[i]}, *bloom_up_, std::array{bloom_levels_[i], sum}, gpu::bytes_of(u));
        sum = bloom_sums_[i];
        total += weight(i);
    }
    return s.bloom_mix / (levels == 1 ? 1.0f : total);
}

void Renderer::draw_render(const gpu::TexturePtr& target, const RenderSettings& s, bool denoise, Transparency transparency) {
    if (samples_ == 0) throw InvalidArgument("nothing rendered yet");
    const Accumulation& sum = sums_[static_cast<size_t>(samples_ % 2)];
    gpu::TexturePtr light = sum.color;
    if (denoise) {
        for (int pass = 0; pass < 5; ++pass) {
            const DenoiseUniforms u{{1 << pass, samples_, pass == 0 ? 1 : 0, 0}};
            const gpu::TexturePtr& to = filtered_[static_cast<size_t>(pass % 2)];
            device_.draw_fullscreen(std::array{to}, *denoise_, std::array{light, sum.albedo, sum.normal}, gpu::bytes_of(u));
            light = to;
        }
    }
    const PassUniforms resolve{{s.exposure, static_cast<float>(samples_), denoise ? 1.0f : 0.0f, 0.0f}};
    device_.draw_fullscreen(std::array{resolved_}, *resolve_, std::array{light, sum.albedo}, gpu::bytes_of(resolve));
    const float glow = draw_bloom(s);
    const gpu::TexturePtr& bloom = glow <= 0.0f ? no_bloom_ : (bloom_levels_.size() == 1 ? bloom_levels_.front() : bloom_sums_.front());

    const Vec3f out = to_float(target->desc().size), in = to_float(render_size_);
    const float scale = std::min(out.x / in.x, out.y / in.y);
    const FilmUniforms u{{glow, s.filmic ? 1.0f : 0.0f, s.gamma, s.vignette},
                         {std::floor((out.x - in.x * scale) * 0.5f), std::floor((out.y - in.y * scale) * 0.5f), scale, scale},
                         {transparency == Transparency::Checkerboard ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f}};
    device_.draw_fullscreen(std::array{target}, *film_, std::array{resolved_, bloom}, gpu::bytes_of(u));
}

std::vector<float> Renderer::read_mean_light() {
    const std::vector<std::byte> raw = device_.read_back(sums_[static_cast<size_t>(samples_ % 2)].color);
    std::vector<float> out(raw.size() / sizeof(float));
    std::copy(raw.begin(), raw.end(), std::as_writable_bytes(std::span(out)).begin());
    for (float& v : out) v /= static_cast<float>(samples_);
    return out;
}

}  // namespace vxl
