#pragma once

#include "format/document.hpp"

namespace vxl {

enum class SkyKind { Uniform, Atmosphere, Image };
enum class Backdrop { Sky, Color, Transparent, Ground };  // Ground: as bright as open ground, so that no horizon shows

struct RenderSettings {
    Vec3f sun_color{1.0f, 1.0f, 1.0f};
    float sun_intensity = 0.7f;
    float sun_elevation = 50.0f;  // degrees
    float sun_azimuth = 50.0f;
    float sun_size = 0.07f;  // 0..1, softness of shadows
    SkyKind sky = SkyKind::Uniform;
    Vec3f sky_color{1.0f, 1.0f, 1.0f};
    float sky_intensity = 0.7f;
    std::string sky_image{};  // file of the picture around the scene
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
    int scatter_bounces = 5;  // inside fog
    bool sun_disk = false;
    float rayleigh = 0.4f;  // air
    Vec3f rayleigh_color{0.176f, 0.408f, 1.0f};
    float mie = 0.4f;  // haze
    Vec3f mie_color{1.0f, 1.0f, 1.0f};
    float mie_forward = 0.85f;
    float ozone = 0.0f;
    Vec3f ozone_color{0.412f, 1.0f, 0.431f};
    float fog = 0.0f;  // 0..1
    Vec3f fog_color{1.0f, 1.0f, 1.0f};
    float fog_forward = 0.0f;  // -1..1, scattering toward the light's direction of travel
    float fog_height = 0.5f;   // in scene sizes
    int blades = 0;            // lens opening: 0 is round
    float blade_rotation = 0.0f;  // turns
    float vignette = 0.0f;
    float bloom_mix = 0.5f;
    float bloom_size = 0.0f;  // 0 is off
    float bloom_stretch = 0.0f;
    float bloom_threshold = 1.0f;
    Backdrop backdrop = Backdrop::Sky;
    Vec3f backdrop_color{};
    bool show_grid = false;
    Vec3f grid_color{};
    float grid_spacing = 1.0f;
    float grid_width = 0.02f;
    bool show_edges = false;
    Vec3f edge_color{};
    float edge_width = 0.2f;

    friend bool operator==(const RenderSettings&, const RenderSettings&) = default;
};

// Ready light. Camera, lines and quality stay as they are, and so does a backdrop that is a color or transparent.
enum class Look { Studio, Daylight, Sunset, Night };
RenderSettings with_look(const RenderSettings& s, Look look);
// For new scenes.
RenderSettings usual_settings();

// The usual ones when the file has none.
RenderSettings render_settings_from(const std::vector<Dict>& objects);
// Updates known keys in place and keeps everything else.
std::vector<Dict> with_render_settings(const std::vector<Dict>& objects, const RenderSettings& s);
// Names another picture, and changes nothing else.
std::vector<Dict> with_sky_image(std::vector<Dict> objects, const std::string& file);

}  // namespace vxl
