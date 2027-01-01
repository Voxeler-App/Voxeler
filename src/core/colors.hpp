#pragma once

#include <span>
#include <string>
#include <vector>

#include "format/document.hpp"

namespace vxl {

struct Image {
    int width = 0, height = 0;
    std::vector<Rgba> pixels;  // top row first
    Rgba at(int x, int y) const { return pixels[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)]; }
};

uint8_t channel_of(double v);  // rounds to 0..255, and 0 for what is no number
uint8_t nearest_color(const Palette& palette, Rgba color);

struct Quantized {
    Palette palette{};
    std::vector<uint8_t> indices;  // one per input, 1..255
};
// Exact for up to 255 different colors, median cut above that. Entries it does not need keep their old color.
Quantized quantize(std::span<const Rgba> colors, const Palette& old);

// Palette files. Pixel or line i becomes color i + 1. Entries beyond the file keep their old value.
Palette palette_from_pixels(const Palette& old, std::span<const Rgba> pixels);
Palette palette_from_text(const Palette& old, const std::string& text);  // GIMP .gpl, JASC .pal or hex lines
std::string gpl_text(const Palette& palette);
Image palette_image(const Palette& palette);  // 256x1

// So many times smaller. What is transparent does not color the rest.
Image shrunk(const Image& from, int by);

// Blends between two entries, over the ones in between.
Palette with_ramp(const Palette& palette, uint8_t from, uint8_t to);
// Exchanges two entries everywhere, so the scene looks the same.
Document with_swapped_colors(const Document& doc, uint8_t a, uint8_t b);
std::array<bool, 256> used_colors(const Document& doc);

}  // namespace vxl
