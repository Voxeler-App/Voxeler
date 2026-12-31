#pragma once

#include "game_export.hpp"

namespace vxl {

struct PreviewView {
    float turn = 0.6f, tilt = 0.45f;  // radians
    float zoom = 1.0f;
    size_t level = 0;
    int frame = 0;
    bool wires = false;  // show the triangles
    friend bool operator==(const PreviewView&, const PreviewView&) = default;
};
// Draws the model as an engine would, on the processor. Transparent where nothing is.
Image preview_of(const GameModel& model, const Image& texture, const PreviewView& view, int width, int height);

}  // namespace vxl
