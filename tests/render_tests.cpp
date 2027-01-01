#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest.h>
#include <stb_image_write.h>

#include <fstream>
#include <limits>
#include <numbers>
#include <random>
#include <sstream>

#include "core/edit_ops.hpp"
#include "core/errors.hpp"
#include "core/material.hpp"
#include "core/paths.hpp"
#include "core/scene.hpp"
#include "core/vox_io.hpp"
#include "render/image_io.hpp"
#include "render/offline.hpp"
#include "render/renderer_parts.hpp"
#include "render/renderer.hpp"
#include "fixtures.hpp"

using namespace vxl;

namespace {

constexpr float kPi = std::numbers::pi_v<float>;

gpu::Device& device() {
    static const std::unique_ptr<gpu::Device> d = gpu::create_offscreen_device();
    return *d;
}

Renderer& renderer() {
    static Renderer r(device(), gpu::Format::RGBA8);
    return r;
}

struct Scene {
    VoxelModel model{{8, 8, 8}};
    Palette palette = starter_palette();
    Materials materials{};
    RenderSettings settings;
    Camera camera;
    SkyImage sky;
};

Scene white_cube(const Material& material) {
    Scene s;
    s.model = with_box(s.model, {2, 2, 2}, {5, 5, 5}, 1);
    s.palette[1] = {255, 255, 255, 255};
    s.materials[1] = with_material({}, material);
    s.settings.sun_intensity = 0.0f;
    s.settings.sky_intensity = 1.0f;
    s.settings.ground = false;
    s.settings.bounces = 16;
    s.camera = framed(s.camera, {2.0f, 2.0f, 2.0f}, {6.0f, 6.0f, 6.0f});
    return s;
}

// Mean radiance of a centered square of the image.
Vec3f center_light(const Scene& s, int size, int half, int samples) {
    Renderer& r = renderer();
    r.set_palette(s.palette);
    r.set_scene(brickmap_of_model(s.model), s.materials);
    if (!s.sky.rgb.empty()) r.set_sky_image(s.sky);
    Picture picture = r.create_picture(size, size);
    for (int i = 0; i < samples; ++i) {
        r.add_sample(picture, s.camera, s.settings);
        device().submit();
    }
    const std::vector<float> light = r.read_mean_light(picture);
    Vec3f sum;
    for (int y = size / 2 - half; y < size / 2 + half; ++y)
        for (int x = size / 2 - half; x < size / 2 + half; ++x) {
            const auto i = static_cast<size_t>(y * size + x) * 4;
            sum = sum + Vec3f{light[i], light[i + 1], light[i + 2]};
        }
    return sum / static_cast<float>(4 * half * half);
}

// Looks at one ground point from the side.
Scene ground_scene(Vec3f target) {
    Scene s;
    s.palette[1] = {255, 255, 255, 255};
    s.settings.sun_intensity = 0.0f;
    s.settings.sky_intensity = 0.0f;
    s.settings.ground_color = {1.0f, 1.0f, 1.0f};
    s.settings.bounces = 1;
    s.camera = {target, 0.4f, 0.35f, 40.0f, 0.5f};
    return s;
}

// Every material type, instances and a mirrored instance.
Document showcase() {
    Document d = new_document({24, 24, 12});
    VoxelModel m({24, 24, 12});
    m = with_box(m, {0, 0, 0}, {23, 23, 0}, 242);
    m = with_ball(m, {6, 6, 5}, 9, 40);
    m = with_box(m, {14, 3, 1}, {20, 9, 7}, 60);
    m = with_ball(m, {6, 17, 4}, 7, 90);
    m = with_box(m, {15, 15, 1}, {19, 19, 2}, 20);
    d = with_model(d, 0, m);
    Materials materials{};
    materials[40] = with_material({}, {MaterialKind::Metal, 0.15f, 1.0f, 0.0f, 1.5f, 0.0f, 0.0f, 0.0f});
    materials[60] = with_material({}, {MaterialKind::Glass, 0.0f, 0.0f, 0.95f, 1.5f, 0.02f, 0.0f, 0.0f});
    materials[20] = with_material({}, {MaterialKind::Emissive, 0.0f, 0.0f, 0.0f, 1.5f, 0.0f, 1.0f, 1.0f});
    d.materials = std::make_shared<Materials>(std::move(materials));
    const Added copy = duplicate_linked(d, 2, 0, {26, 0, 0});
    return with_transform(copy.doc, copy.node, 0, {{{Vec3i{0, 1, 0}, Vec3i{-1, 0, 0}, Vec3i{0, 0, 1}}}, {26, 0, 6}});
}

void dump_showcase(const std::filesystem::path& folder) {
    const Document d = showcase();
    const BrickMap map = brickmap_of_instances(d, flatten(d, 0));
    Renderer r(device(), gpu::Format::RGBA8);
    r.set_palette(d.palette);
    r.set_surroundings(map);
    r.set_scene(map, *d.materials);
    const Vec3i high = map.origin + map.bricks * kBrickSize;
    const Camera camera = framed({}, to_float(map.origin), to_float(high));
    const auto target = device().create_texture({{480, 320, 1}, gpu::Format::RGBA8, false, true});
    r.draw_edit_view(target, camera, {{map.origin, high}, {}}, {});
    write_file(folder / "edit.png", png_bytes(480, 320, device().read_back(target)));
    RenderSettings s;
    s.sky = SkyKind::Atmosphere;
    Picture picture = r.create_picture(480, 320);
    for (int i = 0; i < 64; ++i) {
        r.add_sample(picture, camera, s);
        device().submit();
    }
    r.draw_picture(target, picture, s, true, Transparency::Keep);
    write_file(folder / "render.png", png_bytes(480, 320, device().read_back(target)));
}

}  // namespace

TEST_CASE("furnace: white surfaces in uniform light are invisible") {
    const auto check_white = [](const Material& m, float tolerance) {
        const Vec3f c = center_light(white_cube(m), 64, 24, 256);
        CHECK(c.x == doctest::Approx(1.0f).epsilon(tolerance));
        CHECK(c.z == doctest::Approx(1.0f).epsilon(tolerance));
    };
    SUBCASE("diffuse") { check_white({}, 0.002f); }
    SUBCASE("mirror") { check_white({MaterialKind::Metal, 0.0f, 1.0f, 0.0f, 1.5f, 0.0f, 0.0f, 0.0f}, 0.002f); }
    SUBCASE("glass") { check_white({MaterialKind::Glass, 0.0f, 0.0f, 1.0f, 1.5f, 0.0f, 0.0f, 0.0f}, 0.02f); }
    SUBCASE("smooth plastic") { check_white({.kind = MaterialKind::Plastic, .roughness = 0.0f, .refraction = 1.5f}, 0.005f); }
    SUBCASE("rough plastic") { check_white({.kind = MaterialKind::Plastic, .roughness = 0.4f, .refraction = 1.5f}, 0.02f); }
    SUBCASE("clear wax") { check_white({.kind = MaterialKind::Wax, .roughness = 0.0f, .refraction = 1.5f, .density = 0.01f}, 0.02f); }
    SUBCASE("thick wax") { check_white({.kind = MaterialKind::Wax, .roughness = 0.0f, .refraction = 1.5f, .density = 0.2f}, 0.03f); }
    SUBCASE("image sky") {
        Scene s = white_cube({});
        s.settings.sky = SkyKind::Image;
        s.sky = {32, 16, std::vector<float>(32 * 16 * 3, 1.0f)};
        CHECK(center_light(s, 64, 24, 256).y == doctest::Approx(1.0f).epsilon(0.01f));
    }
}

TEST_CASE("glass and wax on the ground show the ground through them") {
    const Material glass{.kind = MaterialKind::Glass, .roughness = 0.0f, .transparency = 1.0f, .refraction = 1.0f, .density = 0.0f};
    const Material wax{.kind = MaterialKind::Wax, .roughness = 0.0f, .refraction = 1.0f, .density = 0.01f};
    const auto light = [](const Material& material, float ground) {
        Scene s = white_cube(material);
        s.model = with_box(VoxelModel({16, 16, 8}), {0, 0, 0}, {15, 15, 1}, 1);
        s.settings.ground = true;
        s.settings.ground_color = {ground, ground, ground};
        s.camera = {{8.0f, 8.0f, 1.0f}, 0.4f, 0.9f, 60.0f, 4.0f};
        return center_light(s, 32, 12, 256).x;
    };
    CHECK(light(glass, 0.0f) < 0.001f);
    CHECK(light(glass, 1.0f) == doctest::Approx(1.0f).epsilon(0.01f));
    // Wax sends some light back by itself.
    CHECK(light(wax, 0.0f) < 0.4f);
    CHECK(light(wax, 1.0f) == doctest::Approx(1.0f).epsilon(0.02f));
}

