#include "camera.hpp"

#include <numbers>

namespace vxl {

CameraFrame camera_frame(const Camera& c, float aspect) {
    const float half = std::tan(c.field_of_view * std::numbers::pi_v<float> / 360.0f);
    const Vec3f forward{-std::cos(c.pitch) * std::cos(c.yaw), -std::cos(c.pitch) * std::sin(c.yaw), -std::sin(c.pitch)};
    const Vec3f right{-std::sin(c.yaw), std::cos(c.yaw), 0.0f};
    const Vec3f up = cross(right, forward);
    const float extent = c.orthographic ? half * c.distance : half;
    // An orthographic eye sits far back so it never starts inside the scene.
    const float back = c.orthographic ? c.distance + 4096.0f : c.distance;
    return {c.target - forward * back, right * (extent * aspect), up * extent, forward, c.orthographic};
}

Ray camera_ray(const CameraFrame& f, float x, float y) {
    const Vec3f offset = f.right * x + f.up * y;
    return f.orthographic ? Ray{f.eye + offset, f.forward} : Ray{f.eye, normalize(f.forward + offset)};
}

ScreenPoint project(const CameraFrame& f, Vec3f point) {
    const Vec3f d = point - f.eye;
    const float depth = dot(d, f.forward);
    const float scale = f.orthographic ? 1.0f : depth;
    if (depth <= 1e-4f) return {};
    return {dot(d, f.right) / (dot(f.right, f.right) * scale), dot(d, f.up) / (dot(f.up, f.up) * scale), true};
}

Camera framed(const Camera& c, Vec3f low, Vec3f high) {
    Camera out = c;
    out.target = (low + high) * 0.5f;
    out.distance = std::max(length(high - low) * 0.5f / std::sin(c.field_of_view * std::numbers::pi_v<float> / 360.0f), 4.0f);
    return out;
}

}  // namespace vxl
