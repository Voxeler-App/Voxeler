#include "lighting.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vxl {
namespace {

Vec3f untinted(const RenderSettings& s) { return s.sun_color * (s.sun_intensity * std::numbers::pi_v<float>); }

}  // namespace

Vec3f sun_direction(const RenderSettings& s) {
    constexpr float kDegrees = std::numbers::pi_v<float> / 180.0f;
    const float e = s.sun_elevation * kDegrees, a = s.sun_azimuth * kDegrees;
    return {std::cos(e) * std::cos(a), std::cos(e) * std::sin(a), std::sin(e)};
}

Vec3f sunlight_of(const RenderSettings& s) { return s.sky == SkyKind::Atmosphere ? untinted(s) * sun_tint(atmosphere_of(s)) : untinted(s); }
float sun_radius(const RenderSettings& s) { return 0.005f + 0.45f * std::clamp(s.sun_size, 0.0f, 1.0f); }

Vec3f sky_scale(const RenderSettings& s) {
    switch (s.sky) {
        case SkyKind::Uniform: return s.sky_color * s.sky_intensity;
        case SkyKind::Atmosphere: return untinted(s);
        case SkyKind::Image: return Vec3f{1.0f, 1.0f, 1.0f} * s.image_intensity;
    }
    return {};
}

float sky_turn(const RenderSettings& s) { return s.sky == SkyKind::Atmosphere ? -s.sun_azimuth / 360.0f : (s.sky == SkyKind::Image ? s.image_rotation : 0.0f); }

float fog_density(const RenderSettings& s, float scene_size) { return 4.0f * s.fog * s.fog / scene_size; }

}  // namespace vxl
