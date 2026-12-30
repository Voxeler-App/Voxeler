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
    view.layer = layer;
    view.wantsLayer = YES;
    int width = 0, height = 0;
    glfwGetFramebufferSize(window, &width, &height);
    resize_surface(window, width, height);
    return gpu::create_metal_device({(__bridge void*)layer});
}

void resize_surface(GLFWwindow* window, int width, int height) {
    NSWindow* native = glfwGetCocoaWindow(window);
    CAMetalLayer* layer = static_cast<CAMetalLayer*>(native.contentView.layer);
    layer.contentsScale = native.backingScaleFactor;
    const CGSize size = CGSizeMake(width, height);
    if (!CGSizeEqualToSize(layer.drawableSize, size)) layer.drawableSize = size;
}

}  // namespace vxl::platform
