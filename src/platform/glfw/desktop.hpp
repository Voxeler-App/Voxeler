#pragma once

#include <functional>
#include <memory>

#include "gpu/gpu.hpp"
#include "platform/platform.hpp"

struct GLFWwindow;

namespace vxl::platform {

std::unique_ptr<gpu::Device> create_window_device(GLFWwindow* window);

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

}  // namespace vxl::platform