TEST_CASE("light passes through wax, less so where it is thick") {
    // Lit from behind only.
    const auto glow = [](MaterialKind kind, float density) {
        Scene s = white_cube({.kind = kind, .roughness = 0.0f, .refraction = 1.5f, .density = density});
        s.settings.sky_intensity = 0.0f;
        s.settings.sun_intensity = 1.0f;
        s.settings.sun_elevation = 0.0f;
        s.settings.sun_azimuth = 180.0f;
        s.camera = {{4.0f, 4.0f, 4.0f}, 0.0f, 0.0f, 40.0f, 3.0f};
        return center_light(s, 32, 12, 256).y;
    };
    const float thin = glow(MaterialKind::Wax, 0.01f), thick = glow(MaterialKind::Wax, 0.2f);
    CHECK(glow(MaterialKind::Plastic, 0.05f) < 0.001f);
    CHECK(thin > 0.1f);
    CHECK(thick > 0.01f);
    CHECK(thick < 0.7f * thin);
}

TEST_CASE("rough metal reflects what direct integration of its lobe predicts") {
    for (const float roughness : {0.4f, 0.8f}) {
        Scene s = white_cube({MaterialKind::Metal, roughness, 1.0f, 0.0f, 1.5f, 0.0f, 0.0f, 0.0f});
        s.camera = {{4.0f, 4.0f, 6.0f}, 0.4f, 0.8f, 40.0f, 0.5f};
        const Vec3f got = center_light(s, 32, 12, 512);

        const double view_z = std::sin(0.8), a2 = std::pow(static_cast<double>(roughness), 4.0);
        const auto masking = [&](double z) { return 2.0 * z / (z + std::sqrt(a2 + (1.0 - a2) * z * z)); };
        constexpr int kRings = 600, kSectors = 600;
        double expected = 0.0;
        for (int i = 0; i < kRings; ++i)
            for (int j = 0; j < kSectors; ++j) {
                const double z = (i + 0.5) / kRings, phi = 2.0 * std::numbers::pi * (j + 0.5) / kSectors, sine = std::sqrt(1.0 - z * z);
                const double hx = sine * std::cos(phi) + std::cos(0.8), hy = sine * std::sin(phi), hz = z + view_z;
                const double cosine = hz / std::sqrt(hx * hx + hy * hy + hz * hz), d = cosine * cosine * (a2 - 1.0) + 1.0;
                expected += a2 / (std::numbers::pi * d * d) * masking(z) * masking(view_z) / (4.0 * view_z) * 2.0 * std::numbers::pi / (kRings * kSectors);
            }
        CHECK(got.x == doctest::Approx(static_cast<float>(expected)).epsilon(0.01f));
        CHECK(got.x < 1.0f);
    }
}

TEST_CASE("sun on the ground follows the cosine law") {
    for (const float elevation : {90.0f, 50.0f, 20.0f}) {
        Scene s = ground_scene({4.0f, 4.0f, 0.0f});
        s.settings.sun_intensity = 1.0f;
        s.settings.sun_elevation = elevation;
        s.settings.sun_size = 0.0f;
        CHECK(center_light(s, 32, 12, 64).x == doctest::Approx(std::sin(elevation * kPi / 180.0f)).epsilon(0.01f));
    }
}

TEST_CASE("sun shadow falls away from the sun") {
    Scene s = ground_scene({12.0f, 4.5f, 0.0f});
    s.model = with_box(s.model, {4, 2, 0}, {4, 6, 7}, 1);
    s.settings.sun_intensity = 1.0f;
    s.settings.sun_elevation = 40.0f;
    s.settings.sun_azimuth = 180.0f;
    CHECK(center_light(s, 32, 12, 32).x < 0.01f);
    s.settings.sun_azimuth = 0.0f;
    CHECK(center_light(s, 32, 12, 32).x > 0.6f);
}

TEST_CASE("a glowing voxel lights the ground by its analytic form factor") {
    for (const int height : {2, 5}) {
        Scene s = ground_scene({4.5f, 4.5f, 0.0f});
        s.model.set({4, 4, height}, 1);
        s.materials[1] = with_material({}, {MaterialKind::Emissive, 0.0f, 0.0f, 0.0f, 1.5f, 0.0f, 1.0f, 2.0f});
        const float a = 0.5f / static_cast<float>(height), r = std::sqrt(1.0f + a * a);
        const float form_factor = 4.0f / (2.0f * kPi) * 2.0f * a / r * std::atan(a / r);
        CHECK(center_light(s, 32, 12, 512).x == doctest::Approx(16.0f * form_factor).epsilon(0.02f));
    }
}

TEST_CASE("a large lamp gives light in proportion to its power") {
    Scene s = ground_scene({8.0f, 8.0f, 0.0f});
    s.model = with_box(VoxelModel({16, 16, 8}), {0, 0, 5}, {15, 15, 5}, 1);
    const auto light = [&](float power) {
        const Material lamp{.kind = MaterialKind::Emissive, .emission = 1.0f, .power = power};
        s.materials[1] = with_material({}, lamp);
        return center_light(s, 32, 12, 512).x / radiance_of(lamp);
    };
    const float dim = light(0.0f);
    CHECK(light(3.0f) == doctest::Approx(dim).epsilon(0.03f));
    CHECK(light(4.0f) == doctest::Approx(dim).epsilon(0.03f));
}

TEST_CASE("a sun below the horizon takes no samples from the other lights") {
    Scene s = ground_scene({4.0f, 4.0f, 0.0f});
    s.settings.sky = SkyKind::Image;
    s.settings.ground = true;
    s.sky = {32, 16, std::vector<float>(32 * 16 * 3, 1.0f)};
    const Vec3f without = center_light(s, 32, 12, 4);
    s.settings.sun_intensity = 1.0f;
    s.settings.sun_elevation = -40.0f;
    CHECK(center_light(s, 32, 12, 4) == without);
    s.settings.sun_elevation = 40.0f;
    CHECK(center_light(s, 32, 12, 4).x > without.x + 0.5f);
}

TEST_CASE("new materials on the same voxels look as if the scene was set again") {
    Scene s = white_cube({.kind = MaterialKind::Emissive});
    s.model = with_box(s.model, {0, 0, 0}, {7, 7, 0}, 2);
    s.settings.ground = true;
    const auto with = [&](const Material& one, const Material& two) {
        Materials m{};
        m[1] = with_material({}, one), m[2] = with_material({}, two);
        return m;
    };
    Renderer& r = renderer();
    r.set_palette(s.palette);
    const auto light = [&] {
        Picture picture = r.create_picture(48, 48);
        for (int i = 0; i < 4; ++i) r.add_sample(picture, s.camera, s.settings);
        return r.read_mean_light(picture);
    };
    const BrickMap map = brickmap_of_model(s.model);
    const Materials before = with({.kind = MaterialKind::Emissive}, {}), after = with({.kind = MaterialKind::Emissive, .power = 1.5f}, {.kind = MaterialKind::Metal, .roughness = 0.4f});
    r.set_scene(map, after);
    const std::vector<float> wanted = light();
    r.set_scene(map, before);
    CHECK(light() != wanted);
    CHECK(r.set_materials(after));
    CHECK(light() == wanted);
    // Another set of lamps, and glass that uncovers them.
    CHECK_FALSE(r.set_materials(with({}, {})));
    CHECK_FALSE(r.set_materials(with({.kind = MaterialKind::Emissive, .emission = 0.0f}, {})));
    CHECK_FALSE(r.set_materials(with({.kind = MaterialKind::Emissive}, {.kind = MaterialKind::Glass})));
    CHECK(light() == wanted);
}

