#pragma once

#include <vector>

#include "core/render_settings.hpp"

namespace vxl {

struct SkyImage {
    int width = 0, height = 0;
    std::vector<float> rgb;
};

struct Atmosphere {
    Vec3f rayleigh, mie, ozone;  // per meter at the ground, ozone at its peak
    float forward = 0.0f;
    float elevation = 0.0f;  // of the sun, in radians
    friend bool operator==(const Atmosphere&, const Atmosphere&) = default;
};

Atmosphere atmosphere_of(const RenderSettings& settings);
// Sky seen from the ground, per unit of sunlight. The sun stands at azimuth 0.
SkyImage sky_of(const Atmosphere& air);
// Sunlight left at the ground, relative to a sun overhead.
Vec3f sun_tint(const Atmosphere& air);

}  // namespace vxl
