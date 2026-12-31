#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/material.hpp"
#include "core/mesh.hpp"
#include "lighting.hpp"
#include "renderer.hpp"

// Pictures made by other programs. They get a folder with the scene and leave the picture in it.
namespace vxl {

struct OfflinePart {
    Material material;
    Vec3f color;  // linear
    std::vector<std::array<Vec3f, 4>> faces;
};
struct OfflineShot {
    Camera camera;
    int width = 0, height = 0, samples = 0;
    bool denoise = true;
};
// In voxels, z up, with linear colors.
struct OfflineScene {
    OfflineShot shot;
    RenderSettings settings;
    CameraFrame view;
    std::vector<OfflinePart> parts;
    Vec3f center;
    float size = 0.0f;          // corner to corner
    float ground = 0.0f;        // its height
    std::optional<SkyImage> sky;  // azimuth 0 in the middle, turning clockwise to the right, up on top
};

// `sky` is the chosen image, for settings that use one.
OfflineScene offline_scene(const Document& doc, int frame, const OfflineShot& shot, const RenderSettings& settings, const std::optional<SkyImage>& sky);

// What a program left in its folder.
LightImage read_light(const std::filesystem::path& folder, int width, int height);
// As in lighting.hpp.
std::optional<Vec3f> backdrop_light(const OfflineScene& scene);
// Fills what is not covered, when there is something behind it.
LightImage before_backdrop(LightImage image, std::optional<Vec3f> behind);

struct OfflineProgress {
    float done = 0.0f;   // 0..1
    std::string status;  // what it is doing before that
};

// Raw 32-bit floats. Only programs that do not remove noise themselves write how much there is.
inline constexpr const char* kPictureFile = "picture.raw";
inline constexpr const char* kNoiseFile = "noise.raw";

struct OfflineEngine {
    const char* name;
    const char* part;    // of the renderers' folder, see renderer_parts.hpp
    const char* origin;  // where it comes from and what it needs
    const char* limits;  // what its pictures lack
    std::string_view script;
};
std::span<const OfflineEngine> offline_engines();
// Writes everything into `folder` and returns the program to start and its arguments. `renderers` is the folder with the parts.
std::vector<std::string> write_job(const OfflineEngine& engine, const OfflineScene& scene, const std::filesystem::path& folder, const std::filesystem::path& renderers);
// Reads one line a program wrote. Empty when it says nothing about progress.
std::optional<OfflineProgress> progress_in(std::string_view line);

}  // namespace vxl