TEST_CASE("an uneven sky image gives the irradiance of its texels") {
    Scene s = ground_scene({4.0f, 4.0f, 0.0f});
    s.settings.sky = SkyKind::Image;
    s.sky = {64, 32, std::vector<float>(64 * 32 * 3, 0.05f)};
    for (size_t c = 0; c < 3; ++c) s.sky.rgb[(6 * 64 + 20) * 3 + c] = 400.0f;
    double expected = 0.0;
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 64; ++x) {
            const double t0 = std::numbers::pi * y / 32.0, t1 = std::numbers::pi * (y + 1) / 32.0;
            const double projected = (std::pow(std::sin(t1), 2.0) - std::pow(std::sin(t0), 2.0)) / 2.0 * (2.0 * std::numbers::pi / 64.0);
            expected += static_cast<double>(s.sky.rgb[static_cast<size_t>(y * 64 + x) * 3]) * projected / std::numbers::pi;
        }
    CHECK(center_light(s, 32, 12, 512).x == doctest::Approx(static_cast<float>(expected)).epsilon(0.02f));
    // The same with more texels, which are sent in parts.
    SkyImage fine{1024, 512, std::vector<float>(1024 * 512 * 3)};
    for (size_t y = 0; y < 512; ++y)
        for (size_t x = 0; x < 1024 * 3; ++x) fine.rgb[y * 1024 * 3 + x] = s.sky.rgb[(y / 16 * 64 + x / 48) * 3];
    s.sky = std::move(fine);
    CHECK(center_light(s, 32, 12, 512).x == doctest::Approx(static_cast<float>(expected)).epsilon(0.02f));
}

TEST_CASE("furnace: white fog in uniform light is invisible") {
    Scene s = white_cube({});
    s.settings.fog = 0.6f;
    s.settings.scatter_bounces = 64;
    SUBCASE("even scattering") {}
    SUBCASE("forward scattering") { s.settings.fog_forward = 0.7f; }
    SUBCASE("ground fog") { s.settings.fog_height = 0.05f; }
    SUBCASE("sampled sky") {
        s.settings.fog_forward = -0.5f;
        s.settings.sky = SkyKind::Image;
        s.sky = {32, 16, std::vector<float>(32 * 16 * 3, 1.0f)};
    }
    CHECK(center_light(s, 64, 24, 256).y == doctest::Approx(1.0f).epsilon(0.01f));
}

TEST_CASE("thin fog does not darken the underside of an object") {
    for (const SkyKind sky : {SkyKind::Image, SkyKind::Uniform}) {
        Scene s = white_cube({});
        s.model = with_box(VoxelModel({16, 16, 8}), {0, 0, 0}, {15, 15, 3}, 1);
        s.settings.sky = sky;
        if (sky == SkyKind::Image) s.sky = {32, 16, std::vector<float>(32 * 16 * 3, 1.0f)};
        else s.settings.sun_intensity = 1.0f, s.settings.sun_elevation = -60.0f;
        s.camera = {{8.0f, 8.0f, 0.0f}, 0.4f, -0.9f, 60.0f, 4.0f};
        const float clear = center_light(s, 32, 12, 256).x;
        s.settings.fog = 0.01f;
        CHECK(center_light(s, 32, 12, 256).x == doctest::Approx(clear).epsilon(0.01f));
    }
}

TEST_CASE("absorbing fog dims the sky by its analytic depth") {
    for (const float pitch : {-0.6f, -0.05f}) {
        Scene s = white_cube({});
        s.model = VoxelModel({8, 8, 8});
        s.settings.fog = 0.9f;
        s.settings.fog_color = {};
        s.settings.fog_height = 0.7f;
        s.camera = {{30.0f, 4.0f, 14.0f}, 0.0f, pitch, 20.0f, 0.5f};
        const CameraFrame f = camera_frame(s.camera, 1.0f);
        const float size = std::sqrt(3.0f) * 8.0f, density = 4.0f * 0.81f / size, height = 0.7f * size;
        REQUIRE(f.eye.z > 0.0f);
        const float depth = density * std::exp(-f.eye.z / height) * height / f.forward.z;
        CHECK(center_light(s, 32, 8, 2048).x == doctest::Approx(std::exp(-depth)).epsilon(0.03f));
    }
}

TEST_CASE("a parallel camera does not gather fog from outside the scene") {
    Scene s = white_cube({MaterialKind::Emissive, 0.0f, 0.0f, 0.0f, 1.5f, 0.0f, 1.0f, 0.0f});
    s.settings.fog = 0.2f;
    s.settings.fog_color = {};
    s.settings.fog_height = 10.0f;
    const auto light = [&](Projection projection, float distance) {
        s.camera = {{4.0f, 4.0f, 4.0f}, 0.4f, 0.02f, distance, 10.0f, projection};
        return center_light(s, 32, 4, 64).x;
    };
    const float glow = radiance_of(material_from(s.materials[1]));
    CHECK(light(Projection::Orthographic, 20.0f) == doctest::Approx(glow * std::exp(-0.16f / 13.86f * 5.0f)).epsilon(0.02f));
    CHECK(light(Projection::Orthographic, 20.0f) == doctest::Approx(light(Projection::Orthographic, 28.0f)).epsilon(0.03f));
}

namespace {

// The finished image in linear light, before any curve.
std::vector<float> finished(const Scene& s, int width, int height, int samples, bool denoise) {
    static Renderer r(device(), gpu::Format::RGBA32F);
    r.set_palette(s.palette);
    r.set_scene(brickmap_of_model(s.model), s.materials);
    if (!s.sky.rgb.empty()) r.set_sky_image(s.sky);
    Picture picture = r.create_picture(width, height);
    for (int i = 0; i < samples; ++i) r.add_sample(picture, s.camera, s.settings);
    const auto target = device().create_texture({{width, height, 1}, gpu::Format::RGBA32F, false, true});
    r.draw_picture(target, picture, s.settings, denoise, Transparency::Keep);
    const std::vector<std::byte> raw = device().read_back(target);
    std::vector<float> out(raw.size() / sizeof(float));
    std::copy(raw.begin(), raw.end(), std::as_writable_bytes(std::span(out)).begin());
    return out;
}

Scene dim_lamp() {
    Scene s = white_cube({});
    s.model = VoxelModel({8, 8, 8});
    s.model.set({4, 4, 4}, 1);
    s.materials[1] = with_material({}, {MaterialKind::Emissive, 0.0f, 0.0f, 0.0f, 1.5f, 0.0f, 1.0f, 0.0f});
    s.settings.sky_intensity = 0.0f;
    s.settings.filmic = false;
    s.settings.gamma = 1.0f;
    s.camera = {{4.5f, 4.5f, 4.5f}, 0.0f, 0.0f, 60.0f, 20.0f};
    return s;
}

}  // namespace

TEST_CASE("bloom spreads the light evenly and adds the share asked for") {
    Scene s = dim_lamp();
    s.settings.exposure = 0.5f;
    s.settings.bloom_threshold = 0.0f;
    const std::vector<float> plain = finished(s, 128, 128, 16, false);
    s.settings.bloom_size = 0.2f;
    s.settings.bloom_mix = 0.4f;
    for (const float stretch : {0.0f, 0.6f}) {
        s.settings.bloom_stretch = stretch;
        const std::vector<float> glowing = finished(s, 128, 128, 16, false);
        double before = 0.0, added = 0.0, across = 0.0, down = 0.0, plain_across = 0.0, wide = 0.0, tall = 0.0;
        for (int y = 0; y < 128; ++y)
            for (int x = 0; x < 128; ++x) {
                const auto i = static_cast<size_t>(y * 128 + x) * 4;
                const double extra = static_cast<double>(glowing[i] - plain[i]);
                CHECK_MESSAGE(extra > -1e-4, x, " ", y);
                before += static_cast<double>(plain[i]);
                plain_across += static_cast<double>(plain[i]) * x;
                added += extra;
                across += extra * x;
                down += extra * y;
                wide += extra * (x - 63.5) * (x - 63.5);
                tall += extra * (y - 63.5) * (y - 63.5);
            }
        REQUIRE(plain[(64 * 128 + 64) * 4] < 1.0f);
        CHECK(across / added == doctest::Approx(plain_across / before).epsilon(0.02));
        CHECK(down / added == doctest::Approx(63.5).epsilon(0.03));
        CHECK(added == doctest::Approx(0.4 * before).epsilon(0.1));
        if (stretch > 0.0f) CHECK(wide > 1.3 * tall);
    }
}

