#pragma once

#include <memory>

#include "gpu/gpu.hpp"
#include "platform/platform.hpp"

struct GLFWwindow;

namespace vxl::platform {

std::unique_ptr<gpu::Device> create_window_device(GLFWwindow* window);

std::optional<std::filesystem::path> show_open_dialog(const FileType& type);
std::optional<std::filesystem::path> show_save_dialog(const FileType& type, const std::string& suggested_name);

// The folder this user's programs keep their settings in.
std::filesystem::path settings_folder();
// Where a release has the Python of the other renderers.
std::filesystem::path bundled_python();

}  // namespace vxl::platform
