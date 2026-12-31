#include "render_settings.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>

#include "material.hpp"

namespace vxl {
namespace {

const Dict* find_object(const std::vector<Dict>& objects, const std::string& type) {
    for (const Dict& d : objects)
        if (const auto it = d.find("_type"); it != d.end() && it->second == type) return &d;
    return nullptr;
}

Dict& object_ref(std::vector<Dict>& objects, const std::string& type) {
    for (Dict& d : objects)
        if (const auto it = d.find("_type"); it != d.end() && it->second == type) return d;
    objects.push_back({{"_type", type}});
    return objects.back();
}

template <size_t N>
std::array<float, N> numbers(const Dict& d, const std::string& key, std::array<float, N> missing) {
    const auto it = d.find(key);
    if (it == d.end()) return missing;
    std::istringstream in(it->second);
    std::array<float, N> out{};
    for (float& v : out)
        if (!(in >> v)) throw VoxFormatError("bad value for " + key + ": '" + it->second + "'");
    return out;
}

Vec3f color_or(const Dict& d, const std::string& key, Vec3f missing) {
    auto v = numbers<3>(d, key, {missing.x * 255.0f, missing.y * 255.0f, missing.z * 255.0f});
    for (float& c : v) c = std::clamp(c, 0.0f, 255.0f);
    return Vec3f{v[0], v[1], v[2]} / 255.0f;
}

std::string color_text(Vec3f c) {
    std::string out;
    for (int a = 0; a < 3; ++a) out += (a ? " " : "") + std::to_string(std::lround(std::clamp(c[a], 0.0f, 1.0f) * 255.0f));
    return out;
}

constexpr const char* kSkyImage = "_path";

// Where the file keeps each setting. Kinds that need more than reading and writing are handled below.
template <typename T>
struct Entry {
    const char *object, *key;
    T RenderSettings::*field;
};
constexpr Entry<float> kNumbers[]{
    {"_inf", "_i", &RenderSettings::sun_intensity}, {"_inf", "_area", &RenderSettings::sun_size},
    {"_uni", "_i", &RenderSettings::sky_intensity}, {"_ibl", "_i", &RenderSettings::image_intensity}, {"_ibl", "_rot", &RenderSettings::image_rotation},
    {"_atm", "_ray_d", &RenderSettings::rayleigh}, {"_atm", "_mie_d", &RenderSettings::mie}, {"_atm", "_mie_g", &RenderSettings::mie_forward}, {"_atm", "_o3_d", &RenderSettings::ozone},
    {"_fog_uni", "_d", &RenderSettings::fog}, {"_fog_uni", "_g", &RenderSettings::fog_forward}, {"_vxl_fog", "_height", &RenderSettings::fog_height},
    {"_bloom", "_mix", &RenderSettings::bloom_mix}, {"_bloom", "_scale", &RenderSettings::bloom_size}, {"_bloom", "_aspect", &RenderSettings::bloom_stretch}, {"_bloom", "_threshold", &RenderSettings::bloom_threshold},
    {"_grid", "_spacing", &RenderSettings::grid_spacing}, {"_grid", "_width", &RenderSettings::grid_width}, {"_edge", "_width", &RenderSettings::edge_width},
    {"_lens", "_fov", &RenderSettings::field_of_view}, {"_lens", "_blade_r", &RenderSettings::blade_rotation}, {"_vxl_lens", "_radius", &RenderSettings::aperture},
    {"_film", "_expo", &RenderSettings::exposure}, {"_film", "_gam", &RenderSettings::gamma}, {"_film", "_vig", &RenderSettings::vignette}};
constexpr Entry<Vec3f> kColors[]{
    {"_inf", "_k", &RenderSettings::sun_color}, {"_uni", "_k", &RenderSettings::sky_color},
    {"_atm", "_ray_k", &RenderSettings::rayleigh_color}, {"_atm", "_mie_k", &RenderSettings::mie_color}, {"_atm", "_o3_k", &RenderSettings::ozone_color},
    {"_fog_uni", "_k", &RenderSettings::fog_color}, {"_bg", "_color", &RenderSettings::backdrop_color}, {"_grid", "_color", &RenderSettings::grid_color},
    {"_edge", "_color", &RenderSettings::edge_color}, {"_ground", "_color", &RenderSettings::ground_color}};
constexpr Entry<bool> kFlags[]{
    {"_inf", "_disk", &RenderSettings::sun_disk}, {"_film", "_aces", &RenderSettings::filmic},
    {"_setting", "_ground", &RenderSettings::ground}, {"_setting", "_grid", &RenderSettings::show_grid}, {"_setting", "_edge", &RenderSettings::show_edges}};

}  // namespace

RenderSettings render_settings_from(const std::vector<Dict>& objects) {
    if (objects.empty()) return usual_settings();
    RenderSettings s;
    const Dict none;
    const auto object = [&](const char* type) -> const Dict& {
        const Dict* d = find_object(objects, type);
        return d ? *d : none;
    };
    for (const auto& e : kNumbers) s.*e.field = number_or(object(e.object), e.key, s.*e.field);
    for (const auto& e : kColors) s.*e.field = color_or(object(e.object), e.key, s.*e.field);
    for (const auto& e : kFlags) s.*e.field = number_or(object(e.object), e.key, s.*e.field ? 1.0f : 0.0f) != 0.0f;
    const auto angles = numbers<2>(object("_inf"), "_angle", {s.sun_elevation, s.sun_azimuth});
    s.sun_elevation = angles[0];
    s.sun_azimuth = angles[1];
    if (const Dict& image = object("_ibl"); image.contains(kSkyImage)) s.sky_image = image.at(kSkyImage);
    const float mode = number_or(object("_env"), "_mode", 0.0f);
    s.sky = mode == 2.0f ? SkyKind::Atmosphere : (mode == 1.0f ? SkyKind::Image : SkyKind::Uniform);
    const auto on = [&](const char* key) { return number_or(object("_setting"), key, 0.0f) != 0.0f; };
    const bool as_ground = number_or(object("_vxl_backdrop"), "_ground", 0.0f) != 0.0f;
    s.backdrop = on("_bg_a") ? Backdrop::Transparent : (on("_bg_c") ? Backdrop::Color : (as_ground ? Backdrop::Ground : Backdrop::Sky));
    const auto whole = [&](const char* type, const char* key, int missing, float low, float high) { return static_cast<int>(std::clamp(number_or(object(type), key, static_cast<float>(missing)), low, high)); };
    s.blades = whole("_lens", "_blade_n", s.blades, 0.0f, 16.0f);
    s.bounces = whole("_bounce", "_specular", s.bounces, 1.0f, 16.0f);
    s.scatter_bounces = whole("_bounce", "_scatter", s.scatter_bounces, 1.0f, 64.0f);
    s.fog = std::clamp(s.fog, 0.0f, 1.0f);
    s.fog_height = std::clamp(s.fog_height, 0.01f, 10.0f);
    s.grid_spacing = std::clamp(s.grid_spacing, 1.0f, 256.0f);
    s.field_of_view = std::clamp(s.field_of_view, 1.0f, 170.0f);
    s.gamma = std::clamp(s.gamma, 0.1f, 10.0f);
    return s;
}

std::vector<Dict> with_render_settings(const std::vector<Dict>& objects, const RenderSettings& s) {
    std::vector<Dict> out = objects;
    const auto flag = [](bool on) { return on ? "1" : "0"; };
    for (const auto& e : kNumbers) object_ref(out, e.object)[e.key] = number_text(s.*e.field);
    for (const auto& e : kColors) object_ref(out, e.object)[e.key] = color_text(s.*e.field);
    for (const auto& e : kFlags) object_ref(out, e.object)[e.key] = flag(s.*e.field);
    object_ref(out, "_inf")["_angle"] = number_text(s.sun_elevation) + " " + number_text(s.sun_azimuth);
    object_ref(out, "_env")["_mode"] = s.sky == SkyKind::Atmosphere ? "2" : (s.sky == SkyKind::Image ? "1" : "0");
    object_ref(out, "_setting")["_bg_c"] = flag(s.backdrop == Backdrop::Color);
    object_ref(out, "_setting")["_bg_a"] = flag(s.backdrop == Backdrop::Transparent);
    object_ref(out, "_vxl_backdrop")["_ground"] = flag(s.backdrop == Backdrop::Ground);
    object_ref(out, "_lens")["_blade_n"] = std::to_string(s.blades);
    object_ref(out, "_bounce")["_specular"] = std::to_string(s.bounces);
    object_ref(out, "_bounce")["_scatter"] = std::to_string(s.scatter_bounces);
    return with_sky_image(std::move(out), s.sky_image);
}

std::vector<Dict> with_sky_image(std::vector<Dict> objects, const std::string& file) {
    Dict& image = object_ref(objects, "_ibl");
    if (file.empty()) image.erase(kSkyImage);
    else image[kSkyImage] = file;
    return objects;
}

RenderSettings with_look(const RenderSettings& s, Look look) {
    const RenderSettings plain;
    RenderSettings out = s;
    out.sun_color = plain.sun_color;
    out.sun_disk = false;
    out.sun_azimuth = plain.sun_azimuth;
    out.sky = SkyKind::Uniform;
    out.fog = 0.0f;
    out.vignette = 0.0f;
    out.exposure = 1.0f;
    out.bloom_size = 0.0f;
    out.rayleigh = plain.rayleigh;
    out.rayleigh_color = plain.rayleigh_color;
    out.mie = plain.mie;
    out.mie_color = plain.mie_color;
    out.mie_forward = plain.mie_forward;
    out.ozone = plain.ozone;
    if (out.backdrop == Backdrop::Sky || out.backdrop == Backdrop::Ground) out.backdrop = look == Look::Studio || look == Look::Night ? Backdrop::Ground : Backdrop::Sky;
    switch (look) {
        case Look::Studio:
            out.sun_intensity = 0.85f;
            out.sun_elevation = 45.0f;
            out.sun_azimuth = 350.0f;  // from the side of the usual view, so that the sides of a box differ
            out.sun_size = 0.3f;
            out.sky_color = {1.0f, 1.0f, 1.0f};
            out.sky_intensity = 0.4f;
            out.ground_color = {0.36f, 0.38f, 0.42f};
            out.exposure = 1.2f;
            out.vignette = 0.5f;
            out.bloom_size = 0.15f;
            break;
        case Look::Daylight:
            out.sky = SkyKind::Atmosphere;
            out.sun_intensity = 1.0f;
            out.sun_elevation = 45.0f;
            out.sun_size = 0.03f;
            out.exposure = 1.3f;
            out.ground_color = {0.4f, 0.4f, 0.4f};
            break;
        case Look::Sunset:
            out.sky = SkyKind::Atmosphere;
            out.sun_intensity = 2.0f;
            out.sun_elevation = 5.0f;
            out.sun_size = 0.05f;
            out.exposure = 2.0f;
            out.ground_color = {0.35f, 0.33f, 0.32f};
            break;
        case Look::Night:
            out.sun_intensity = 0.3f;
            out.sun_elevation = 40.0f;
            out.sun_size = 0.05f;
            out.sun_color = {0.6f, 0.75f, 1.0f};
            out.sky_color = {0.10f, 0.16f, 0.35f};
            out.sky_intensity = 0.6f;
            out.ground_color = {0.2f, 0.2f, 0.2f};
            out.bloom_size = 0.4f;
            break;
    }
    // Exactly as a file would give it back, so that a look can be recognized.
    return render_settings_from(with_render_settings({}, out));
}

RenderSettings usual_settings() { return with_look({}, Look::Studio); }

}  // namespace vxl