TEST_CASE("noise removal helps from the first sample on") {
    Scene s = ground_scene({8.0f, 8.0f, 0.0f});
    s.model = with_box(VoxelModel({16, 16, 8}), {5, 5, 0}, {9, 9, 5}, 1);
    s.settings.sky_intensity = 1.0f;
    s.settings.filmic = false;
    s.settings.gamma = 1.0f;
    s.settings.exposure = 0.5f;
    s.camera = {{8.0f, 8.0f, 2.0f}, 0.5f, 0.6f, 40.0f, 45.0f};
    const std::vector<float> reference = finished(s, 64, 64, 1024, false);
    const auto error = [&](int samples, bool denoise) {
        const std::vector<float> image = finished(s, 64, 64, samples, denoise);
        double sum = 0.0;
        for (size_t i = 0; i < image.size(); ++i) sum += std::abs(static_cast<double>(image[i] - reference[i]));
        return sum / static_cast<double>(image.size());
    };
    for (const int samples : {1, 2, 8}) {
        CAPTURE(samples);
        CHECK(error(samples, true) < 0.6 * error(samples, false));
    }
}

TEST_CASE("even samples show the same as random ones, with less noise") {
    Scene s = ground_scene({8.0f, 8.0f, 0.0f});
    s.model = with_box(VoxelModel({16, 16, 8}), {5, 5, 0}, {9, 9, 5}, 1);
    s.materials[1] = with_material({}, {MaterialKind::Metal, 0.4f, 0.7f, 0.0f, 1.5f, 0.0f, 0.0f, 0.0f});
    s.settings.sky_intensity = 1.0f;
    s.settings.sun_intensity = 1.0f;
    s.camera = {{8.0f, 8.0f, 2.0f}, 0.5f, 0.6f, 40.0f, 45.0f};
    Renderer& r = renderer();
    r.set_palette(s.palette);
    r.set_scene(brickmap_of_model(s.model), s.materials);
    const auto light = [&](bool even, int samples) {
        Picture picture = r.create_picture(64, 64, {.even = even});
        for (int i = 0; i < samples; ++i) {
            r.add_sample(picture, s.camera, s.settings);
            device().submit();
        }
        return r.read_mean_light(picture);
    };
    const auto difference = [](const std::vector<float>& a, const std::vector<float>& b) {
        double noise = 0.0, shift = 0.0;
        for (size_t i = 0; i < a.size(); ++i) {
            const double d = static_cast<double>(a[i] - b[i]);
            noise += std::min(std::abs(d), 1.0);
            shift += d;
        }
        return std::pair{noise / static_cast<double>(a.size()), std::abs(shift) / static_cast<double>(a.size())};
    };
    const std::vector<float> random = light(false, 2048), even = light(true, 2048);
    CHECK(difference(random, even).second < 0.002);
    CHECK(difference(light(true, 128), random).first < 0.8 * difference(light(false, 128), even).first);
}

TEST_CASE("only noisy parts get more samples, and the picture looks the same") {
    Scene s = ground_scene({8.0f, 8.0f, 0.0f});
    s.model = with_box(VoxelModel({16, 16, 8}), {5, 5, 0}, {9, 9, 5}, 1);
    s.materials[1] = with_material({}, {MaterialKind::Metal, 0.4f, 0.7f, 0.0f, 1.5f, 0.0f, 0.0f, 0.0f});
    s.settings.sky_intensity = 1.0f;
    s.settings.sun_intensity = 1.0f;
    s.camera = {{8.0f, 8.0f, 2.0f}, 0.5f, 0.1f, 40.0f, 45.0f};  // the sky fills the upper half
    Renderer& r = renderer();
    r.set_palette(s.palette);
    r.set_scene(brickmap_of_model(s.model), s.materials);
    constexpr int kSize = 128;
    const auto traced = [&](const Sampling& sampling, int samples) {
        Picture picture = r.create_picture(kSize, kSize, sampling);
        r.aim(picture, s.camera, s.settings);
        while (picture.samples() < samples) {
            r.find_noise(picture, s.settings, sampling);
            r.trace(picture, 20);
            device().submit();
        }
        return picture;
    };
    const auto light = [&](const Sampling& sampling, int samples) { return r.read_mean_light(traced(sampling, samples)); };
    const auto changed = [&](const Sampling& sampling, int samples) {
        const std::vector<float> before = light(sampling, samples), after = light(sampling, samples + 1);
        int pixels = 0;
        for (size_t i = 0; i < before.size(); i += 4) pixels += std::abs(after[i] - before[i]) > 1e-5f * before[i];
        return static_cast<double>(pixels) / (kSize * kSize);
    };
    for (const bool denoise : {false, true}) {
        CAPTURE(denoise);
        const Sampling adaptive{.denoise = denoise}, all{.denoise = denoise, .adaptive = false};
        CHECK(changed(adaptive, 15) == changed(all, 15));
        CHECK(changed(adaptive, 20) < 0.7 * changed(all, 20));
        // Who wants more samples wants less noise.
        CHECK(changed({.most = 1024, .denoise = denoise}, 20) > changed(adaptive, 20));

        const auto target = device().create_texture({{kSize, kSize, 1}, gpu::Format::RGBA8, false, true});
        const auto shown = [&](const Sampling& sampling, int samples) {
            Picture picture = traced(sampling, samples);
            r.draw_picture(target, picture, s.settings, denoise, Transparency::Keep);
            return device().read_back(target);
        };
        const auto clean = shown({.most = 1024, .denoise = denoise, .adaptive = false}, 1024);
        const auto error = [&](const std::vector<std::byte>& image) {
            double sum = 0.0;
            for (size_t i = 0; i < image.size(); ++i) {
                const double d = std::to_integer<int>(image[i]) - std::to_integer<int>(clean[i]);
                sum += d * d;
            }
            return std::sqrt(sum / static_cast<double>(image.size()));
        };
        // Of 255 levels.
        CHECK(error(shown(adaptive, 64)) < error(shown(all, 64)) + 0.25);
    }
}

TEST_CASE("bloom looks alike in small and large images") {
    Scene s = dim_lamp();
    s.settings.bloom_threshold = 0.0f;
    s.settings.bloom_size = 0.3f;
    const std::vector<float> small = finished(s, 96, 96, 16, false), large = finished(s, 384, 384, 16, false);
    for (const int offset : {8, 16, 30}) {
        const float a = small[static_cast<size_t>(48 * 96 + 48 + offset) * 4], b = large[static_cast<size_t>(192 * 384 + 192 + offset * 4) * 4];
        CHECK(a == doctest::Approx(b).epsilon(0.2f));
    }
}

TEST_CASE("a backdrop like the ground is as bright as open ground, in any light") {
    Scene s = ground_scene({400.0f, 0.0f, 0.0f});
    s.settings.backdrop = Backdrop::Ground;
    s.settings.bounces = 5;
    s.settings.ground_color = {0.4f, 0.6f, 0.9f};
    s.settings.sun_intensity = 0.8f;
    s.settings.sun_color = {1.0f, 0.8f, 0.6f};
    s.settings.sky_intensity = 0.4f;
    SUBCASE("plain sky") {}
    SUBCASE("large sun, partly below the ground") {
        s.settings.sun_elevation = 5.0f;
        s.settings.sun_size = 1.0f;
    }
    SUBCASE("atmosphere") {
        s.settings.sky = SkyKind::Atmosphere;
        s.settings.sun_elevation = 20.0f;
    }
    SUBCASE("image sky") {
        s.settings.sky = SkyKind::Image;
        s.sky = {64, 32, std::vector<float>(64 * 32 * 3, 0.2f)};
        for (size_t c = 0; c < 3; ++c) s.sky.rgb[(6 * 64 + 20) * 3 + c] = 40.0f * static_cast<float>(c + 1);
    }
    SUBCASE("without its image, that sky is plain") {
        renderer().drop_sky_image();
        s.settings.sky = SkyKind::Image;
    }
    const Vec3f ground = center_light(s, 32, 12, 512);
    s.camera.target.z = 500.0f;
    s.camera.pitch = -0.35f;
    const Vec3f behind = center_light(s, 32, 12, 1);
    for (int c = 0; c < 3; ++c) CHECK(behind[c] == doctest::Approx(ground[c]).epsilon(0.015f));
    CHECK(ground.y > 0.01f);
}

