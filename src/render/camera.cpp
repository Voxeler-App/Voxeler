#include "camera.hpp"

#include <numbers>
#include <sstream>

#include "core/material.hpp"

namespace vxl {
namespace {

constexpr float kPi = std::numbers::pi_v<float>;
constexpr std::array<const char*, 4> kModes{"pers", "orth", "iso", "pano"};

}  // namespace

CameraFrame camera_frame(const Camera& c, float aspect, float reach) {
    const bool isometric = c.projection == Projection::Isometric, parallel = isometric || c.projection == Projection::Orthographic;
    const float pitch = isometric ? std::asin(1.0f / std::sqrt(3.0f)) : c.pitch;
    const float yaw = isometric ? (std::floor(c.yaw / (kPi / 2.0f)) + 0.5f) * kPi / 2.0f : c.yaw;
    const float half = std::tan(c.field_of_view * kPi / 360.0f);
    const Vec3f forward{-std::cos(pitch) * std::cos(yaw), -std::cos(pitch) * std::sin(yaw), -std::sin(pitch)};
    const Vec3f right{-std::sin(yaw), std::cos(yaw), 0.0f};
    const Vec3f up = cross(right, forward);
    const float extent = parallel ? half * c.distance : half;
    const float back = parallel ? c.distance + std::max(reach, 4096.0f) : c.distance;
    return {c.target - forward * back, right * (extent * aspect), up * extent, forward, back, parallel};
}

float reach_of(const Camera& c, Vec3f low, Vec3f high) { return length((low + high) * 0.5f - c.target) + length(high - low) * 0.5f; }

CameraFrame panorama_frame(const Camera& c) {
    Camera view = c;
    view.projection = Projection::Perspective;
    const Vec3f eye = camera_frame(view, 1.0f).eye;
    return {eye, {-std::sin(c.yaw), std::cos(c.yaw), 0.0f}, {0.0f, 0.0f, 1.0f}, {-std::cos(c.yaw), -std::sin(c.yaw), 0.0f}, c.distance, false};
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
    out.distance = std::max(length(high - low) * 0.5f / std::sin(c.field_of_view * kPi / 360.0f), 4.0f);
    return out;
}

Camera turned_to(const Camera& c, Vec3f pivot, float yaw, float pitch) {
    Camera out = c;
    out.yaw = yaw;
    out.pitch = std::clamp(pitch, -kSteepest, kSteepest);
    const CameraFrame before = camera_frame(c, 1.0f), after = camera_frame(out, 1.0f);
    const Vec3f offset = pivot - c.target;
    const auto along = [&](Vec3f axis) { return dot(offset, axis) / dot(axis, axis); };
    out.target = pivot - (after.right * along(before.right) + after.up * along(before.up) + after.forward * along(before.forward));
    return out;
}

Camera zoomed_at(const Camera& c, Vec3f point, float factor) {
    Camera out = c;
    out.distance = std::clamp(c.distance * factor, 1.0f, 8000.0f);
    out.target = point + (c.target - point) * (out.distance / c.distance);
    return out;
}

Camera focused_on(const Camera& c, Vec3f point) {
    const CameraFrame f = camera_frame(c, 1.0f);
    const float deeper = dot(point - c.target, f.forward);
    if (!f.orthographic && c.distance + deeper < 1.0f) return c;
    Camera out = c;
    out.target = c.target + f.forward * deeper;
    if (!f.orthographic) out.distance = c.distance + deeper;
    return out;
}

Camera flown(const Camera& c, Vec3f step) {
    const CameraFrame f = camera_frame(c, 1.0f);
    // Going deeper changes nothing in a parallel view, so there it goes over the ground.
    const Vec3f ahead = f.orthographic ? normalize(Vec3f{f.forward.x, f.forward.y, 0.0f}) : f.forward;
    Camera out = c;
    out.target = c.target + normalize(f.right) * step.x + ahead * step.y + Vec3f{0.0f, 0.0f, step.z};
    return out;
}

std::optional<Camera> camera_from(const Dict& d) {
    Camera c;
    c.distance = number_or(d, "_radius", 0.0f);
    if (c.distance <= 0.0f) return std::nullopt;
    const auto triple = [&](const char* key) {
        Vec3f v;
        const auto it = d.find(key);
        if (it == d.end()) return v;
        std::istringstream in(it->second);
        if (!(in >> v.x >> v.y >> v.z)) throw VoxFormatError(std::string("bad camera value for ") + key);
        return v;
    };
    c.target = triple("_focus");
    const Vec3f angle = triple("_angle") * (kPi / 180.0f);
    c.pitch = std::clamp(angle.x, -kSteepest, kSteepest);
    c.yaw = angle.y;
    c.field_of_view = std::clamp(number_or(d, "_fov", c.field_of_view), 1.0f, 170.0f);
    if (const auto it = d.find("_mode"); it != d.end())
        for (size_t i = 0; i < kModes.size(); ++i)
            if (it->second == kModes[i]) c.projection = static_cast<Projection>(i);
    return c;
}

Dict with_camera(const Dict& d, const Camera& c) {
    Dict out = d;
    const auto text = [](Vec3f v) { return number_text(v.x) + " " + number_text(v.y) + " " + number_text(v.z); };
    out["_mode"] = kModes[static_cast<size_t>(c.projection)];
    out["_focus"] = text(c.target);
    out["_angle"] = text(Vec3f{c.pitch, c.yaw, 0.0f} * (180.0f / kPi));
    out["_radius"] = number_text(c.distance);
    out["_fov"] = number_text(c.field_of_view);
    out["_frustum"] = number_text(std::tan(c.field_of_view * kPi / 360.0f));
    return out;
}

}  // namespace vxl
