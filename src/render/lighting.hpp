#pragma once

#include <optional>

#include "atmosphere.hpp"

namespace vxl {

inline Vec3f linear(Vec3f color) { return {std::pow(color.x, 2.2f), std::pow(color.y, 2.2f), std::pow(color.z, 2.2f)}; }

Vec3f sun_direction(const RenderSettings& settings);
// What the sun gives a surface facing it, and half the angle it covers.
Vec3f sunlight_of(const RenderSettings& settings);
float sun_radius(const RenderSettings& settings);
// Light of the computed or loaded sky image per unit in it, and how far it is turned, in turns.
Vec3f sky_scale(const RenderSettings& settings);
float sky_turn(const RenderSettings& settings);
// The plain sky that lights level ground as much as this one.
Vec3f plain_sky_like(const SkyImage& sky);
// Seen by the camera in place of the sky. None for the sky itself, or for nothing. `plain_sky` lights the ground as much as the sky does.
std::optional<Vec3f> backdrop_light(const RenderSettings& settings, Vec3f plain_sky);
// At the ground, for each cell of a ray's way.
float fog_density(const RenderSettings& settings, float scene_size);

}  // namespace vxl