TEST_CASE("transparent and colored backdrops") {
    Scene s = white_cube({});
    s.settings.filmic = false;
    s.settings.gamma = 1.0f;
    s.settings.backdrop = Backdrop::Transparent;
    for (const bool denoise : {false, true}) {
        const std::vector<float> image = finished(s, 64, 64, 64, denoise);
        CHECK(image[3] == 0.0f);
        CHECK(image[(32 * 64 + 32) * 4 + 3] == 1.0f);
        CHECK(image[(32 * 64 + 32) * 4] == doctest::Approx(1.0f).epsilon(0.03f));
        // Edge pixels keep their own color instead of fading to black.
        int edges = 0;
        for (size_t i = 0; i < image.size(); i += 4)
            if (image[i + 3] > 0.1f && image[i + 3] < 0.9f) {
                ++edges;
                CHECK(image[i] > (denoise ? 0.6f : 0.75f));
            }
        CHECK(edges > 10);
    }
    s.settings.backdrop = Backdrop::Color;
    s.settings.backdrop_color = {1.0f, 0.0f, 0.0f};
    const std::vector<float> image = finished(s, 64, 64, 8, false);
    CHECK(image[0] == doctest::Approx(1.0f));
    CHECK(image[1] == 0.0f);
    CHECK(image[3] == 1.0f);
}

TEST_CASE("a panorama shows the sky image, centered on the view direction") {
    Scene s;
    s.sky = {16, 8, std::vector<float>(16 * 8 * 3)};
    for (size_t i = 0; i < 16 * 8; ++i) s.sky.rgb[i * 3] = static_cast<float>(i % 16) / 16.0f + 0.01f, s.sky.rgb[i * 3 + 1] = static_cast<float>(i / 16) / 8.0f;
    s.settings = white_cube({}).settings;
    s.settings.sky = SkyKind::Image;
    s.settings.filmic = false;
    s.settings.gamma = 1.0f;
    s.settings.image_intensity = 1.0f;
    s.camera = {{4.0f, 4.0f, 4.0f}, 0.0f, 0.0f, 30.0f, 45.0f, Projection::Panorama};
    const std::vector<float> image = finished(s, 16, 8, 64, false);
    // Yaw 0 looks along -x, which is half a turn into the sky image. Turning right lowers the angle.
    for (const int x : {2, 5, 11})
        for (const int y : {2, 5}) {
            const auto got = static_cast<size_t>(y * 16 + x) * 4, want = static_cast<size_t>(y * 16 + (8 - 1 - (x - 8) + 16) % 16) * 3;
            CHECK(image[got] == doctest::Approx(s.sky.rgb[want]).epsilon(0.1f));
            CHECK(image[got + 1] == doctest::Approx(s.sky.rgb[want + 1]).epsilon(0.1f));
        }
}

TEST_CASE("vignette darkens corners only") {
    Scene s = white_cube({});
    s.settings.filmic = false;
    s.settings.gamma = 1.0f;
    s.settings.exposure = 0.5f;
    s.settings.vignette = 0.5f;
    const std::vector<float> image = finished(s, 64, 64, 16, false);
    CHECK(image[(32 * 64 + 32) * 4] == doctest::Approx(0.5f).epsilon(0.02f));
    CHECK(image[0] == doctest::Approx(0.5f / 4.0f).epsilon(0.1f));
}

TEST_CASE("atmosphere: blue above, red at sunset, dark without a sun") {
    const auto sky_at = [](const SkyImage& sky, int x, int y) {
        const auto i = static_cast<size_t>(y * sky.width + x) * 3;
        return Vec3f{sky.rgb[i], sky.rgb[i + 1], sky.rgb[i + 2]};
    };
    RenderSettings s;
    s.sun_elevation = 60.0f;
    const SkyImage noon = sky_of(atmosphere_of(s));
    const Vec3f zenith = sky_at(noon, 0, 0);
    CHECK(zenith.z > 1.5f * zenith.x);
    CHECK(zenith.z > zenith.y);
    CHECK(zenith.x > 0.0f);
    const Vec3f high = sun_tint(atmosphere_of(s));
    CHECK(high.x > 0.95f);
    CHECK(high.z < high.x);
    s.sun_elevation = 2.0f;
    const Atmosphere evening = atmosphere_of(s);
    const Vec3f low = sun_tint(evening), glow = sky_at(sky_of(evening), 0, 126);
    CHECK(low.x > 3.0f * low.z);
    CHECK(glow.x > 1.5f * glow.z);
    s.sun_elevation = 90.0f;
    CHECK(sun_tint(atmosphere_of(s)).y == doctest::Approx(1.0f));
    s.sun_elevation = -20.0f;
    CHECK(sun_tint(atmosphere_of(s)) == Vec3f{});
    for (const float v : noon.rgb) REQUIRE(std::isfinite(v));
}

TEST_CASE("atmosphere light on the ground matches its sky image") {
    Scene s = ground_scene({4.0f, 4.0f, 0.0f});
    s.settings.sky = SkyKind::Atmosphere;
    s.settings.sun_intensity = 1.0f;
    s.settings.sun_elevation = 40.0f;
    s.settings.sun_azimuth = 70.0f;
    s.settings.sun_size = 0.0f;
    const Atmosphere air = atmosphere_of(s.settings);
    const SkyImage sky = sky_of(air);
    double irradiance = 0.0;
    for (int y = 0; y < sky.height / 2; ++y)
        for (int x = 0; x < sky.width; ++x) {
            const double theta = std::numbers::pi * (y + 0.5) / sky.height;
            irradiance += static_cast<double>(sky.rgb[static_cast<size_t>(y * sky.width + x) * 3 + 2]) * std::sin(theta) * std::cos(theta) * std::numbers::pi / sky.height * 2.0 * std::numbers::pi / sky.width;
        }
    const double expected = irradiance + static_cast<double>(sun_tint(air).z) * std::sin(40.0 * std::numbers::pi / 180.0);
    CHECK(center_light(s, 32, 12, 512).z == doctest::Approx(static_cast<float>(expected)).epsilon(0.02f));
}

TEST_CASE("camera slots") {
    const Camera c{{1.5f, -2.0f, 7.25f}, 0.8f, -0.3f, 55.0f, 38.0f, Projection::Isometric};
    const std::optional<Camera> back = camera_from(with_camera({{"_other", "kept"}}, c));
    REQUIRE(back);
    CHECK(back->yaw == doctest::Approx(c.yaw));
    CHECK(back->pitch == doctest::Approx(c.pitch));
    CHECK(back->target.z == doctest::Approx(c.target.z));
    CHECK(back->field_of_view == doctest::Approx(38.0f));
    CHECK(back->projection == Projection::Isometric);
    CHECK_FALSE(camera_from({{"_mode", "pers"}, {"_radius", "0"}}));
    const Camera closest = zoomed_at(c, c.target, 0.0f);
    CHECK(camera_from(with_camera({}, closest))->distance == closest.distance);
    CHECK(with_camera({{"_other", "kept"}}, c).at("_other") == "kept");
    CHECK_THROWS_AS(camera_from({{"_radius", "40"}, {"_focus", "a b c"}}), VoxFormatError);
}

TEST_CASE("rays cross a long scene to its end") {
    // A channel one voxel wide has no empty bricks to skip.
    Scene s = white_cube({});
    s.settings.sky_intensity = 0.0f;
    s.palette[2] = s.palette[3] = {255, 255, 255, 255};
    s.materials[2] = with_material({}, {.kind = MaterialKind::Emissive});
    s.materials[3] = with_material({}, {.kind = MaterialKind::Glass, .roughness = 0.0f, .transparency = 1.0f, .refraction = 1.0f});
    s.camera = {{0.0f, 1.5f, 1.5f}, kPi, 0.0f, 2.0f, 0.001f};
    for (const uint8_t filling : {uint8_t{0}, uint8_t{3}})
        for (const int length : {600, 2000}) {
            s.model = solid({length, 3, 3}, 1);
            for (int x = 0; x < length; ++x) s.model.set({x, 1, 1}, filling);
            s.model.set({length - 1, 1, 1}, 2);
            CHECK(center_light(s, 8, 4, 1).x == doctest::Approx(1.0f));
        }
}

