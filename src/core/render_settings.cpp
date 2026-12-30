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
        s.sun_disk = number_or(*d, "_disk", 0.0f) != 0.0f;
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
        s.sky = mode == 2.0f ? SkyKind::Atmosphere : (mode == 1.0f ? SkyKind::Image : SkyKind::Uniform);
    }
    if (const Dict* d = find_object(objects, "_atm")) {
        s.rayleigh = number_or(*d, "_ray_d", s.rayleigh);
        s.rayleigh_color = color_or(*d, "_ray_k", s.rayleigh_color);
        s.mie = number_or(*d, "_mie_d", s.mie);
        s.mie_color = color_or(*d, "_mie_k", s.mie_color);
        s.mie_forward = number_or(*d, "_mie_g", s.mie_forward);
        s.ozone = number_or(*d, "_o3_d", s.ozone);
        s.ozone_color = color_or(*d, "_o3_k", s.ozone_color);
    }
    if (const Dict* d = find_object(objects, "_fog_uni")) {
        s.fog = number_or(*d, "_d", s.fog);
        s.fog_color = color_or(*d, "_k", s.fog_color);
        s.fog_forward = number_or(*d, "_g", s.fog_forward);
    }
    if (const Dict* d = find_object(objects, "_vxl_fog")) s.fog_height = number_or(*d, "_height", s.fog_height);
    if (const Dict* d = find_object(objects, "_bloom")) {
        s.bloom_mix = number_or(*d, "_mix", s.bloom_mix);
        s.bloom_size = number_or(*d, "_scale", s.bloom_size);
        s.bloom_stretch = number_or(*d, "_aspect", s.bloom_stretch);
        s.bloom_threshold = number_or(*d, "_threshold", s.bloom_threshold);
    }
    if (const Dict* d = find_object(objects, "_bg")) s.backdrop_color = color_or(*d, "_color", s.backdrop_color);
    if (const Dict* d = find_object(objects, "_grid")) {
        s.grid_color = color_or(*d, "_color", s.grid_color);
        s.grid_spacing = number_or(*d, "_spacing", s.grid_spacing);
        s.grid_width = number_or(*d, "_width", s.grid_width);
    }
    if (const Dict* d = find_object(objects, "_edge")) {
        s.edge_color = color_or(*d, "_color", s.edge_color);
        s.edge_width = number_or(*d, "_width", s.edge_width);
    }
    if (const Dict* d = find_object(objects, "_lens")) {
        s.field_of_view = number_or(*d, "_fov", s.field_of_view);
        s.blades = static_cast<int>(std::clamp(number_or(*d, "_blade_n", 0.0f), 0.0f, 16.0f));
        s.blade_rotation = number_or(*d, "_blade_r", s.blade_rotation);
    }
    if (const Dict* d = find_object(objects, "_film")) {
        s.exposure = number_or(*d, "_expo", s.exposure);
        s.filmic = number_or(*d, "_aces", 1.0f) != 0.0f;
        s.gamma = number_or(*d, "_gam", s.gamma);
        s.vignette = number_or(*d, "_vig", s.vignette);
    }
    if (const Dict* d = find_object(objects, "_ground")) s.ground_color = color_or(*d, "_color", s.ground_color);
    if (const Dict* d = find_object(objects, "_setting")) {
        const auto on = [&](const char* key, float missing) { return number_or(*d, key, missing) != 0.0f; };
        s.ground = on("_ground", 1.0f);
        s.show_grid = on("_grid", 0.0f);
        s.show_edges = on("_edge", 0.0f);
        s.backdrop = on("_bg_a", 0.0f) ? Backdrop::Transparent : (on("_bg_c", 0.0f) ? Backdrop::Color : Backdrop::Sky);
    }
    if (const Dict* d = find_object(objects, "_bounce")) {
        s.bounces = static_cast<int>(std::clamp(number_or(*d, "_specular", 5.0f), 1.0f, 16.0f));
        s.scatter_bounces = static_cast<int>(std::clamp(number_or(*d, "_scatter", 5.0f), 1.0f, 64.0f));
    }
    if (const Dict* d = find_object(objects, "_vxl_lens")) s.aperture = number_or(*d, "_radius", s.aperture);
    s.fog = std::clamp(s.fog, 0.0f, 1.0f);
    s.fog_height = std::clamp(s.fog_height, 0.01f, 10.0f);
    s.grid_spacing = std::clamp(s.grid_spacing, 1.0f, 256.0f);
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
    sun["_disk"] = s.sun_disk ? "1" : "0";
    Dict& sky = object_ref(out, "_uni");
    sky["_i"] = number_text(s.sky_intensity);
    sky["_k"] = color_text(s.sky_color);
    Dict& image = object_ref(out, "_ibl");
    image["_i"] = number_text(s.image_intensity);
    image["_rot"] = number_text(s.image_rotation);
    object_ref(out, "_env")["_mode"] = s.sky == SkyKind::Atmosphere ? "2" : (s.sky == SkyKind::Image ? "1" : "0");
    Dict& air = object_ref(out, "_atm");
    air["_ray_d"] = number_text(s.rayleigh);
    air["_ray_k"] = color_text(s.rayleigh_color);
    air["_mie_d"] = number_text(s.mie);
    air["_mie_k"] = color_text(s.mie_color);
    air["_mie_g"] = number_text(s.mie_forward);
    air["_o3_d"] = number_text(s.ozone);
    air["_o3_k"] = color_text(s.ozone_color);
    Dict& fog = object_ref(out, "_fog_uni");
    fog["_d"] = number_text(s.fog);
    fog["_k"] = color_text(s.fog_color);
    fog["_g"] = number_text(s.fog_forward);
    object_ref(out, "_vxl_fog")["_height"] = number_text(s.fog_height);
    Dict& bloom = object_ref(out, "_bloom");
    bloom["_mix"] = number_text(s.bloom_mix);
    bloom["_scale"] = number_text(s.bloom_size);
    bloom["_aspect"] = number_text(s.bloom_stretch);
    bloom["_threshold"] = number_text(s.bloom_threshold);
    object_ref(out, "_bg")["_color"] = color_text(s.backdrop_color);
    Dict& grid = object_ref(out, "_grid");
    grid["_color"] = color_text(s.grid_color);
    grid["_spacing"] = number_text(s.grid_spacing);
    grid["_width"] = number_text(s.grid_width);
    Dict& edge = object_ref(out, "_edge");
    edge["_color"] = color_text(s.edge_color);
    edge["_width"] = number_text(s.edge_width);
    Dict& lens = object_ref(out, "_lens");
    lens["_fov"] = number_text(s.field_of_view);
    lens["_blade_n"] = std::to_string(s.blades);
    lens["_blade_r"] = number_text(s.blade_rotation);
    Dict& film = object_ref(out, "_film");
    film["_expo"] = number_text(s.exposure);
    film["_aces"] = s.filmic ? "1" : "0";
    film["_gam"] = number_text(s.gamma);
    film["_vig"] = number_text(s.vignette);
    object_ref(out, "_ground")["_color"] = color_text(s.ground_color);
    Dict& shown = object_ref(out, "_setting");
    shown["_ground"] = s.ground ? "1" : "0";
    shown["_grid"] = s.show_grid ? "1" : "0";
    shown["_edge"] = s.show_edges ? "1" : "0";
    shown["_bg_c"] = s.backdrop == Backdrop::Color ? "1" : "0";
    shown["_bg_a"] = s.backdrop == Backdrop::Transparent ? "1" : "0";
    Dict& paths = object_ref(out, "_bounce");
    paths["_specular"] = std::to_string(s.bounces);
    paths["_scatter"] = std::to_string(s.scatter_bounces);
    object_ref(out, "_vxl_lens")["_radius"] = number_text(s.aperture);
    return out;
}

}  // namespace vxl
