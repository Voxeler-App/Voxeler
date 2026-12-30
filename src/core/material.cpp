#include "material.hpp"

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
    char text[32];
    std::snprintf(text, sizeof text, "%g", static_cast<double>(value));
    return text;
}

Material material_from(const Dict& d) {
    Material m;
    const auto it = d.find("_type");
    const std::string type = it == d.end() ? "_diffuse" : it->second;
    const float weight = number_or(d, "_weight", 1.0f);
    m.roughness = number_or(d, "_rough", m.roughness);
    m.refraction = d.contains("_ri") ? number_or(d, "_ri", m.refraction) : 1.0f + number_or(d, "_ior", m.refraction - 1.0f);
    m.density = d.contains("_d") ? number_or(d, "_d", m.density) : number_or(d, "_att", m.density);
    m.power = number_or(d, "_flux", m.power);
    if (type == "_metal") {
        m.kind = MaterialKind::Metal;
        m.metalness = number_or(d, "_metal", weight);
    } else if (type == "_glass") {
        m.kind = MaterialKind::Glass;
        m.transparency = number_or(d, "_trans", number_or(d, "_alpha", weight));
    } else if (type == "_emit") {
        m.kind = MaterialKind::Emissive;
        m.emission = number_or(d, "_emit", weight);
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
        case MaterialKind::Glass:
            out["_type"] = "_glass";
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

}  // namespace vxl
