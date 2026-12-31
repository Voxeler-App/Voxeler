#include "desktop.hpp"

namespace vxl::platform {

// Windows turns pinching into a wheel with Ctrl. Linux says nothing.
void watch_trackpad(std::function<void(float)>) {}

Wheel::Source scroll_source() { return Wheel::Source::Unknown; }

}  // namespace vxl::platform
