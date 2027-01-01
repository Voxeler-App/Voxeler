#pragma once

#include <functional>
#include <memory>
#include <string_view>

#include "gpu/gpu.hpp"
#include "platform/platform.hpp"

struct GLFWwindow;

namespace vxl::platform {

struct WindowDevice {
    std::unique_ptr<gpu::Device> device;
    std::string warning;  // for the user, when it is not the one it should be
};
WindowDevice create_window_device(GLFWwindow* window);
#ifndef __APPLE__
std::unique_ptr<gpu::Device> create_vulkan_window_device(GLFWwindow* window);
#endif
#ifdef _WIN32
// Voxeler starts itself with this to find out whether Vulkan works, since some drivers crash instead of reporting an error.
inline constexpr std::string_view kTryVulkan = "--try-vulkan";
// Draws with all that Voxeler needs from Vulkan, in a window that is never shown. Throws when it cannot.
void try_vulkan();
#endif

// All that can be opened as this type.
inline std::vector<std::string> extensions_of(const FileType& type) {
    std::vector<std::string> all{type.extension};
    all.insert(all.end(), type.others.begin(), type.others.end());
    return all;
}
std::optional<std::filesystem::path> show_open_dialog(const FileType& type);
std::optional<std::filesystem::path> show_save_dialog(const FileType& type, const std::string& suggested_name);
std::optional<std::filesystem::path> show_folder_dialog();
void show_page(const std::string& address);
#ifdef _WIN32
// Programs with a window have nowhere else to say why they end.
void show_failure(const std::string& text);
// From now on, a message says so when the program crashes.
void report_crashes();
// What main() gets as UTF-8, where Windows gives it in the encoding of the system.
std::vector<std::string> command_line();
#endif

// Listens to what GLFW leaves out, for as long as the program runs. `pinched` gets how much two fingers moved apart.
void watch_trackpad(std::function<void(float)> pinched);
// Where the scrolling being handled comes from.
Wheel::Source scroll_source();

// The folder this user's programs keep their settings in.
std::filesystem::path settings_folder();
// The one this program is in.
std::filesystem::path program_folder();
// Where a release that includes the other renderers has them.
std::filesystem::path bundled_renderers();
// Windows only: what assistants start, which is not in the folder above when Voxeler is from the Microsoft Store.
std::filesystem::path assistant_server();

}  // namespace vxl::platform
