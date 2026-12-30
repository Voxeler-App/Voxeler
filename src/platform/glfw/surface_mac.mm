#define GLFW_INCLUDE_NONE
#define GLFW_EXPOSE_NATIVE_COCOA
#import <Cocoa/Cocoa.h>
#import <QuartzCore/CAMetalLayer.h>

#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>

#include "desktop.hpp"

namespace vxl::platform {

std::unique_ptr<gpu::Device> create_window_device(GLFWwindow* window) {
    NSWindow* native = glfwGetCocoaWindow(window);
    NSView* view = native.contentView;
    CAMetalLayer* layer = [CAMetalLayer layer];
    layer.contentsScale = native.backingScaleFactor;
    view.layer = layer;
    view.wantsLayer = YES;
    return gpu::create_metal_device({(__bridge void*)layer});
}

}  // namespace vxl::platform
