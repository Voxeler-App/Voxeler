#pragma once

#include <filesystem>
#include <span>
#include <string>

#include "atmosphere.hpp"
#include "core/colors.hpp"

namespace vxl {

std::vector<std::byte> png_bytes(int width, int height, std::span<const std::byte> rgba);
// As PNG.
void write_image(const std::filesystem::path& path, const Image& image);
// Its name in a folder of pictures that follow each other.
std::string numbered_png(size_t i);
// PNG or JPEG.
Image read_image(const std::filesystem::path& path);
SkyImage read_hdr(const std::filesystem::path& path);
std::vector<std::byte> hdr_bytes(const SkyImage& image);

}  // namespace vxl
