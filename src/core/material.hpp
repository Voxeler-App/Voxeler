#pragma once

#include "document.hpp"

namespace vxl {

enum class MaterialKind { Diffuse, Metal, Glass, Emissive };

struct Material {
    MaterialKind kind = MaterialKind::Diffuse;
    float roughness = 0.1f;
    float metalness = 1.0f;     // Metal: share of metallic reflection
    float transparency = 0.8f;  // Glass: share of light refracted
    float refraction = 1.3f;    // Glass: index of refraction
    float density = 0.05f;      // Glass: absorption per voxel
    float emission = 1.0f;      // Emissive: 0..1
    float power = 0.0f;         // Emissive: 0..4, exponential boost
};

float number_or(const Dict& d, const std::string& key, float missing);
std::string number_text(float value);

Material material_from(const Dict& d);
// Keeps keys Voxeler does not use.
Dict with_material(const Dict& d, const Material& m);
float radiance_of(const Material& m);

}  // namespace vxl
