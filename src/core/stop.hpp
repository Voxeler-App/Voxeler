#pragma once

#include <atomic>

#include "errors.hpp"

namespace vxl {

// Set by another thread when nobody waits for the result anymore.
using StopFlag = std::atomic<bool>;

inline void go_on_unless(const StopFlag& stop) {
    if (stop) throw Stopped("stopped");
}

}  // namespace vxl
