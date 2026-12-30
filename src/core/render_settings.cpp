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
    const auto v = numbers<3>(d, key, {missing.x * 255.0f, missing.y * 255.0f, missing.z * 255.0f});
    return Vec3f{v[0], v[1], v[2]} / 255.0f;
}

std::string color_text(Vec3f c) {
    std::string out;
    for (int a = 0; a < 3; ++a) out += (a ? " " : "") + std::to_string(std::lround(std::clamp(c[a], 0.0f, 1.0f) * 255.0f));
    return out;
}

}  // namespace

RenderSettings render_settings_from(const std::vector<Dict>& objects) {
    RenderSettings s;
    if (const Dict* d = find_object(objects, "_inf")) {
        s.sun_intensity = number_or(*d, "_i", s.sun_intensity);
        s.sun_color = color_or(*d, "_k", s.sun_color);
        const auto angles = numbers<2>(*d, "_angle", {s.sun_elevation, s.sun_azimuth});
        s.sun_elevation = angles[0];
        s.sun_azimuth = angles[1];
        s.sun_size = number_or(*d, "_area", s.sun_size);
    }
    if (const Dict* d = find_object(objects, "_uni")) {
        s.sky_intensity = number_or(*d, "_i", s.sky_intensity);
        s.sky_color = color_or(*d, "_k", s.sky_color);
    }
    if (const Dict* d = find_object(objects, "_ibl")) {
        s.image_intensity = number_or(*d, "_i", s.image_intensity);
        s.image_rotation = number_or(*d, "_rot", s.image_rotation);
    }
    if (const Dict* d = find_object(objects, "_env")) {
        const float mode = number_or(*d, "_mode", 0.0f);
        s.sky = mode == 2.0f ? SkyKind::Gradient : (mode == 1.0f ? SkyKind::Image : SkyKind::Uniform);
    }
    if (const Dict* d = find_object(objects, "_lens")) s.field_of_view = number_or(*d, "_fov", s.field_of_view);
    if (const Dict* d = find_object(objects, "_film")) {
        s.exposure = number_or(*d, "_expo", s.exposure);
        s.filmic = number_or(*d, "_aces", 1.0f) != 0.0f;
        s.gamma = number_or(*d, "_gam", s.gamma);
    }
    if (const Dict* d = find_object(objects, "_ground")) s.ground_color = color_or(*d, "_color", s.ground_color);
    if (const Dict* d = find_object(objects, "_setting")) s.ground = number_or(*d, "_ground", 1.0f) != 0.0f;
    if (const Dict* d = find_object(objects, "_bounce")) s.bounces = static_cast<int>(number_or(*d, "_specular", 5.0f));
    if (const Dict* d = find_object(objects, "_vxl_lens")) s.aperture = number_or(*d, "_radius", s.aperture);
    s.bounces = std::clamp(s.bounces, 1, 16);
    s.field_of_view = std::clamp(s.field_of_view, 1.0f, 170.0f);
    s.gamma = std::clamp(s.gamma, 0.1f, 10.0f);
    return s;
}

std::vector<Dict> with_render_settings(const std::vector<Dict>& objects, const RenderSettings& s) {
    std::vector<Dict> out = objects;
    Dict& sun = object_ref(out, "_inf");
    sun["_i"] = number_text(s.sun_intensity);
    sun["_k"] = color_text(s.sun_color);
    sun["_angle"] = number_text(s.sun_elevation) + " " + number_text(s.sun_azimuth);
    sun["_area"] = number_text(s.sun_size);
    Dict& sky = object_ref(out, "_uni");
    sky["_i"] = number_text(s.sky_intensity);
    sky["_k"] = color_text(s.sky_color);
    Dict& image = object_ref(out, "_ibl");
    image["_i"] = number_text(s.image_intensity);
    image["_rot"] = number_text(s.image_rotation);
    object_ref(out, "_env")["_mode"] = s.sky == SkyKind::Gradient ? "2" : (s.sky == SkyKind::Image ? "1" : "0");
    object_ref(out, "_lens")["_fov"] = number_text(s.field_of_view);
    Dict& film = object_ref(out, "_film");
    film["_expo"] = number_text(s.exposure);
    film["_aces"] = s.filmic ? "1" : "0";
    film["_gam"] = number_text(s.gamma);
    object_ref(out, "_ground")["_color"] = color_text(s.ground_color);
    object_ref(out, "_setting")["_ground"] = s.ground ? "1" : "0";
    object_ref(out, "_bounce")["_specular"] = std::to_string(s.bounces);
    object_ref(out, "_vxl_lens")["_radius"] = number_text(s.aperture);
    return out;
}

}  // namespace vxl
