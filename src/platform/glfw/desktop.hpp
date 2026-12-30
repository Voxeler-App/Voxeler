#pragma once

#include <memory>

#include "gpu/gpu.hpp"
#include "platform/platform.hpp"

struct GLFWwindow;

namespace vxl::platform {

std::unique_ptr<gpu::Device> create_window_device(GLFWwindow* window);
void resize_surface(GLFWwindow* window, int width, int height);

std::optional<std::filesystem::path> show_open_dialog(const FileType& type);
std::optional<std::filesystem::path> show_save_dialog(const FileType& type, const std::string& suggested_name);

// The folder this user's programs keep their settings in.
std::filesystem::path settings_folder();

}  // namespace vxl::platform
