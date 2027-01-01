#define NOMINMAX
#include <windows.h>

#define GLFW_INCLUDE_NONE
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>

#include <chrono>
#include <string>
#include <thread>

#include "core/errors.hpp"
#include "core/paths.hpp"
#include "desktop.hpp"
#include "platform/program.hpp"
#include "render/renderer.hpp"

namespace vxl::platform {
namespace {

// The first time, a driver may take long to compile the shaders.
constexpr std::chrono::seconds kLongestTry{15};

// Why Vulkan cannot be used, or nothing when it can. Even asking whether there is a driver loads it, so that is left to the other process.
std::optional<std::string> problem_with_vulkan() {
    std::wstring file(32768, L'\0');
    file.resize(GetModuleFileNameW(nullptr, file.data(), static_cast<DWORD>(file.size())));
    const auto attempt = start_program({to_utf8(file), std::string(kTryVulkan)}, {}, {});
    const auto end = std::chrono::steady_clock::now() + kLongestTry;
    while (!attempt->exit_code() && std::chrono::steady_clock::now() < end) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    const std::optional<int> code = attempt->exit_code();
    if (code == 0) return std::nullopt;
    if (!code) return "the graphics driver does not answer";
    // After a crash, Windows chooses the code, and nothing was said.
    const std::string reason = attempt->take_output();
    return *code == 1 && !reason.empty() ? reason : "the graphics driver crashed";
}

}  // namespace

WindowDevice create_window_device(GLFWwindow* window) {
    const std::optional<std::string> problem = problem_with_vulkan();
    if (!problem) return {create_vulkan_window_device(window), {}};
    return {gpu::create_direct3d_device({glfwGetWin32Window(window)}),
            "Vulkan does not work on this computer: " + *problem + ". Voxeler uses Direct3D instead.\n\n"
            "Please update your graphics driver. It is on the website of NVIDIA, AMD or Intel, or of the maker of your computer."};
}

void try_vulkan() {
    // Without the message of Windows about a program that stopped working.
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    GLFWwindow* window = glfwCreateWindow(320, 240, "Voxeler", nullptr, nullptr);
    if (!window) throw GpuError("cannot create a window");
    Vec3i size{0, 0, 1};
    glfwGetFramebufferSize(window, &size.x, &size.y);
    const std::unique_ptr<gpu::Device> device = create_vulkan_window_device(window);
    Renderer renderer(*device, device->backbuffer_format());
    for (int i = 0; i < 3; ++i) {
        const gpu::TexturePtr target = device->acquire_backbuffer(size);
        if (!target) throw GpuError("Vulkan has no image for the window");
        renderer.draw_edit_view(target, {}, {{{}, {8, 8, 8}}, {}}, {});
        device->present();
    }
    Picture picture = renderer.create_picture(size.x, size.y);
    renderer.add_sample(picture, {}, {});
    renderer.read_mean_light(picture);
}

}  // namespace vxl::platform
