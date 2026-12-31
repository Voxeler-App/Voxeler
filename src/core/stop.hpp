#pragma once

#include <atomic>

#include "errors.hpp"

namespace vxl {

// Set by another thread when nobody waits for the result anymore.
using StopFlag = std::atomic<bool>;

// Not within parallel_for, whose work returns early instead.
inline void go_on_unless(const StopFlag& stop) {
    if (stop) throw Stopped("stopped");
}

}  // namespace vxl
