#pragma once

#include <cstddef>
#include <span>
#include <vector>

#include "colors.hpp"

namespace vxl {

// Makes an animated GIF that plays over and over, picture by picture. What each call returns belongs behind the bytes before.
class GifEncoder {
public:
    // Where a see-through one is less than half opaque, nothing is drawn.
    GifEncoder(int width, int height, int pictures_per_second, bool see_through);

    std::vector<std::byte> begin() const;
    // Up to 255 colors stay exact. More are mixed from 255, in a pattern that stands still.
    std::vector<std::byte> add(std::span<const Rgba> pixels);
    static std::vector<std::byte> end() { return {std::byte{0x3b}}; }

private:
    int width_, height_, rate_;
    bool see_through_;
    int count_ = 0;
    std::vector<Rgba> shown_;  // each pixel as it was when it was last drawn
};

}  // namespace vxl