TEST_CASE("a parallel camera sees all of a long scene") {
    Scene s = white_cube({.kind = MaterialKind::Emissive});
    s.settings.sky_intensity = 0.0f;
    const Vec3i size{9000, 8, 8};
    s.model = with_box(VoxelModel(size), {8990, 0, 0}, {8999, 7, 7}, 1);
    // Along the scene, with the target at its far end and all voxels at the near one.
    s.camera = {{0.0f, 4.0f, 4.0f}, 0.0f, 0.0f, 60.0f, 5.0f, Projection::Orthographic};
    const auto shown = [&](Vec3f target) {
        s.camera.target = target;
        return center_light(s, 16, 4, 1).x > 0.5f;
    };
    CHECK(shown({0.0f, 4.0f, 4.0f}));
    CHECK(shown({9000.0f, 4.0f, 4.0f}));
    s.camera.target = {0.0f, 4.0f, 4.0f};
    const CameraFrame f = camera_frame(s.camera, 1.0f, reach_of(s.camera, {}, to_float(size)));
    CHECK(f.eye.x > 9000.0f);
    CHECK(dot(s.camera.target - f.eye, f.forward) == doctest::Approx(f.distance));
    const auto hit = raycast(s.model, camera_ray(f, 0.0f, 0.0f));
    REQUIRE(hit);
    CHECK(hit->cell.x == 8999);

    const auto drawn = [&](const ModelPtr& edited, const BrickMap& around) {
        Renderer& r = renderer();
        r.set_palette(s.palette);
        r.set_model(edited, nullptr);
        r.set_surroundings(around);
        const auto target = device().create_texture({{32, 32, 1}, gpu::Format::RGBA8, false, true});
        r.draw_edit_view(target, s.camera, {edited ? Box{{}, size} : Box{}, {}}, {.show_walls = false, .show_ground = false, .show_edges = false});
        return device().read_back(target);
    };
    const BrickMap nothing = brickmap_of_instances({}, {});
    const auto empty = drawn(nullptr, nothing);
    CHECK(drawn(std::make_shared<VoxelModel>(s.model), nothing) != empty);
    CHECK(drawn(nullptr, brickmap_of_model(s.model)) != empty);
}

TEST_CASE("objects around the edited one are drawn as part of the same scene") {
    const Document d = showcase();
    const std::vector<Instance> all = flatten(d, 0);
    REQUIRE(all.size() == 2);
    const Instance& edited = all[0];
    const ModelPtr model = d.models[static_cast<size_t>(edited.model)];
    const Placement placement{instance_bounds(d, edited), edited.transform.rotation};
    const BrickMap whole = brickmap_of_instances(d, all), others = brickmap_of_instances(d, std::span(all).subspan(1)), none = brickmap_of_instances(d, {});
    const Camera camera = framed({}, to_float(whole.origin), to_float(whole.origin + whole.bricks * kBrickSize));
    const auto image = [&](const ModelPtr& voxels, const BrickMap& around, float fade) {
        Renderer& r = renderer();
        r.set_palette(d.palette);
        r.set_model(voxels, nullptr);
        r.set_surroundings(around);
        const auto target = device().create_texture({{240, 160, 1}, gpu::Format::RGBA8, false, true});
        EditViewOptions options;
        options.show_walls = false;
        options.fade_surroundings = fade;
        r.draw_edit_view(target, camera, placement, options);
        return device().read_back(target);
    };
    const auto changed = [](const std::vector<std::byte>& a, const std::vector<std::byte>& b) {
        int n = 0;
        for (size_t i = 0; i < a.size(); i += 4) {
            int most = 0;
            for (size_t c = 0; c < 3; ++c) most = std::max(most, std::abs(std::to_integer<int>(a[i + c]) - std::to_integer<int>(b[i + c])));
            n += most > 2;
        }
        return n;
    };
    const auto together = image(nullptr, whole, 0.0f), split = image(model, others, 0.0f), faded = image(model, others, 0.4f), alone = image(model, none, 0.0f), others_only = image(nullptr, others, 0.0f), empty = image(nullptr, none, 0.0f);
    // A few edge pixels may round differently.
    CHECK(changed(together, split) <= 20);
    const int seen = changed(split, alone);
    CHECK(seen > 1000);
    // Fading touches the pixels of the other object and nothing else.
    CHECK(changed(split, faded) > seen / 2);
    CHECK(changed(split, faded) <= seen);
    CHECK(changed(others_only, empty) >= seen);
}

TEST_CASE("an edited object looks the same however its model is turned") {
    VoxelModel seen({12, 9, 7});
    seen = with_box(seen, {1, 1, 0}, {9, 6, 2}, 40);
    seen = with_box(seen, {2, 3, 3}, {3, 7, 6}, 60);
    seen.set({11, 0, 5}, 90);
    const VoxelModel marks = color_marks(seen, 60);
    const Box bounds{{-5, 3, 2}, Vec3i{-5, 3, 2} + seen.size()};
    const Camera camera = framed({}, to_float(bounds.lo), to_float(bounds.hi));
    const auto image = [&](const Rotation& turn) {
        Renderer& r = renderer();
        r.set_palette(starter_palette());
        // The model lies the other way, so the turn brings it back.
        r.set_model(std::make_shared<VoxelModel>(transformed(seen, turn.transposed())), std::make_shared<VoxelModel>(transformed(marks, turn.transposed())));
        r.set_surroundings({{}, {1, 1, 1}, {1}, {}});
        const auto target = device().create_texture({{160, 120, 1}, gpu::Format::RGBA8, false, true});
        r.draw_edit_view(target, camera, {bounds, turn}, {});
        return device().read_back(target);
    };
    const auto upright = image({});
    for (const Rotation& turn : {quarter_turn(0), quarter_turn(1), quarter_turn(2) * quarter_turn(0), reflection(1), reflection(0) * quarter_turn(2)}) {
        const auto other = image(turn);
        int different = 0;
        for (size_t i = 0; i < upright.size(); ++i) different += std::abs(std::to_integer<int>(upright[i]) - std::to_integer<int>(other[i])) > 2 ? 1 : 0;
        CHECK(different <= 40);
    }
}

TEST_CASE("the ground shows where the scene has its origin, whatever object is edited") {
    constexpr int kWidth = 320, kHeight = 240;
    const auto slab = std::make_shared<VoxelModel>(with_box(VoxelModel({16, 16, 4}), {0, 0, 0}, {15, 15, 3}, 40));
    for (const Projection projection : {Projection::Perspective, Projection::Orthographic}) {
        Camera camera;
        camera.distance = 90.0f;
        camera.projection = projection;
        const auto image = [&](Vec3i low, bool ground) {
            Renderer& r = renderer();
            r.set_palette(starter_palette());
            r.set_model(slab, nullptr);
            r.set_surroundings({{}, {1, 1, 1}, {1}, {}});
            const auto target = device().create_texture({{kWidth, kHeight, 1}, gpu::Format::RGBA8, false, true});
            EditViewOptions options;
            options.show_ground = ground;
            r.draw_edit_view(target, camera, {{low, low + slab->size()}, {}}, options);
            return device().read_back(target);
        };
        const auto color_at = [&](const std::vector<std::byte>& pixels, Vec3f point) {
            const ScreenPoint p = project(camera_frame(camera, static_cast<float>(kWidth) / static_cast<float>(kHeight)), point);
            REQUIRE(p.in_front);
            const int x = static_cast<int>((p.x + 1.0f) * 0.5f * kWidth), y = static_cast<int>((1.0f - p.y) * 0.5f * kHeight);
            REQUIRE((x >= 0 && y >= 0 && x < kWidth && y < kHeight));
            const size_t at = static_cast<size_t>(y * kWidth + x) * 4;
            return Vec3i{std::to_integer<int>(pixels[at]), std::to_integer<int>(pixels[at + 1]), std::to_integer<int>(pixels[at + 2])};
        };
        const Vec3f origin{}, x{14.0f, 0.0f, 0.0f}, y{0.0f, 14.0f, 0.0f};
        // Beside the origin, beside and above it, and beside and below it.
        for (const Vec3i low : {Vec3i{-60, 40, 0}, Vec3i{-60, 40, 24}, Vec3i{-60, 40, -24}}) {
            const auto pixels = image(low, true);
            const Vec3i dot = color_at(pixels, origin), red = color_at(pixels, x), green = color_at(pixels, y);
            CHECK(std::min({dot.x, dot.y, dot.z}) > 200);
            CHECK(red.x > 2 * red.y);
            CHECK(green.y > green.x + 60);
            CHECK(color_at(pixels, -x).x < red.x - 60);
            CHECK(color_at(pixels, -y).y < green.y - 60);
        }
        // An object standing on the origin hides it. One below the ground does not.
        const Vec3i on{-8, -8, 0}, below{-8, -8, -4};
        CHECK(color_at(image(on, true), origin) == color_at(image(on, false), origin));
        CHECK(color_at(image(below, true), origin) != color_at(image(below, false), origin));
    }
}

