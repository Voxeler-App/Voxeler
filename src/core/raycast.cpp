#include "raycast.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace vxl {
namespace {

struct Span {
    float enter = 0.0f, exit = std::numeric_limits<float>::infinity();
    int enter_axis = -1, exit_axis = -1;
};

std::optional<Span> clip_to_box(Vec3i size, const Ray& ray) {
    Span s;
    for (int a = 0; a < 3; ++a) {
        const float o = ray.origin[a], d = ray.direction[a], hi = static_cast<float>(size[a]);
        if (d == 0.0f) {
            if (o < 0.0f || o >= hi) return std::nullopt;
            continue;
        }
        const float t0 = (d > 0.0f ? -o : hi - o) / d, t1 = (d > 0.0f ? hi - o : -o) / d;
        if (t0 > s.enter) s.enter = t0, s.enter_axis = a;
        if (t1 < s.exit) s.exit = t1, s.exit_axis = a;
    }
    if (s.exit_axis < 0 || s.enter >= s.exit) return std::nullopt;
    return s;
}

int step_of(float d) { return d > 0.0f ? 1 : (d < 0.0f ? -1 : 0); }

Vec3i cell_at(Vec3i size, const Ray& ray, float t) {
    return floor_to_int(min(max(Vec3f{}, ray.origin + ray.direction * t), to_float(size - Vec3i{1, 1, 1})));
}

}  // namespace

std::optional<VoxelHit> raycast(const VoxelModel& model, const Ray& ray) {
    const auto span = clip_to_box(model.size(), ray);
    if (!span) return std::nullopt;
    Vec3i cell = cell_at(model.size(), ray, span->enter);
    Vec3i normal{};
    if (span->enter_axis >= 0) normal[span->enter_axis] = -step_of(ray.direction[span->enter_axis]);
    else if (model.at(cell) != 0) return std::nullopt;
    float t = span->enter;
    while (model.contains(cell)) {
        if (model.at(cell) != 0) return VoxelHit{cell, normal, t};
        int axis = 0;
        float nearest = std::numeric_limits<float>::infinity();
        for (int a = 0; a < 3; ++a) {
            const int s = step_of(ray.direction[a]);
            if (s == 0) continue;
            const float crossing = (static_cast<float>(cell[a] + (s > 0 ? 1 : 0)) - ray.origin[a]) / ray.direction[a];
            if (crossing < nearest) nearest = crossing, axis = a;
        }
        const int s = step_of(ray.direction[axis]);
        if (s == 0) return std::nullopt;
        cell[axis] += s;
        normal = unit_axis(axis) * -s;
        t = nearest;
    }
    return std::nullopt;
}

std::optional<VoxelHit> raycast_far_wall(Vec3i size, const Ray& ray) {
    const auto span = clip_to_box(size, ray);
    if (!span) return std::nullopt;
    const int axis = span->exit_axis;
    const int s = step_of(ray.direction[axis]);
    Vec3i cell = cell_at(size, ray, span->exit);
    cell[axis] = s > 0 ? size[axis] - 1 : 0;
    return VoxelHit{cell, unit_axis(axis) * -s, span->exit};
}

Vec3i nearest_on_far_wall(Vec3i size, const Ray& ray) {
    float exit = std::numeric_limits<float>::infinity();
    for (int a = 0; a < 3; ++a) {
        if (ray.direction[a] == 0.0f) continue;
        const float t = ((ray.direction[a] > 0.0f ? static_cast<float>(size[a]) : 0.0f) - ray.origin[a]) / ray.direction[a];
        if (t > 0.0f) exit = std::min(exit, t);
    }
    return cell_at(size, ray, std::isfinite(exit) ? exit : 0.0f);
}

float distance_along_axis(Vec3f anchor, Vec3f axis, const Ray& ray) {
    const Vec3f w = anchor - ray.origin;
    const float b = dot(axis, ray.direction), d = dot(axis, w), e = dot(ray.direction, w);
    const float denominator = 1.0f - b * b;
    return denominator < 1e-4f ? 0.0f : (b * e - d) / denominator;
}

}  // namespace vxl
