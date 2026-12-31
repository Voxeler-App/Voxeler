#pragma once

#include <numbers>
#include <optional>

#include "core/document.hpp"
#include "core/raycast.hpp"

namespace vxl {

enum class Projection { Perspective, Orthographic, Isometric, Panorama };

inline constexpr float kSteepest = std::numbers::pi_v<float> / 2.0f;  // straight down

// Orbits a target. Z is up.
struct Camera {
    Vec3f target{};
    float yaw = -0.9f;
    float pitch = 0.45f;
    float distance = 60.0f;
    float field_of_view = 45.0f;  // vertical, degrees
    Projection projection = Projection::Perspective;

    friend bool operator==(const Camera&, const Camera&) = default;
};

struct CameraFrame {
    Vec3f eye, right, up, forward;  // right and up reach the image edge
    bool orthographic = false;
};

// Panoramas need rays in every direction, so here they count as perspective. The path tracer handles them.
CameraFrame camera_frame(const Camera& camera, float aspect);
CameraFrame panorama_frame(const Camera& camera);
// Screen position in -1..1, y up.
Ray camera_ray(const CameraFrame& frame, float x, float y);
struct ScreenPoint {
    float x = 0.0f, y = 0.0f;
    bool in_front = false;
};
ScreenPoint project(const CameraFrame& frame, Vec3f point);
Camera framed(const Camera& camera, Vec3f low, Vec3f high);
// Looks another way. The pivot stays where it is in the picture.
Camera turned_to(const Camera& camera, Vec3f pivot, float yaw, float pitch);
// Closer below 1, further above. The point stays where it is in the picture.
Camera zoomed_at(const Camera& camera, Vec3f point, float factor);
// The same picture, with the target as deep in it as the point.
Camera focused_on(const Camera& camera, Vec3f point);
// To the right, ahead and up.
Camera flown(const Camera& camera, Vec3f step);

std::optional<Camera> camera_from(const Dict& attributes);  // empty for an unused slot
Dict with_camera(const Dict& attributes, const Camera& camera);

}  // namespace vxl
