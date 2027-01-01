#include <vulkan/vulkan.h>
// Keep before GLFW, which adds its surface functions when it sees Vulkan types.
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include "core/errors.hpp"
#include "desktop.hpp"

namespace vxl::platform {

std::unique_ptr<gpu::Device> create_vulkan_window_device(GLFWwindow* window) {
    if (!glfwVulkanSupported()) throw GpuError("no Vulkan driver found");
    uint32_t count = 0;
    const char** names = glfwGetRequiredInstanceExtensions(&count);
    if (!names) throw GpuError("Vulkan cannot draw to windows on this system");
    gpu::VulkanSurface surface;
    surface.instance_extensions.assign(names, names + count);
    surface.create = [window](void* instance) {
        VkSurfaceKHR handle = VK_NULL_HANDLE;
        if (glfwCreateWindowSurface(static_cast<VkInstance>(instance), window, nullptr, &handle) != VK_SUCCESS) throw GpuError("cannot create a window surface");
        return reinterpret_cast<uint64_t>(handle);
    };
    return gpu::create_vulkan_device(surface);
}

#ifndef _WIN32
WindowDevice create_window_device(GLFWwindow* window) { return {create_vulkan_window_device(window), {}}; }
#endif

}  // namespace vxl::platform
