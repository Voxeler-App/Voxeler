#include "framing.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <set>
#include <tuple>

#include "core/edit_ops.hpp"
#include "core/errors.hpp"
#include "format/scene_io.hpp"

namespace vxl::mcp {
namespace {

constexpr float kFilled = 0.9f;  // of the picture, along the side where it is tight

struct Cells {
    const Instance* instance;
    Vec3i model_size;
    PlacedBlock block;
};

std::vector<Cells> cells_of(std::span<const Subject> subjects) {
    std::vector<Cells> out;
    for (const Subject& s : subjects)
        for (const Instance& i : s.instances) {
            const VoxelModel& m = model_at(*s.doc, i.model);
            for (const PlacedBlock& b : blocks_of(m)) out.push_back({&i, m.size(), b});
        }
    return out;
}

// How far along the direction a box begins, seen from the pivot.
float start_of(const Box& box, Vec3f pivot, Vec3f direction) {
    const auto along = [](float low, float high, float from, float d) { return d * ((d > 0.0f ? low : high) - from); };
    const Vec3f low = to_float(box.lo), high = to_float(box.hi);
    return along(low.x, high.x, pivot.x, direction.x) + along(low.y, high.y, pivot.y, direction.y) + along(low.z, high.z, pivot.z, direction.z);
}

// The same for all voxels. Only looks into the blocks that could hold the first one.
float start_of(std::span<const Cells> all, Vec3f pivot, Vec3f direction) {
    struct Candidate {
        float start;
        const Cells* cells;
    };
    const auto later = [](const Candidate& a, const Candidate& b) { return a.start > b.start; };
    std::vector<Candidate> open;
    open.reserve(all.size());
    for (const Cells& c : all) open.push_back({start_of(world_box(*c.instance, c.model_size, block_box(c.block.at)), pivot, direction), &c});
    std::make_heap(open.begin(), open.end(), later);
    float best = std::numeric_limits<float>::infinity();
    while (!open.empty() && open.front().start < best) {
        const Cells& c = *open.front().cells;
        for_each_cell({1, kBlockSize, kBlockSize}, [&](Vec3i q) {
            for_each_in_row(c.block.cells->data() + cell_in_block(q), [&](int x, uint8_t) {
                const Vec3i cell = world_cell(*c.instance, c.model_size, c.block.at * kBlockSize + Vec3i{x, q.y, q.z});
                best = std::min(best, start_of(box_between(cell, cell), pivot, direction));
            });
        });
        std::pop_heap(open.begin(), open.end(), later);
        open.pop_back();
    }
    return best;
}

}  // namespace

Subject subject_of(const Document& doc, std::span<const Instance> instances, std::optional<int> object) {
    const std::vector<int> wanted = object ? leaf_nodes(doc, *object) : std::vector<int>{};
    Subject out{&doc, {}, {}};
    std::set<std::tuple<int, uint8_t, int, int, int>> known;
    for (const Instance& i : instances) {
        if (!i.visible || (object && std::find(wanted.begin(), wanted.end(), i.node) == wanted.end())) continue;
        const Vec3i at = i.transform.translation;
        if (!known.emplace(i.model, encode_rotation(i.transform.rotation), at.x, at.y, at.z).second) continue;
        const VoxelModel& m = model_at(doc, i.model);
        const auto content = content_bounds(m);
        if (!content) continue;
        const Box box = world_box(i, m.size(), *content);
        out.box = out.instances.empty() ? box : joined(out.box, box);
        out.instances.push_back(i);
    }
    if (object && out.instances.empty()) throw InvalidArgument("the object is hidden or has no voxels");
    if (out.instances.empty()) out.box = {{-8, -8, 0}, {8, 8, 16}};
    return out;
}

Box box_around(std::span<const Subject> subjects) {
    std::optional<Box> out;
    for (const Subject& s : subjects)
        if (!s.instances.empty()) out = out ? joined(*out, s.box) : s.box;
    return out.value_or(subjects.front().box);
}

// Each edge of the picture is a plane through the eye, and the first voxel along its normal must not be behind it.
Camera close_to(std::span<const Subject> subjects, const Camera& camera, float aspect, int views) {
    const std::vector<Cells> cells = cells_of(subjects);
    const Box box = box_around(subjects);
    if (cells.empty()) return framed(camera, to_float(box.lo), to_float(box.hi));
    constexpr int kEnough = 36;  // Between them a voxel comes closer to the edge by less than half a percent.
    const int sides = std::min(views, kEnough);
    const Vec3f middle = (to_float(box.lo) + to_float(box.hi)) * 0.5f;
    const float high = std::tan(camera.field_of_view * std::numbers::pi_v<float> / 360.0f) * kFilled, wide = high * aspect;
    constexpr float kFar = std::numeric_limits<float>::infinity();
    float left = kFar, right = kFar, bottom = kFar, top = kFar;
    for (int i = 0; i < sides; ++i) {
        Camera view = camera;
        view.yaw += 2.0f * std::numbers::pi_v<float> * static_cast<float>(i) / static_cast<float>(sides);
        const CameraFrame f = camera_frame(view, 1.0f);
        const Vec3f across = normalize(f.right), up = normalize(f.up);
        left = std::min(left, start_of(cells, middle, f.forward * wide + across));
        right = std::min(right, start_of(cells, middle, f.forward * wide - across));
        bottom = std::min(bottom, start_of(cells, middle, f.forward * high + up));
        top = std::min(top, start_of(cells, middle, f.forward * high - up));
    }
    const float ahead = std::min((left + right) / (2.0f * wide), (bottom + top) / (2.0f * high));
    const CameraFrame f = camera_frame(camera, 1.0f);
    Camera out = camera;
    out.distance = -ahead;
    out.target = middle + normalize(f.right) * ((left - right) / 2.0f) + normalize(f.up) * ((bottom - top) / 2.0f);
    return out;
}

}  // namespace vxl::mcp
