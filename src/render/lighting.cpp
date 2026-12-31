#include "lighting.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace vxl {
namespace {

Vec3f untinted(const RenderSettings& s) { return s.sun_color * (s.sun_intensity * std::numbers::pi_v<float>); }

// Share of its light that level ground gets from the sun, which may be partly below it.
float sun_share(const RenderSettings& s) {
    constexpr int kRings = 32, kSectors = 32;
    const Vec3f toward = sun_direction(s);
    const float edge = std::cos(sun_radius(s)), level = std::sqrt(std::max(1.0f - toward.z * toward.z, 0.0f));
    float sum = 0.0f;
    for (int i = 0; i < kRings; ++i) {
        const float along = 1.0f - (1.0f - edge) * (static_cast<float>(i) + 0.5f) / kRings, across = std::sqrt(1.0f - along * along);
        for (int j = 0; j < kSectors; ++j) sum += std::max(toward.z * along + level * across * std::cos((static_cast<float>(j) + 0.5f) / kSectors * 2.0f * std::numbers::pi_v<float>), 0.0f);
    }
    return sum / (kRings * kSectors);
}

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

Vec3f plain_sky_like(const SkyImage& sky) {
    const auto w = static_cast<size_t>(sky.width), h = static_cast<size_t>(sky.height);
    std::array<double, 3> sum{};
    const auto lower = [&](size_t row) { return std::pow(std::sin(std::min(static_cast<double>(row) / static_cast<double>(h), 0.5) * std::numbers::pi), 2.0); };
    for (size_t y = 0; 2 * y < h; ++y) {
        const double weight = (lower(y + 1) - lower(y)) / static_cast<double>(w);
        for (size_t x = 0; x < w; ++x)
            for (size_t c = 0; c < 3; ++c) sum[c] += weight * static_cast<double>(sky.rgb[(y * w + x) * 3 + c]);
    }
    return {static_cast<float>(sum[0]), static_cast<float>(sum[1]), static_cast<float>(sum[2])};
}

std::optional<Vec3f> backdrop_light(const RenderSettings& s, Vec3f plain_sky) {
    if (s.backdrop == Backdrop::Color) return linear(s.backdrop_color);
    if (s.backdrop != Backdrop::Ground) return std::nullopt;
    return linear(s.ground_color) * (plain_sky + sunlight_of(s) * (sun_share(s) / std::numbers::pi_v<float>));
}

float fog_density(const RenderSettings& s, float scene_size) { return 4.0f * s.fog * s.fog / scene_size; }

}  // namespace vxl
