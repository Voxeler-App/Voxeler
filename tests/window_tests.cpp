// Runs the Vulkan window path on a surface that needs no display.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <volk.h>

#include "core/errors.hpp"
#include "generated/shaders.hpp"
#include "gpu/gpu.hpp"

using namespace vxl;

namespace {

gpu::VulkanSurface headless_surface() {
    gpu::VulkanSurface surface;
    surface.instance_extensions = {VK_KHR_SURFACE_EXTENSION_NAME, VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME};
    surface.create = [](void* instance) {
        const VkHeadlessSurfaceCreateInfoEXT info{VK_STRUCTURE_TYPE_HEADLESS_SURFACE_CREATE_INFO_EXT, nullptr, 0};
        VkSurfaceKHR handle = VK_NULL_HANDLE;
        if (vkCreateHeadlessSurfaceEXT(static_cast<VkInstance>(instance), &info, nullptr, &handle) != VK_SUCCESS) throw GpuError("cannot create a headless surface");
        return reinterpret_cast<uint64_t>(handle);
    };
    return surface;
}

}  // namespace

TEST_CASE("window frames survive read-backs, uploads, skipped frames and new sizes") {
    const auto device = gpu::create_vulkan_device(headless_surface());
    const auto ui = device->create_ui_pipeline({shaders::ui_vert, shaders::ui_frag, {device->backbuffer_format()}, 1});
    const auto picture = device->create_texture({{64, 64, 1}, gpu::Format::RGBA8, false, true});
    std::vector<std::byte> pixels(64 * 64 * 4, std::byte{200});
    gpu::UiDraw draw;
    draw.vertices = {{0.0f, 0.0f, 0.0f, 0.0f, 0xffffffffu}, {1.0f, 0.0f, 1.0f, 0.0f, 0xffffffffu}, {0.0f, 1.0f, 0.0f, 1.0f, 0xffffffffu}};
    draw.indices = {0, 1, 2};
    int shown = 0;
    for (int frame = 0; frame < 60; ++frame) {
        const Vec3i size = frame < 30 ? Vec3i{320, 240, 1} : Vec3i{500, 200, 1};
        const gpu::TexturePtr target = device->acquire_backbuffer(size);
        if (!target) continue;
        CHECK(target->desc().size == size);
        pixels.front() = static_cast<std::byte>(frame);
        device->upload_all(picture, pixels);
        if (frame % 7 == 3) CHECK(device->read_back(picture) == pixels);
        draw.commands = {{picture, 0, 0, size.x, size.y, 0, 3, 0}};
        device->draw_ui(target, *ui, draw);
        if (frame % 11 == 5) device->submit();
        device->present();
        ++shown;
    }
    CHECK(shown >= 58);
}
