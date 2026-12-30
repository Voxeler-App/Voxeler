#pragma once

#include "document.hpp"

namespace vxl {

enum class SkyKind { Uniform, Gradient, Image };

struct RenderSettings {
    Vec3f sun_color{1.0f, 1.0f, 1.0f};
    float sun_intensity = 0.7f;
    float sun_elevation = 50.0f;  // degrees
    float sun_azimuth = 50.0f;
    float sun_size = 0.07f;  // 0..1, softness of shadows
    SkyKind sky = SkyKind::Uniform;
    Vec3f sky_color{1.0f, 1.0f, 1.0f};
    float sky_intensity = 0.7f;
    float image_intensity = 1.0f;
    float image_rotation = 0.0f;  // turns
    bool ground = true;
    Vec3f ground_color{0.31f, 0.31f, 0.31f};
    float field_of_view = 45.0f;
    float aperture = 0.0f;
    float exposure = 1.0f;
    bool filmic = true;
    float gamma = 2.2f;
    int bounces = 5;

    friend bool operator==(const RenderSettings&, const RenderSettings&) = default;
};

RenderSettings render_settings_from(const std::vector<Dict>& objects);
// Updates known keys in place and keeps everything else.
std::vector<Dict> with_render_settings(const std::vector<Dict>& objects, const RenderSettings& s);

}  // namespace vxl
