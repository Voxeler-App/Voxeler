#include "material.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace vxl {

float number_or(const Dict& d, const std::string& key, float missing) {
    const auto it = d.find(key);
    if (it == d.end()) return missing;
    char* end = nullptr;
    const float v = std::strtof(it->second.c_str(), &end);
    if (end == it->second.c_str() || *end != '\0' || !std::isfinite(v)) throw VoxFormatError("bad number for " + key + ": '" + it->second + "'");
    return v;
}

std::string number_text(float value) {
    std::array<char, 32> text{};
    for (const int digits : {6, 9}) {
        std::snprintf(text.data(), text.size(), "%.*g", digits, static_cast<double>(value));
        if (std::strtof(text.data(), nullptr) == value) break;
    }
    return text.data();
}

Material material_from(const Dict& d) {
    Material m;
    const auto it = d.find("_type");
    const std::string type = it == d.end() ? "_diffuse" : it->second;
    const float weight = number_or(d, "_weight", 1.0f);
    m.roughness = number_or(d, "_rough", m.roughness);
    m.refraction = d.contains("_ri") ? number_or(d, "_ri", m.refraction) : 1.0f + number_or(d, "_ior", m.refraction - 1.0f);
    m.density = d.contains("_d") ? number_or(d, "_d", m.density) : number_or(d, "_att", m.density);
    m.power = std::clamp(number_or(d, "_flux", m.power), 0.0f, 10.0f);
    if (type == "_metal") {
        m.kind = MaterialKind::Metal;
        m.metalness = number_or(d, "_metal", weight);
    } else if (type == "_blend") {
        m.kind = MaterialKind::Plastic;
    } else if (type == "_glass") {
        const auto inside = d.find("_media_type");
        const bool cloudy = inside != d.end() && (inside->second == "_scatter" || inside->second == "_sss");
        m.kind = cloudy ? MaterialKind::Wax : MaterialKind::Glass;
        m.transparency = number_or(d, "_trans", number_or(d, "_alpha", weight));
    } else if (type == "_emit") {
        m.kind = MaterialKind::Emissive;
        m.emission = std::clamp(number_or(d, "_emit", weight), 0.0f, 1.0f);
    }
    return m;
}

Dict with_material(const Dict& d, const Material& m) {
    Dict out = d;
    const auto put = [&](const std::string& key, float v) { out[key] = number_text(v); };
    switch (m.kind) {
        case MaterialKind::Diffuse: out["_type"] = "_diffuse"; break;
        case MaterialKind::Metal:
            out["_type"] = "_metal";
            put("_metal", m.metalness);
            put("_weight", m.metalness);
            break;
        case MaterialKind::Plastic: out["_type"] = "_blend"; break;
        case MaterialKind::Wax:
        case MaterialKind::Glass:
            out["_type"] = "_glass";
            out["_media_type"] = m.kind == MaterialKind::Wax ? "_scatter" : "_absorb";
            put("_trans", m.transparency);
            put("_alpha", m.transparency);
            put("_weight", m.transparency);
            break;
        case MaterialKind::Emissive:
            out["_type"] = "_emit";
            put("_emit", m.emission);
            put("_weight", m.emission);
            break;
    }
    put("_rough", m.roughness);
    put("_ior", m.refraction - 1.0f);
    put("_ri", m.refraction);
    put("_d", m.density);
    put("_att", m.density);
    put("_flux", m.power);
    return out;
}

float radiance_of(const Material& m) { return m.kind == MaterialKind::Emissive ? m.emission * std::pow(4.0f, m.power) : 0.0f; }
float extinction_of(const Material& m) { return std::max(m.density, 0.0f) * (m.kind == MaterialKind::Wax ? 20.0f : 4.0f); }

const std::array<ReadyMaterial, 6> kReadyMaterials{{
    {"Matte", {.kind = MaterialKind::Diffuse}},
    {"Plastic", {.kind = MaterialKind::Plastic, .roughness = 0.25f, .refraction = 1.5f}},
    {"Metal", {.kind = MaterialKind::Metal, .roughness = 0.25f}},
    {"Glass", {.kind = MaterialKind::Glass, .roughness = 0.0f, .transparency = 1.0f, .refraction = 1.5f}},
    {"Wax", {.kind = MaterialKind::Wax, .roughness = 0.35f, .transparency = 1.0f, .refraction = 1.45f}},
    {"Light", {.kind = MaterialKind::Emissive, .power = 1.0f}},
}};

}  // namespace vxl
