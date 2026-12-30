#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest.h>

#include <numbers>

#include "core/brush.hpp"
#include "core/material.hpp"
#include "core/scene.hpp"
#include "core/vox_io.hpp"
#include "render/image_io.hpp"
#include "render/renderer.hpp"

using namespace vxl;

namespace {

constexpr float kPi = std::numbers::pi_v<float>;

gpu::Device& device() {
    static const std::unique_ptr<gpu::Device> d = gpu::create_offscreen_device();
    return *d;
}

struct Scene {
    VoxelModel model{{8, 8, 8}};
    Palette palette = starter_palette();
    std::array<Dict, 256> materials{};
    RenderSettings settings;
    Camera camera;
    SkyImage sky;
};

Scene white_cube(const Material& material) {
    Scene s;
    s.model = attach(s.model, box_cells({2, 2, 2}, {5, 5, 5}), 1);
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
    Renderer r(device(), gpu::Format::RGBA8);
    const BrickMap map = brickmap_of_model(s.model, {});
    r.set_voxels(map);
    r.set_colors(map, s.palette, s.materials);
    if (!s.sky.rgb.empty()) r.set_sky_image(s.sky);
    r.resize_render(size, size);
    for (int i = 0; i < samples; ++i) {
        r.add_sample(s.camera, s.settings);
        device().submit();
    }
    const std::vector<float> light = r.read_mean_light();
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
    s.camera = {target, 0.4f, 0.35f, 40.0f, 0.5f, false};
    return s;
}

// Every material type, instances, a mirrored instance and a highlighted one.
Document showcase() {
    Document d = new_document({24, 24, 12});
    VoxelModel m({24, 24, 12});
    m = attach(m, box_cells({0, 0, 0}, {23, 23, 0}), 242);
    m = attach(m, offset_cells(ball_cells({}, 9), {6, 6, 5}), 40);
    m = attach(m, box_cells({14, 3, 1}, {20, 9, 7}), 60);
    m = attach(m, offset_cells(ball_cells({}, 7), {6, 17, 4}), 90);
    m = attach(m, box_cells({15, 15, 1}, {19, 19, 2}), 20);
    d = with_model(d, 0, m);
    d.materials[40] = with_material({}, {MaterialKind::Metal, 0.15f, 1.0f, 0.0f, 1.5f, 0.0f, 0.0f, 0.0f});
    d.materials[60] = with_material({}, {MaterialKind::Glass, 0.0f, 0.0f, 0.95f, 1.5f, 0.02f, 0.0f, 0.0f});
    d.materials[20] = with_material({}, {MaterialKind::Emissive, 0.0f, 0.0f, 0.0f, 1.5f, 0.0f, 1.0f, 1.0f});
    const Added copy = duplicate_linked(d, 2, {26, 0, 0});
    return with_transform(copy.doc, copy.node, 0, {{{Vec3i{0, 1, 0}, Vec3i{-1, 0, 0}, Vec3i{0, 0, 1}}}, {26, 0, 6}});
}

void dump_showcase(const std::filesystem::path& folder) {
    const Document d = showcase();
    const BrickMap map = brickmap_of_scene(d, 0, {2});
    Renderer r(device(), gpu::Format::RGBA8);
    r.set_voxels(map);
    r.set_colors(map, d.palette, d.materials);
    const Vec3i high = map.origin + map.bricks * kBrickSize;
    const Camera camera = framed({}, to_float(map.origin), to_float(high));
    const auto target = device().create_texture({{480, 320, 1}, gpu::Format::RGBA8, false, true});
    r.draw_edit_view(target, camera, map.origin, high, {});
    write_file(folder / "edit.png", png_bytes(480, 320, device().read_back(target)));
    RenderSettings s;
    s.sky = SkyKind::Gradient;
    r.resize_render(480, 320);
    for (int i = 0; i < 64; ++i) {
        r.add_sample(camera, s);
        device().submit();
    }
    r.draw_render(target, s, true);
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
    SUBCASE("image sky") {
        Scene s = white_cube({});
        s.settings.sky = SkyKind::Image;
        s.sky = {32, 16, std::vector<float>(32 * 16 * 3, 1.0f)};
        CHECK(center_light(s, 64, 24, 256).y == doctest::Approx(1.0f).epsilon(0.01f));
    }
}

TEST_CASE("rough metal reflects what direct integration of its lobe predicts") {
    for (const float roughness : {0.4f, 0.8f}) {
        Scene s = white_cube({MaterialKind::Metal, roughness, 1.0f, 0.0f, 1.5f, 0.0f, 0.0f, 0.0f});
        s.camera = {{4.0f, 4.0f, 6.0f}, 0.4f, 0.8f, 40.0f, 0.5f, false};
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
    s.model = attach(s.model, box_cells({4, 2, 0}, {4, 6, 7}), 1);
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
}

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--dump") {
        dump_showcase(argv[2]);
        return 0;
    }
    return doctest::Context(argc, argv).run();
}
