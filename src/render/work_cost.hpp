#pragma once

#include <deque>

#include "gpu/gpu.hpp"

namespace vxl {

// Graphics chips work in tiles, and part of a row of tiles costs as much as all of it.
inline constexpr int kTileRows = 32;

// What one kind of GPU work takes per pixel, learned from the work itself.
class WorkCost {
public:
    explicit WorkCost(double seconds_per_pixel) : seconds_(seconds_per_pixel) {}
    void add(double pixels, gpu::WorkTime time);
    // Takes in what has finished since the last call.
    void update();
    double of(double pixels) const { return pixels * seconds_; }
    double pixels_in(double seconds) const { return seconds / seconds_; }

private:
    struct Work {
        double pixels = 0.0;
        gpu::WorkTime time;
    };
    std::deque<Work> running_;
    double seconds_;
};

}  // namespace vxl
