#pragma once

#include "format/document.hpp"

namespace vxl {

// Shaders use these numbers.
enum class MaterialKind { Diffuse, Metal, Glass, Emissive, Plastic, Wax };

struct Material {
    MaterialKind kind = MaterialKind::Diffuse;
    float roughness = 0.1f;
    float metalness = 1.0f;     // Metal: share of metallic reflection
    float transparency = 0.8f;  // Glass: share of light refracted
    float refraction = 1.3f;    // Glass, Plastic, Wax: index of refraction
    float density = 0.05f;      // Glass: how much color it adds. Wax: how soon light turns inside
    float emission = 1.0f;      // Emissive: 0..1
    float power = 0.0f;         // Emissive: 0..4, exponential boost
};

float number_or(const Dict& d, const std::string& key, float missing);
std::string number_text(float value);  // reads back as exactly the same number

Material material_from(const Dict& d);
// Keeps keys Voxeler does not use.
Dict with_material(const Dict& d, const Material& m);
float radiance_of(const Material& m);
// Per voxel of a ray's way inside: what glass absorbs of a missing color, and how often wax turns the ray.
float extinction_of(const Material& m);

struct ReadyMaterial {
    const char* name;
    Material material;
};
extern const std::array<ReadyMaterial, 6> kReadyMaterials;

}  // namespace vxl
