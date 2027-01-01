#pragma once

#include <optional>
#include <span>
#include <vector>

#include "core/scene.hpp"
#include "render/camera.hpp"

namespace vxl::mcp {

// What a picture is about.
struct Subject {
    const Document* doc;              // has to stay
    std::vector<Instance> instances;  // those with voxels, maybe none, each once
    Box box;                          // around the voxels, not around the room they have
};
// All that is visible without an object. The instances can be those of several frames.
Subject subject_of(const Document& doc, std::span<const Instance> instances, std::optional<int> object);

// Around all of them, but for those without voxels.
Box box_around(std::span<const Subject> subjects);

// Looks the same way, from as close as all voxels of each subject fit in the picture. With more views they also fit when the camera is `turned_to`
// face the middle of the box around them from that many sides, evenly all around.
Camera close_to(std::span<const Subject> subjects, const Camera& camera, float aspect, int views = 1);

}  // namespace vxl::mcp