TEST_CASE("a picture traced in bands is the one traced at once") {
    Scene s = white_cube({MaterialKind::Metal, 0.3f, 1.0f, 0.0f, 1.5f, 0.0f, 0.0f, 0.0f});
    s.settings.sun_intensity = 1.0f;
    s.settings.ground = true;
    Renderer& r = renderer();
    r.set_palette(s.palette);
    r.set_scene(brickmap_of_model(s.model), s.materials);
    const auto light = [&](int rows) {
        Picture picture = r.create_picture(70, 90);
        CHECK(r.aim(picture, s.camera, s.settings));
        while (picture.samples() < 3) r.trace(picture, rows);
        CHECK_FALSE(r.aim(picture, s.camera, s.settings));
        return r.read_mean_light(picture);
    };
    const std::vector<float> whole = light(90);
    CHECK(light(32) == whole);
    CHECK(light(7) == whole);
}

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--dump") {
        dump_showcase(argv[2]);
        return 0;
    }
    return doctest::Context(argc, argv).run();
}

TEST_CASE("textures the graphics chip cannot take are refused, and the scene stays") {
    CHECK_THROWS_AS(device().create_texture({{1 << 16, 1, 1}, gpu::Format::R32Uint, true}), GpuError);
    CHECK_THROWS_AS(device().create_texture({{1 << 20, 1, 1}, gpu::Format::RGBA8}), GpuError);
    CHECK_THROWS_AS(device().create_texture({{0, 1, 1}, gpu::Format::RGBA8}), GpuError);
    Scene s = white_cube({});
    s.palette[1] = {90, 90, 90, 255};
    Renderer r(device(), gpu::Format::RGBA8);
    r.set_palette(s.palette);
    const auto light = [&] {
        Picture picture = r.create_picture(32, 32);
        r.add_sample(picture, s.camera, s.settings);
        return r.read_mean_light(picture);
    };
    const BrickMap wide{{}, {1 << 16, 1, 1}, std::vector<uint32_t>(size_t{1} << 16, 1u), {}};
    CHECK_THROWS_AS(r.set_scene(wide, s.materials), GpuError);
    const std::vector<float> empty = light();
    r.set_scene(brickmap_of_model(s.model), s.materials);
    const std::vector<float> before = light();
    CHECK(before != empty);
    CHECK_THROWS_AS(r.set_scene(wide, s.materials), GpuError);
    CHECK(light() == before);
}

TEST_CASE("a noisy picture from elsewhere is cleaned, a clean one is left alone") {
    Scene s = ground_scene({4.0f, 4.0f, 0.0f});
    s.model = with_box(s.model, {2, 2, 0}, {5, 5, 3}, 1);
    s.settings.sky_intensity = s.settings.sun_intensity = 0.3f;
    constexpr int kSize = 64;
    const auto traced = [&](int samples) {
        Picture p = renderer().create_picture(kSize, kSize);
        for (int i = 0; i < samples; ++i) renderer().add_sample(p, s.camera, s.settings);
        device().submit();
        return renderer().read_mean_light(p);
    };
    renderer().set_palette(s.palette);
    renderer().set_scene(brickmap_of_model(s.model), s.materials);
    const auto drawn = [&](const LightImage& light, bool denoise) {
        const auto target = device().create_texture({{kSize, kSize, 1}, gpu::Format::RGBA8, false, true});
        Picture p = renderer().picture_of(light, s.camera, s.settings);
        CHECK(renderer().still_shows(p, s.camera, s.settings));
        renderer().draw_picture(target, p, s.settings, denoise, Transparency::Keep);
        return device().read_back(target);
    };
    const auto distance = [](const std::vector<std::byte>& a, const std::vector<std::byte>& b) {
        double sum = 0.0;
        for (size_t i = 0; i < a.size(); ++i) sum += std::abs(std::to_integer<int>(a[i]) - std::to_integer<int>(b[i]));
        return sum / static_cast<double>(a.size());
    };
    const auto opaque = [](std::vector<float> rgba) {
        for (size_t i = 3; i < rgba.size(); i += 4) rgba[i] = 1.0f;
        return rgba;
    };
    const LightImage good{kSize, kSize, opaque(traced(400)), {}};
    const auto reference = drawn(good, false);
    CHECK(drawn(good, true) == reference);
    REQUIRE(distance(reference, std::vector<std::byte>(reference.size())) > 20.0);

    // Grain of a known size.
    LightImage grainy = good;
    std::minstd_rand random(7);
    std::normal_distribution<float> grain(0.0f, 0.2f);
    for (size_t i = 0; i < grainy.rgba.size(); i += 4) {
        const float scale = std::max(1.0f + grain(random), 0.0f), brightness = 0.2126f * good.rgba[i] + 0.7152f * good.rgba[i + 1] + 0.0722f * good.rgba[i + 2];
        for (size_t c = 0; c < 3; ++c) grainy.rgba[i + c] *= scale;
        grainy.noise.push_back(0.04f * brightness * brightness);
    }
    CHECK(distance(drawn(grainy, true), reference) < 0.35 * distance(drawn(grainy, false), reference));

    grainy.noise.pop_back();
    CHECK_THROWS_AS(drawn(grainy, true), InvalidArgument);
}

