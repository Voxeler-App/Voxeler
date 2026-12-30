#pragma once

#include <filesystem>
#include <span>

#include "core/colors.hpp"
#include "renderer.hpp"

namespace vxl {

std::vector<std::byte> png_bytes(int width, int height, std::span<const std::byte> rgba);
Image read_png(const std::filesystem::path& path);
SkyImage read_hdr(const std::filesystem::path& path);

}  // namespace vxl
