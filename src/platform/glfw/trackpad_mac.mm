#import <Cocoa/Cocoa.h>

#include "desktop.hpp"

namespace vxl::platform {

void watch_trackpad(std::function<void(float)> pinched) {
    [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskMagnify
                                          handler:^NSEvent*(NSEvent* event) {
                                              pinched(1.0f + static_cast<float>(event.magnification));
                                              return event;
                                          }];
}

Wheel::Source scroll_source() {
    NSEvent* event = NSApp.currentEvent;
    if (event.type != NSEventTypeScrollWheel) return Wheel::Source::Unknown;
    return event.hasPreciseScrollingDeltas ? Wheel::Source::Fingers : Wheel::Source::Wheel;
}

}  // namespace vxl::platform