// A PNG file around data that is packed already.
std::vector<std::byte> png_around(uint32_t width, uint32_t height, uint8_t depth, uint8_t color, bool interlaced, const std::vector<uint8_t>& packed) {
    std::vector<uint8_t> out{0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    const auto add_number = [&](uint32_t n) { out.insert(out.end(), {static_cast<uint8_t>(n >> 24), static_cast<uint8_t>(n >> 16), static_cast<uint8_t>(n >> 8), static_cast<uint8_t>(n)}); };
    const auto add_chunk = [&](const char* name, const std::vector<uint8_t>& data) {
        add_number(static_cast<uint32_t>(data.size()));
        out.insert(out.end(), name, name + 4);
        out.insert(out.end(), data.begin(), data.end());
        add_number(0);  // The checksum is not looked at.
    };
    add_chunk("IHDR", {0, 0, static_cast<uint8_t>(width >> 8), static_cast<uint8_t>(width), 0, 0, static_cast<uint8_t>(height >> 8), static_cast<uint8_t>(height), depth, color, 0, 0, interlaced ? uint8_t{1} : uint8_t{0}});
    add_chunk("IDAT", packed);
    add_chunk("IEND", {});
    const auto bytes = std::as_bytes(std::span(out));
    return {bytes.begin(), bytes.end()};
}

// So many zeros, 258 for every 13 bits.
std::vector<uint8_t> packed_zeros(size_t count) {
    std::vector<uint8_t> out{0x78, 0x01};
    int used = 8;
    const auto add_bits = [&](const char* bits) {
        for (; *bits; ++bits) {
            if (used == 8) {
                out.push_back(0);
                used = 0;
            }
            out.back() = static_cast<uint8_t>(out.back() | (*bits - '0') << used++);
        }
    };
    add_bits("11000110000");  // last block, fixed codes, a zero
    for (size_t i = 0; i < count / 258; ++i) add_bits("1100010100000");
    add_bits("0000000");
    out.insert(out.end(), 4, 0);
    return out;
}

struct TestFolder {
    std::filesystem::path path;
    explicit TestFolder(const char* name) : path(std::filesystem::temp_directory_path() / name) {
        std::filesystem::remove_all(path);
        std::filesystem::create_directory(path);
    }
    ~TestFolder() { std::filesystem::remove_all(path); }
};

TEST_CASE("pictures whose data goes on far past their size are refused") {
    const TestFolder folder("voxeler_picture_test");
    const std::filesystem::path file = folder.path / "a.png";
    // 64 x 64 with 16 bits for each of four channels, in one piece and interlaced.
    for (const bool interlaced : {false, true}) {
        write_file(file, png_around(64, 64, 16, 6, interlaced, packed_zeros(64 * 64 * 8 + 1000)));
        const Image image = read_image(file);
        CHECK(image.width == 64);
        CHECK(image.pixels == std::vector<Rgba>(64 * 64, Rgba{0, 0, 0, 0}));
    }
    write_file(file, png_around(1, 1, 8, 6, false, packed_zeros(20'000'000)));
    CHECK_THROWS_AS(read_image(file), ImportError);
}

TEST_CASE("damaged pictures fail cleanly") {
    std::vector<uint8_t> pixels(16 * 9 * 4);
    std::mt19937 rng(4);
    for (uint8_t& p : pixels) p = static_cast<uint8_t>(rng());
    std::vector<std::byte> jpeg;
    const auto append = [](void* to, void* data, int size) {
        const auto bytes = std::as_bytes(std::span(static_cast<const uint8_t*>(data), static_cast<size_t>(size)));
        static_cast<std::vector<std::byte>*>(to)->insert(static_cast<std::vector<std::byte>*>(to)->end(), bytes.begin(), bytes.end());
    };
    REQUIRE(stbi_write_jpg_to_func(append, &jpeg, 16, 9, 4, pixels.data(), 30) != 0);
    const std::vector<std::vector<std::byte>> seeds{png_bytes(16, 9, std::as_bytes(std::span(pixels))), png_around(20, 9, 4, 0, true, packed_zeros(400)), jpeg, hdr_bytes({16, 4, std::vector<float>(16 * 4 * 3, 0.7f)})};
    const TestFolder folder("voxeler_damage_test");
    int rejected = 0;
    for (size_t round = 0; round < 6000; ++round) {
        std::vector<std::byte> bytes = seeds[round % seeds.size()];
        for (unsigned e = 0; e <= rng() % 4; ++e) bytes[rng() % bytes.size()] = static_cast<std::byte>(rng());
        if (rng() % 8 == 0) bytes.resize(rng() % bytes.size());
        // Without waiting for the disk.
        std::ofstream(folder.path / "a", std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        try {
            if (round % seeds.size() == 3) read_hdr(folder.path / "a");
            else read_image(folder.path / "a");
        } catch (const ImportError&) {
            ++rejected;
        }
    }
    CHECK(rejected > 100);
    CHECK(rejected < 6000);
}

TEST_CASE("other renderers get the whole scene") {
    const Document doc = with_model(new_document({8, 8, 8}), 0, with_box(VoxelModel{{8, 8, 8}}, {2, 2, 2}, {5, 5, 5}, 1));
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "voxeler_offline_test";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directory(folder);
    RenderSettings settings;
    settings.sky = SkyKind::Atmosphere;
    const OfflineScene scene = offline_scene(doc, 0, {Camera{}, 32, 16, 4, true}, settings, std::nullopt);
    REQUIRE(scene.parts.size() == 1);
    CHECK(scene.parts[0].faces.size() == 6);
    for (const OfflineEngine& engine : offline_engines()) {
        CAPTURE(engine.name);
        const auto arguments = write_job(engine, scene, folder, "renderers");
        CHECK(std::filesystem::path(arguments.front()) == "renderers/python/bin/python3");
        CHECK(arguments.back() == to_utf8(folder));
        CHECK(std::filesystem::file_size(folder / "corners.raw") == 6 * 4 * 3 * sizeof(float));
        CHECK(std::filesystem::file_size(folder / "render.py") == engine.script.size());
        CHECK(std::filesystem::exists(folder / "sky.hdr"));
    }
    CHECK_THROWS_AS(read_light(folder, 32, 16), FileError);
    const std::vector<float> light(32 * 16 * 4, 0.5f), noise(32 * 16, 0.1f);
    write_file(folder / kPictureFile, std::as_bytes(std::span(light)));
    CHECK(read_light(folder, 32, 16).noise.empty());
    CHECK_THROWS_AS(read_light(folder, 16, 16), ImportError);
    write_file(folder / kNoiseFile, std::as_bytes(std::span(noise)));
    CHECK(read_light(folder, 32, 16).noise.size() == noise.size());
    CHECK(progress_in("@done 0.25")->done == doctest::Approx(0.25f));
    CHECK(progress_in("@doing Building")->status == "Building");
    CHECK_FALSE(progress_in("@done soon"));
    CHECK_FALSE(progress_in("anything else"));
    std::filesystem::remove_all(folder);
}

TEST_CASE("other renderers never get a number without a value") {
    const Document doc = with_model(new_document({8, 8, 8}), 0, with_box(VoxelModel{{8, 8, 8}}, {2, 2, 2}, {5, 5, 5}, 1));
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "voxeler_limits_test";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directory(folder);
    const auto scene_of = [&](const RenderSettings& settings) {
        write_job(offline_engines().front(), offline_scene(doc, 0, {Camera{}, 32, 16, 4, true}, settings, std::nullopt), folder, "renderers");
        const std::vector<std::byte> bytes = read_file(folder / "scene.json");
        return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    };
    RenderSettings settings = render_settings_from({{{"_type", "_ground"}, {"_color", "-20 1e30 128"}}, {{"_type", "_setting"}, {"_ground", "1"}}});
    CHECK(settings.ground_color.x == 0.0f);
    CHECK(settings.ground_color.y == 1.0f);
    CHECK(scene_of(settings).find("nan") == std::string::npos);
    CHECK(scene_of(settings).find("inf") == std::string::npos);
    settings.sky_intensity = std::numeric_limits<float>::infinity();
    settings.sky = SkyKind::Uniform;
    CHECK_THROWS_AS(scene_of(settings), InvalidArgument);
    std::filesystem::remove_all(folder);
}

TEST_CASE("every kind of computer gets the same versions of Cycles and LuxCore") {
    // The name and version at the start of a file name, as in numpy-2.6.0-cp313-cp313-win_amd64.whl.
    const auto versions_in = [](std::string_view list) {
        std::vector<std::string> out;
        for (const RendererPart& part : parts_in(list)) {
            std::istringstream lines(part.files);
            for (std::string name, bytes, checksum, address; lines >> name >> bytes >> checksum >> address;) {
                CAPTURE(address);
                CHECK(std::stoull(bytes) > 0);
                CHECK(checksum.size() == 64);
                CHECK(checksum.find_first_not_of("0123456789abcdef") == std::string::npos);
                CHECK(address.starts_with("https://"));
                const std::string file = address.substr(address.rfind('/') + 1);
                out.push_back(name + " " + file.substr(0, file.find('-', file.find('-') + 1)));
            }
        }
        return out;
    };
    const auto [mac, linux_list, windows_list] = renderer_lists();
    std::vector<std::string> wanted = versions_in(mac);
    CHECK(wanted.size() == 7);
    // Mitsuba is for the Mac only.
    std::erase_if(wanted, [](const std::string& file) { return file.starts_with("mitsuba "); });
    CHECK(wanted.size() == 4);
    CHECK(versions_in(linux_list) == wanted);
    CHECK(versions_in(windows_list) == wanted);
}

TEST_CASE("parts of the other renderers are told apart by their exact files") {
    const std::vector<RendererPart> parts = parts_in("# size, checksum, address\npython 10 aa https://a/p.tar.gz\nmitsuba 5 bb https://a/m.whl\npython 2 cc https://a/n.whl\n");
    REQUIRE(parts.size() == 2);
    CHECK(parts[0].name == kPythonPart);
    CHECK(parts[0].bytes == 12);
    CHECK_THROWS_AS(parts_in("python many aa https://a"), ImportError);
    if (!renderer_parts().empty())
        for (const OfflineEngine& engine : offline_engines()) CHECK(renderer_part(engine.part));

    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "voxeler_parts_test";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder / "python");
    CHECK_FALSE(has_part(folder, parts[0]));
    write_text(folder / "python/files.txt", "python 10 aa https://a/p.tar.gz\n");
    CHECK_FALSE(has_part(folder, parts[0]));
    write_text(folder / "python/files.txt", parts[0].files);
    CHECK(has_part(folder, parts[0]));
    std::filesystem::remove_all(folder);
}
