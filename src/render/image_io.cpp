#include "image_io.hpp"

#include <limits>
#include <memory>

#include <stb_image.h>
#include <stb_image_write.h>

#include "core/errors.hpp"
#include "core/paths.hpp"
#include "core/vox_io.hpp"

namespace vxl {

namespace {

constexpr int64_t kMaxPixels = 1 << 26;

struct Encoded {
    std::vector<std::byte> bytes;
    const stbi_uc* data() const { return reinterpret_cast<const stbi_uc*>(bytes.data()); }
    int size() const { return static_cast<int>(bytes.size()); }
};

void append(void* context, void* data, int size) {
    auto& bytes = *static_cast<std::vector<std::byte>*>(context);
    const auto* first = static_cast<const std::byte*>(data);
    bytes.insert(bytes.end(), first, first + size);
}

Encoded read_encoded(const std::filesystem::path& path) {
    Encoded file{read_file(path)};
    int width = 0, height = 0, channels = 0;
    const bool readable = file.bytes.size() <= static_cast<size_t>(std::numeric_limits<int>::max());
    if (!readable || (stbi_info_from_memory(file.data(), file.size(), &width, &height, &channels) && int64_t{width} * height > kMaxPixels)) throw ImportError(to_utf8(path) + " is too large");
    return file;
}

}  // namespace

std::vector<std::byte> hdr_bytes(const SkyImage& image) {
    std::vector<std::byte> out;
    if (!stbi_write_hdr_to_func(append, &out, image.width, image.height, 3, image.rgb.data())) throw FileError("cannot encode the sky image");
    return out;
}

std::vector<std::byte> png_bytes(int width, int height, std::span<const std::byte> rgba) {
    if (width < 1 || height < 1 || rgba.size() != static_cast<size_t>(width) * static_cast<size_t>(height) * 4) throw InvalidArgument("image size does not match its pixels");
    std::vector<std::byte> out;
    if (!stbi_write_png_to_func(append, &out, width, height, 4, rgba.data(), width * 4)) throw FileError("cannot encode PNG");
    return out;
}

void write_image(const std::filesystem::path& path, const Image& image) { write_file(path, png_bytes(image.width, image.height, std::as_bytes(std::span(image.pixels)))); }

Image read_image(const std::filesystem::path& path) {
    const Encoded file = read_encoded(path);
    Image image;
    int channels = 0;
    const std::unique_ptr<stbi_uc, void (*)(void*)> pixels(stbi_load_from_memory(file.data(), file.size(), &image.width, &image.height, &channels, 4), stbi_image_free);
    if (!pixels) throw ImportError("cannot read " + to_utf8(path) + ": " + stbi_failure_reason());
    const auto* first = reinterpret_cast<const Rgba*>(pixels.get());
    image.pixels.assign(first, first + static_cast<size_t>(image.width) * static_cast<size_t>(image.height));
    return image;
}

SkyImage read_hdr(const std::filesystem::path& path) {
    const Encoded file = read_encoded(path);
    SkyImage image;
    int channels = 0;
    const std::unique_ptr<float, void (*)(void*)> pixels(stbi_loadf_from_memory(file.data(), file.size(), &image.width, &image.height, &channels, 3), stbi_image_free);
    if (!pixels) throw ImportError("cannot read " + to_utf8(path) + ": " + stbi_failure_reason());
    image.rgb.assign(pixels.get(), pixels.get() + static_cast<size_t>(image.width) * static_cast<size_t>(image.height) * 3);
    return image;
}

}  // namespace vxl
