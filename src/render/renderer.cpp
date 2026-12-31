#include "renderer.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>
#include <numeric>

#include "core/errors.hpp"
#include "core/material.hpp"
#include "generated/shaders.hpp"
#include "lighting.hpp"

namespace vxl {
namespace {

constexpr int kEmitterRow = 2048;
constexpr size_t kSkyTexelsAtOnce = size_t{1} << 17;
constexpr int kSurfaceSamples = 16;
constexpr int kUsualSamples = 64;
constexpr float kAcceptedNoise = 0.006f;  // with that many. Tried out: twice as much costs quality, and less hardly saves any
constexpr int kFilterPasses = 5;  // odd, see Picture::filtered_
constexpr int kPixelsAtOnce = 1 << 19;  // more can take a graphics chip so long that it gives up

Vec4 vec4(Vec3f v, float w) { return {v.x, v.y, v.z, w}; }

struct EditUniforms {
    Vec4 eye, right, up, forward, resolution;
    std::array<Vec4, 3> to_model;
    Vec4i bricks;
    Vec4 box, background;
    Vec4i other_bricks;
    Vec4 other_shift, corner, sheet;
};
struct DenoiseUniforms {
    Vec4i step;
};
struct PassUniforms {
    Vec4 values;
};
struct NoiseUniforms {
    Vec4 noise, film;
};
struct FilmUniforms {
    Vec4 film, placement, shown;
};

template <typename T>
std::span<const std::byte> bytes(const std::vector<T>& v) {
    return std::as_bytes(std::span<const T>(v));
}

std::vector<Vec4> material_rows(const Materials& materials) {
    std::vector<Vec4> rows(512);
    for (size_t i = 0; i < 256; ++i) {
        const Material m = material_from(materials[i]);
        rows[i] = {static_cast<float>(m.kind), std::clamp(m.roughness, 0.0f, 1.0f), std::clamp(m.metalness, 0.0f, 1.0f), std::max(m.refraction, 1.0f)};
        rows[i + 256] = {std::clamp(m.transparency, 0.0f, 1.0f), extinction_of(m), radiance_of(m), 0.0f};
    }
    return rows;
}

LightColors light_colors_of(const Materials& materials) {
    LightColors out;
    out.clear.set(0);
    for (size_t i = 1; i < 256; ++i) {
        const Material m = material_from(materials[i]);
        out.emitting.set(i, radiance_of(m) > 0.0f);
        out.clear.set(i, m.kind == MaterialKind::Glass);
    }
    return out;
}

// Every emissive voxel with an open side, so light sampling and random hits agree on the light set.
std::vector<Vec4> emitter_list(const BrickMap& map, const LightColors& colors) {
    std::vector<Vec4> out;
    if (colors.emitting.none()) return out;
    size_t entry = 0;
    for_each_cell(map.bricks, [&](Vec3i b) {
        if (!(map.index[entry++] & kBrickOccupied)) return;
        for_each_cell({kBrickSize, kBrickSize, kBrickSize}, [&](Vec3i q) {
            const Vec3i p = b * kBrickSize + q;
            const uint8_t color = color_at(map, p);
            if (!colors.emitting[color]) return;
            for (int a = 0; a < 3; ++a)
                if (colors.clear[color_at(map, p + unit_axis(a))] || colors.clear[color_at(map, p - unit_axis(a))]) {
                    out.push_back(vec4(to_float(p), static_cast<float>(color)));
                    return;
                }
        });
    });
    return out;
}

}  // namespace

Renderer::Renderer(gpu::Device& device, gpu::Format output_format) : device_(device) {
    using gpu::Format;
    edit_view_ = device.create_fullscreen_pipeline({shaders::fullscreen_vert, shaders::edit_view_frag, {output_format}, 5});
    path_trace_ = device.create_fullscreen_pipeline({shaders::fullscreen_vert, shaders::path_trace_frag, {Format::RGBA32F, Format::RGBA32F, Format::RGBA32F}, 12});
    noise_ = device.create_fullscreen_pipeline({shaders::fullscreen_vert, shaders::noise_frag, {Format::RGBA32F}, 2});
    denoise_ = device.create_fullscreen_pipeline({shaders::fullscreen_vert, shaders::denoise_frag, {Format::RGBA32F}, 3});
    resolve_ = device.create_fullscreen_pipeline({shaders::fullscreen_vert, shaders::resolve_frag, {Format::RGBA32F}, 2});
    bloom_down_ = device.create_fullscreen_pipeline({shaders::fullscreen_vert, shaders::bloom_down_frag, {Format::RGBA32F}, 1});
    bloom_up_ = device.create_fullscreen_pipeline({shaders::fullscreen_vert, shaders::bloom_up_frag, {Format::RGBA32F}, 2});
    film_ = device.create_fullscreen_pipeline({shaders::fullscreen_vert, shaders::film_frag, {output_format}, 2});
    black_ = device.create_texture({{1, 1, 1}, Format::RGBA32F});
    palette_ = device.create_texture({{256, 1, 1}, Format::RGBA8});
    materials_ = device.create_texture({{256, 2, 1}, Format::RGBA32F});
    forget_all();
}

void Renderer::forget_all() {
    device_.upload_all(black_, bytes(std::vector<Vec4>(1)));
    upload_sky(picture_, {1, 1, {0.0f, 0.0f, 0.0f}});
    has_sky_image_ = false;
    baked_air_.reset();
    model_bricks_ = {};
    model_ = {};
    set_palette({});
    set_model(nullptr, nullptr);
    const BrickMap nothing = brickmap_of_instances({}, {});
    set_surroundings(nothing);
    set_scene(nothing, {});
}

void Renderer::ensure(gpu::TexturePtr& texture, const gpu::TextureDesc& desc) {
    if (!texture || texture->desc().size != desc.size) texture = device_.create_texture(desc);
}

void Renderer::upload_index(VoxelTextures& voxels, const BrickMap& map, const Box& changed) {
    voxels.origin = map.origin;
    voxels.bricks = map.bricks;
    if (changed == Box{{}, map.bricks}) return device_.upload_all(voxels.index, bytes(map.index));
    const Vec3i size = changed.size();
    std::vector<uint32_t> part;
    part.reserve(static_cast<size_t>(volume(size)));
    for (int z = changed.lo.z; z < changed.hi.z; ++z)
        for (int y = changed.lo.y; y < changed.hi.y; ++y) {
            const auto row = map.index.begin() + changed.lo.x + std::ptrdiff_t{map.bricks.x} * (y + std::ptrdiff_t{map.bricks.y} * z);
            part.insert(part.end(), row, row + size.x);
        }
    device_.upload(voxels.index, std::array{gpu::TexelBlock{changed.lo, size, bytes(part)}});
}

// Bricks next to each other in the atlas go as one block. `ids` are ascending.
void Renderer::upload_bricks(const gpu::TexturePtr& atlas, const BrickMap& map, std::span<const uint32_t> ids) {
    std::vector<gpu::TexelBlock> blocks;
    for (size_t i = 0; i < ids.size();) {
        const uint32_t first = ids[i];
        uint32_t count = 1;
        while (i + count < ids.size() && ids[i + count] == first + count && (first + count) % kAtlasDepth != 0) ++count;
        blocks.push_back({atlas_cell(first), {kBrickSize, kBrickSize, kBrickSize * static_cast<int>(count)}, std::as_bytes(std::span(&map.atlas[first], count))});
        i += count;
    }
    if (!blocks.empty()) device_.upload(atlas, blocks);
}

void Renderer::upload_voxels(VoxelTextures& voxels, const BrickMap& map, size_t room) {
    // Both or none, so that one that does not fit leaves what was there.
    VoxelTextures fitting = voxels;
    ensure(fitting.index, {map.bricks, gpu::Format::R32Uint, true});
    ensure(fitting.atlas, {atlas_size(room), gpu::Format::RG8Uint, true});
    voxels = fitting;
    std::vector<uint32_t> all(map.atlas.size());
    std::iota(all.begin(), all.end(), 0u);
    upload_index(voxels, map, {{}, map.bricks});
    upload_bricks(voxels.atlas, map, all);
}

void Renderer::set_model(ModelPtr model, ModelPtr marks) {
    const ModelBricks::Change change = model_bricks_.show(std::move(model), std::move(marks));
    const BrickMap& map = model_bricks_.map();
    const size_t needed = map.atlas.size();
    if (!model_.atlas || model_.bricks != map.bricks || volume(model_.atlas->desc().size) < static_cast<int64_t>(needed) * int64_t{kBrickSize} * kBrickSize * kBrickSize) {
        // Room to grow, so that most strokes keep the texture: 32 MB, or a quarter more than there is.
        const size_t room = std::max(size_t{1} << 15, needed + needed / 4);
        upload_voxels(model_, map, std::min({room, static_cast<size_t>(volume(map.bricks)), kMaxBricks}));
        return;
    }
    if (change.index) upload_index(model_, map, *change.index);
    upload_bricks(model_.atlas, map, change.bricks);
}

void Renderer::set_surroundings(const BrickMap& map) { upload_voxels(surroundings_, map, map.atlas.size()); }

void Renderer::set_palette(const Palette& palette) {
    device_.upload_all(palette_, std::as_bytes(std::span(palette)));
    ++scene_version_;
}

void Renderer::set_scene(const BrickMap& map, const Materials& materials) {
    light_colors_ = light_colors_of(materials);
    std::vector<Vec4> emitters = emitter_list(map, light_colors_);
    const int count = static_cast<int>(emitters.size()), rows = std::max(1, (count + kEmitterRow - 1) / kEmitterRow);
    emitters.resize(static_cast<size_t>(rows) * kEmitterRow);
    ensure(emitters_, {{kEmitterRow, rows, 1}, gpu::Format::RGBA32F});
    upload_voxels(scene_, map, map.atlas.size());
    device_.upload_all(emitters_, bytes(emitters));
    emitter_count_ = count;
    set_materials(materials);
}

bool Renderer::set_materials(const Materials& materials) {
    if (light_colors_of(materials) != light_colors_) return false;
    device_.upload_all(materials_, bytes(material_rows(materials)));
    ++scene_version_;
    return true;
}

void Renderer::upload_sky(Sky& sky, const SkyImage& image) {
    if (image.width < 1 || image.height < 1 || image.rgb.size() != static_cast<size_t>(image.width) * static_cast<size_t>(image.height) * 3)
        throw InvalidArgument("sky image has the wrong size");
    const auto w = static_cast<size_t>(image.width), h = static_cast<size_t>(image.height);
    const auto importance = [&](size_t x, size_t y) {
        const float* c = &image.rgb[(y * w + x) * 3];
        const double sine = std::sin(std::numbers::pi * (static_cast<double>(y) + 0.5) / static_cast<double>(h));
        return (0.2126 * static_cast<double>(c[0]) + 0.7152 * static_cast<double>(c[1]) + 0.0722 * static_cast<double>(c[2]) + 1e-6) * sine;
    };
    std::vector<double> row_sums(h);
    for (size_t y = 0; y < h; ++y)
        for (size_t x = 0; x < w; ++x) row_sums[y] += importance(x, y);
    const double total = std::accumulate(row_sums.begin(), row_sums.end(), 0.0);
    std::vector<float> rows(h, 1.0f);
    double running = 0.0;
    for (size_t y = 0; y + 1 < h; ++y) rows[y] = static_cast<float>((running += row_sums[y]) / total);

    sky.plain = plain_sky_like(image);
    ensure(sky.image, {{image.width, image.height, 1}, gpu::Format::RGBA32F});
    ensure(sky.columns, {{image.width, image.height, 1}, gpu::Format::R32Uint});
    ensure(sky.rows, {{image.height, 1, 1}, gpu::Format::R32Uint});
    device_.upload_all(sky.rows, bytes(rows));
    // In parts, as all at once would take several times the size of the image.
    const size_t part = std::max<size_t>(kSkyTexelsAtOnce / w, 1);
    std::vector<Vec4> texels;
    std::vector<float> columns;
    for (size_t first = 0; first < h; first += part) {
        const size_t end = std::min(first + part, h);
        texels.clear();
        columns.clear();
        for (size_t y = first; y < end; ++y) {
            running = 0.0;
            for (size_t x = 0; x < w; ++x) {
                const float* c = &image.rgb[(y * w + x) * 3];
                const double here = importance(x, y);
                running += here;
                texels.push_back({c[0], c[1], c[2], static_cast<float>(here / total * static_cast<double>(w * h))});
                columns.push_back(x + 1 == w ? 1.0f : static_cast<float>(running / row_sums[y]));
            }
        }
        const Vec3i at{0, static_cast<int>(first), 0}, size{image.width, static_cast<int>(end - first), 1};
        device_.upload(sky.image, std::array{gpu::TexelBlock{at, size, bytes(texels)}});
        device_.upload(sky.columns, std::array{gpu::TexelBlock{at, size, bytes(columns)}});
        if (part < h) device_.submit();
    }
}

void Renderer::set_sky_image(const SkyImage& image) {
    upload_sky(picture_, image);
    has_sky_image_ = true;
    ++scene_version_;
}

void Renderer::drop_sky_image() {
    has_sky_image_ = false;
    ++scene_version_;
}

void Renderer::draw_edit_view(const gpu::TexturePtr& target, const Camera& camera, const Placement& placement, const EditViewOptions& options) {
    const Vec3i size = target->desc().size;
    const Vec3f low = to_float(placement.bounds.lo), box = to_float(placement.bounds.hi - placement.bounds.lo);
    const Vec3f around = to_float(surroundings_.origin);
    const float reach = std::max(reach_of(camera, low, low + box), reach_of(camera, around, around + to_float(surroundings_.bricks * kBrickSize)));
    const CameraFrame f = camera_frame(camera, static_cast<float>(size.x) / static_cast<float>(size.y), reach);
    const Rotation back = placement.rotation.transposed();
    EditUniforms u{vec4(f.eye - low, f.orthographic ? 1.0f : 0.0f), vec4(f.right, 0.0f), vec4(f.up, 0.0f), vec4(f.forward, 0.0f),
                   {static_cast<float>(size.x), static_cast<float>(size.y), 0.0f, 0.0f},
                   {},
                   {model_.bricks.x, model_.bricks.y, model_.bricks.z, 0},
                   vec4(box, options.show_walls ? 1.0f : 0.0f), vec4(options.background, options.show_edges ? 1.0f : 0.0f),
                   {surroundings_.bricks.x, surroundings_.bricks.y, surroundings_.bricks.z, 0},
                   vec4(low - around, options.fade_surroundings), vec4(low, options.show_ground ? 1.0f : 0.0f), {}};
    if (options.plane) u.sheet = {static_cast<float>(options.plane->axis), static_cast<float>(options.plane->at) - low[options.plane->axis], 0.0f, 1.0f};
    for (size_t i = 0; i < 3; ++i) {
        const Vec3f row = to_float(back.rows[i]);
        u.to_model[i] = vec4(row, std::max(-dot(row, box), 0.0f));
    }
    device_.draw_fullscreen(std::array{target}, *edit_view_, std::array{model_.index, model_.atlas, palette_, surroundings_.index, surroundings_.atlas}, gpu::bytes_of(u));
}

Picture Renderer::create_picture(int width, int height, const Sampling& sampling) {
    if (width < 1 || height < 1 || width > 16384 || height > 16384) throw InvalidArgument("render size out of range: " + std::to_string(width) + "x" + std::to_string(height));
    Picture p;
    p.size_ = {width, height, 1};
    p.even_ = sampling.even;
    p.adaptive_ = sampling.adaptive;
    return p;
}

const gpu::TexturePtr& Renderer::target_in(gpu::TexturePtr& place, Vec3i size) {
    if (!place) place = device_.create_texture({size, gpu::Format::RGBA32F, false, true});
    return place;
}

// Everything the traced light depends on, but for the voxels and colors.
TraceUniforms Renderer::uniforms_for(const Picture& picture, const Camera& camera, const RenderSettings& s) const {
    const float width = static_cast<float>(picture.size_.x), height = static_cast<float>(picture.size_.y);
    const bool panorama = camera.projection == Projection::Panorama;
    const Vec3f extent = to_float(scene_.bricks * kBrickSize), low = to_float(scene_.origin);
    const CameraFrame f = panorama ? panorama_frame(camera) : camera_frame(camera, width / height, reach_of(camera, low, low + extent));
    const Vec3f eye = f.eye - low;
    const float scene_size = length(extent);
    const float gap = std::max(dot(extent * 0.5f - eye, f.forward) - scene_size * 0.5f, 0.0f);

    // Samples spent on a sun that lights nothing are lost to the other lights.
    const Vec3f sun = sunlight_of(s), toward = sun_direction(s);
    const bool under_ground = s.ground && toward.z <= -std::sin(sun_radius(s));
    const bool shines = std::max({sun.x, sun.y, sun.z}) > 0.0f && !under_ground;

    const bool image = s.sky == SkyKind::Image && has_sky_image_, air = s.sky == SkyKind::Atmosphere;
    // Without its image, that sky is plain.
    RenderSettings sky = s;
    if (s.sky == SkyKind::Image && !image) sky.sky = SkyKind::Uniform;
    const Vec3f plain_sky = air ? air_.plain : (image ? picture_.plain : Vec3f{1.0f, 1.0f, 1.0f});
    const std::optional<Vec3f> behind = backdrop_light(sky, sky_scale(sky) * plain_sky);
    return {vec4(eye, panorama ? 2.0f : (f.orthographic ? 1.0f : 0.0f)), vec4(f.right, 0.0f), vec4(f.up, 0.0f), vec4(f.forward, 0.0f),
            {width, height, s.aperture, f.distance},
            {scene_.bricks.x, scene_.bricks.y, scene_.bricks.z, s.bounces},
            {0, emitter_count_, image || air ? 1 : 0, (s.ground ? 1 : 0) | (picture.even_ ? 0 : 2)},
            vec4(toward, std::cos(sun_radius(s))),
            vec4(sun, shines ? 1.0f : 0.0f),
            vec4(sky_scale(sky), sky_turn(sky)), vec4(s.ground_color, 0.0f),
            vec4(s.fog_color, fog_density(s, scene_size)),
            {s.fog_height * scene_size, std::clamp(s.fog_forward, -0.95f, 0.95f), static_cast<float>(s.scatter_bounces), s.sun_disk ? 1.0f : 0.0f},
            vec4(behind.value_or(Vec3f{}), behind ? 1.0f : (s.backdrop == Backdrop::Transparent ? 2.0f : 0.0f)),
            vec4(s.grid_color, s.show_grid ? s.grid_width : 0.0f), vec4(s.edge_color, s.show_edges ? s.edge_width : 0.0f),
            {static_cast<float>(s.blades), s.blade_rotation * 2.0f * std::numbers::pi_v<float>, s.grid_spacing, gap}};
}

bool Renderer::aim(Picture& picture, const Camera& camera, const RenderSettings& settings) {
    const bool in_air = settings.sky == SkyKind::Atmosphere;
    if (const Atmosphere air = atmosphere_of(settings); in_air && baked_air_ != air) {
        upload_sky(air_, sky_of(air));
        baked_air_ = air;
        ++scene_version_;
    }
    const TraceUniforms shot = uniforms_for(picture, camera, settings);
    if (picture.scene_version_ == scene_version_ && picture.shot_ == shot) return false;
    picture.scene_version_ = scene_version_;
    picture.shot_ = shot;
    picture.in_air_ = in_air;
    picture.samples_ = picture.rows_ = picture.checked_at_ = 0;
    picture.take_ = ++takes_;
    return true;
}

void Renderer::find_noise(Picture& p, const RenderSettings& s, const Sampling& sampling) {
    const bool due = p.samples_ >= Sampling::kLeast && std::has_single_bit(static_cast<unsigned>(p.samples_));
    if (!p.adaptive_ || !due || p.rows_ > 0 || p.samples_ >= sampling.most || p.checked_at_ == p.samples_) return;
    const Picture::Sums& sum = p.sums_[static_cast<size_t>(p.samples_ % 2)];
    const gpu::TexturePtr light = sampling.denoise ? denoised(p) : sum.color;
    // Who asks for four times the samples wants half the noise.
    const float accepted = kAcceptedNoise * std::sqrt(static_cast<float>(kUsualSamples) / static_cast<float>(sampling.most));
    const NoiseUniforms u{{static_cast<float>(p.samples_), sampling.denoise ? 1.0f : 0.0f, accepted, 0.0f}, {s.exposure, s.filmic ? 1.0f : 0.0f, s.gamma, 0.0f}};
    const gpu::TexturePtr& to = target_in(p.noisy_, {(p.size_.x + 7) / 8, (p.size_.y + 7) / 8, 1});
    device_.draw_fullscreen(std::array{to}, *noise_, std::array{light, sum.albedo}, gpu::bytes_of(u));
    p.checked_at_ = p.samples_;
}

int Renderer::trace(Picture& picture, int rows) {
    if (picture.take_ == 0) throw InvalidArgument("the picture has no view yet");
    if (rows < 1) throw InvalidArgument("rows to trace must be positive");
    TraceUniforms u = picture.shot_;
    u.counters[0] = picture.samples_;
    if (picture.focused()) u.counters[3] |= 4;
    const Sky& sky = picture.in_air_ ? air_ : picture_;
    // The first sample adds to nothing.
    const Picture::Sums from = picture.samples_ == 0 ? Picture::Sums{black_, black_, black_} : picture.sums_[static_cast<size_t>(picture.samples_ % 2)];
    Picture::Sums& to = picture.sums_[static_cast<size_t>((picture.samples_ + 1) % 2)];
    for (gpu::TexturePtr* sum : {&to.color, &to.albedo, &to.normal}) target_in(*sum, picture.size_);
    const gpu::Rows part{picture.rows_, std::min(rows, picture.size_.y - picture.rows_)};
    const bool whole = part.count == picture.size_.y;
    device_.draw_fullscreen(std::array{to.color, to.albedo, to.normal}, *path_trace_,
                            std::array{scene_.index, scene_.atlas, palette_, materials_, emitters_, sky.image, sky.columns, from.color, from.albedo, from.normal, sky.rows, picture.focused() ? picture.noisy_ : black_},
                            gpu::bytes_of(u), whole ? std::nullopt : std::optional(part));
    picture.rows_ += part.count;
    if (picture.rows_ == picture.size_.y) {
        picture.rows_ = 0;
        ++picture.samples_;
    }
    return part.count;
}

Picture Renderer::picture_of(const LightImage& light, const Camera& camera, const RenderSettings& settings) {
    const size_t texels = static_cast<size_t>(light.width) * static_cast<size_t>(light.height);
    if (light.rgba.size() != texels * 4 || (!light.noise.empty() && light.noise.size() != texels)) throw InvalidArgument("the picture does not have the size it says");
    Picture p = create_picture(light.width, light.height);
    aim(p, camera, settings);
    p.clean_ = light.noise.empty();
    std::vector<Vec4> color(texels), surface(texels, Vec4{1.0f, 1.0f, 1.0f, 1.0f});
    if (p.clean_) {
        p.samples_ = 1;
    } else {
        // The denoiser needs the surfaces, which only a trace of our own tells.
        while (p.samples_ < kSurfaceSamples) {
            trace(p, std::max(1, kPixelsAtOnce / p.size_.x));
            device_.submit();
        }
        const std::vector<std::byte> seen = device_.read_back(p.sums_[static_cast<size_t>(p.samples_ % 2)].albedo);
        std::copy(seen.begin(), seen.end(), std::as_writable_bytes(std::span(surface)).begin());
    }
    const auto samples = static_cast<float>(p.samples_);
    const auto brightness = [](const Vec4& c) { return c[0] * 0.2126f + c[1] * 0.7152f + c[2] * 0.0722f; };
    for (size_t i = 0; i < texels; ++i) {
        const float* from = &light.rgba[i * 4];
        Vec4 bare{};  // light divided by surface color
        for (size_t c = 0; c < 3; ++c) {
            color[i][c] = from[c] * samples;
            surface[i][c] = std::max(surface[i][c], 1e-3f * samples);
            bare[c] = color[i][c] / surface[i][c];
        }
        surface[i][3] = from[3] * samples;
        if (p.clean_) continue;
        const float shown = brightness({from[0], from[1], from[2], 0.0f}), mean = brightness(bare), scale = shown > 0.0f ? mean / shown : 0.0f;
        color[i][3] = surface[i][3] * (mean * mean + light.noise[i] * scale * scale * samples);
    }
    p.sums_[static_cast<size_t>((p.samples_ + 1) % 2)] = {};
    Picture::Sums& sums = p.sums_[static_cast<size_t>(p.samples_ % 2)];
    device_.upload_all(target_in(sums.color, p.size_), bytes(color));
    device_.upload_all(target_in(sums.albedo, p.size_), bytes(surface));
    return p;
}

bool Renderer::still_shows(const Picture& p, const Camera& camera, const RenderSettings& settings) const { return p.scene_version_ == scene_version_ && p.shot_ == uniforms_for(p, camera, settings); }

void Renderer::add_sample(Picture& picture, const Camera& camera, const RenderSettings& settings) {
    aim(picture, camera, settings);
    trace(picture, picture.size_.y);
}

float Renderer::draw_bloom(Picture& p, const RenderSettings& s) {
    if (s.bloom_size <= 0.0f || s.bloom_mix <= 0.0f) return 0.0f;
    if (p.bloom_levels_.empty()) {
        std::vector<gpu::TexturePtr> made, sums;
        for (Vec3i size = p.size_; made.empty() || std::min(size.x, size.y) > 4;) {
            size = {(size.x + 1) / 2, (size.y + 1) / 2, 1};
            target_in(made.emplace_back(), size);
            target_in(sums.emplace_back(), size);
        }
        p.bloom_levels_ = std::move(made);
        p.bloom_sums_ = std::move(sums);
    }
    const size_t levels = p.bloom_levels_.size();
    for (size_t i = 0; i < levels; ++i) {
        const PassUniforms u{{i == 0 ? s.bloom_threshold : 0.0f, s.bloom_stretch, 0.0f, 0.0f}};
        device_.draw_fullscreen(std::array{p.bloom_levels_[i]}, *bloom_down_, std::array{i == 0 ? p.filtered_[1] : p.bloom_levels_[i - 1]}, gpu::bytes_of(u));
    }
    // Each level blurs over a known share of the image height, so previews and large exports glow alike.
    const auto weight = [&](size_t i) {
        const float radius = std::exp2(static_cast<float>(i + 1)) / static_cast<float>(p.size_.y);
        const float off = std::log2(radius / (0.25f * s.bloom_size)) / 1.2f;
        return std::exp(-0.5f * off * off) + 1e-4f;
    };
    float total = weight(levels - 1);
    gpu::TexturePtr sum = p.bloom_levels_.back();
    for (size_t i = levels - 1; i-- > 0;) {
        const PassUniforms u{{weight(i), i + 2 == levels ? weight(levels - 1) : 1.0f, 0.0f, 0.0f}};
        device_.draw_fullscreen(std::array{p.bloom_sums_[i]}, *bloom_up_, std::array{p.bloom_levels_[i], sum}, gpu::bytes_of(u));
        sum = p.bloom_sums_[i];
        total += weight(i);
    }
    return s.bloom_mix / (levels == 1 ? 1.0f : total);
}

gpu::TexturePtr Renderer::denoised(Picture& p) {
    const Picture::Sums& sum = p.sums_[static_cast<size_t>(p.samples_ % 2)];
    gpu::TexturePtr light = sum.color;
    for (int pass = 0; pass < kFilterPasses; ++pass) {
        const DenoiseUniforms u{{1 << pass, p.samples_, pass == 0 ? 1 : 0, 0}};
        const gpu::TexturePtr& to = target_in(p.filtered_[static_cast<size_t>(pass % 2)], p.size_);
        device_.draw_fullscreen(std::array{to}, *denoise_, std::array{light, sum.albedo, sum.normal}, gpu::bytes_of(u));
        light = to;
    }
    return light;
}

void Renderer::draw_picture(const gpu::TexturePtr& target, Picture& p, const RenderSettings& s, bool denoise, Transparency transparency) {
    if (p.samples_ == 0) throw InvalidArgument("nothing rendered yet");
    const Picture::Sums& sum = p.sums_[static_cast<size_t>(p.samples_ % 2)];
    denoise = denoise && !p.clean_;
    const gpu::TexturePtr light = denoise ? denoised(p) : sum.color;
    const PassUniforms resolve{{s.exposure, static_cast<float>(p.samples_), denoise ? 1.0f : 0.0f, 0.0f}};
    const gpu::TexturePtr& resolved = target_in(p.filtered_[1], p.size_);
    device_.draw_fullscreen(std::array{resolved}, *resolve_, std::array{light, sum.albedo}, gpu::bytes_of(resolve));
    const float glow = draw_bloom(p, s);
    const gpu::TexturePtr& bloom = glow <= 0.0f ? black_ : (p.bloom_levels_.size() == 1 ? p.bloom_levels_.front() : p.bloom_sums_.front());

    const Vec3f out = to_float(target->desc().size), in = to_float(p.size_);
    const float scale = std::min(out.x / in.x, out.y / in.y);
    const FilmUniforms u{{glow, s.filmic ? 1.0f : 0.0f, s.gamma, s.vignette},
                         {std::floor((out.x - in.x * scale) * 0.5f), std::floor((out.y - in.y * scale) * 0.5f), scale, scale},
                         {transparency == Transparency::Checkerboard ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f}};
    device_.draw_fullscreen(std::array{target}, *film_, std::array{resolved, bloom}, gpu::bytes_of(u));
}

std::vector<float> Renderer::read_mean_light(const Picture& p) {
    const std::vector<std::byte> raw = device_.read_back(p.sums_[static_cast<size_t>(p.samples_ % 2)].color);
    std::vector<float> out(raw.size() / sizeof(float));
    std::copy(raw.begin(), raw.end(), std::as_writable_bytes(std::span(out)).begin());
    for (float& v : out) v /= static_cast<float>(p.samples_);
    return out;
}

}  // namespace vxl
