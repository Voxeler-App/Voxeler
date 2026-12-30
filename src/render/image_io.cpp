#include "image_io.hpp"

#include <memory>

#include <stb_image.h>
#include <stb_image_write.h>

#include "core/errors.hpp"
#include "core/paths.hpp"
#include "core/vox_io.hpp"

namespace vxl {

std::vector<std::byte> png_bytes(int width, int height, std::span<const std::byte> rgba) {
    if (width < 1 || height < 1 || rgba.size() != static_cast<size_t>(width) * static_cast<size_t>(height) * 4) throw InvalidArgument("image size does not match its pixels");
    std::vector<std::byte> out;
    const auto append = [](void* context, void* data, int size) {
        auto& bytes = *static_cast<std::vector<std::byte>*>(context);
        const auto* first = static_cast<const std::byte*>(data);
        bytes.insert(bytes.end(), first, first + size);
    };
    if (!stbi_write_png_to_func(append, &out, width, height, 4, rgba.data(), width * 4)) throw FileError("cannot encode PNG");
    return out;
}

SkyImage read_hdr(const std::filesystem::path& path) {
    const std::vector<std::byte> file = read_file(path);
    SkyImage image;
    int channels = 0;
    const std::unique_ptr<float, void (*)(void*)> pixels(
        stbi_loadf_from_memory(reinterpret_cast<const stbi_uc*>(file.data()), static_cast<int>(file.size()), &image.width, &image.height, &channels, 3), stbi_image_free);
    if (!pixels) throw ImportError("cannot read " + to_utf8(path) + ": " + stbi_failure_reason());
    image.rgb.assign(pixels.get(), pixels.get() + static_cast<size_t>(image.width) * static_cast<size_t>(image.height) * 3);
    return image;
}

}  // namespace vxl
