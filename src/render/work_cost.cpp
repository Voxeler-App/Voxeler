#include "work_cost.hpp"

#include <utility>

namespace vxl {
namespace {

constexpr size_t kMostRunning = 8;

}  // namespace

void WorkCost::add(double pixels, gpu::WorkTime time) {
    running_.push_back({pixels, std::move(time)});
    if (running_.size() > kMostRunning) running_.pop_front();
}

void WorkCost::update() {
    while (!running_.empty() && *running_.front().time > 0.0) {
        const double measured = *running_.front().time / running_.front().pixels;
        // A frame that comes late is worse than one with fewer pixels.
        seconds_ += (measured > seconds_ ? 0.6 : 0.15) * (measured - seconds_);
        running_.pop_front();
    }
}

}  // namespace vxl
