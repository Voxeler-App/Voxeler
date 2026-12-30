#pragma once

#include "core/raycast.hpp"

namespace vxl {

// Orbits a target. Z is up.
struct Camera {
    Vec3f target{};
    float yaw = -0.9f;
    float pitch = 0.45f;
    float distance = 60.0f;
    float field_of_view = 45.0f;  // vertical, degrees
    bool orthographic = false;

    friend bool operator==(const Camera&, const Camera&) = default;
};

struct CameraFrame {
    Vec3f eye, right, up, forward;  // right and up reach the image edge
    bool orthographic = false;
};

CameraFrame camera_frame(const Camera& camera, float aspect);
// Screen position in -1..1, y up.
Ray camera_ray(const CameraFrame& frame, float x, float y);
struct ScreenPoint {
    float x = 0.0f, y = 0.0f;
    bool in_front = false;
};
ScreenPoint project(const CameraFrame& frame, Vec3f point);
Camera framed(const Camera& camera, Vec3f low, Vec3f high);

}  // namespace vxl
