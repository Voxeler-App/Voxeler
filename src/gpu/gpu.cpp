#include "gpu.hpp"

#include <algorithm>
#include <string>

#include "core/errors.hpp"

namespace vxl::gpu {

size_t bytes_per_texel(Format f) {
    switch (f) {
        case Format::RG8Uint: return 2;
        case Format::R32Uint:
        case Format::RGBA8:
        case Format::BGRA8: return 4;
        case Format::RGBA32F: return 16;
    }
    throw InvalidArgument("unknown texture format");
}

size_t upload_size(const TextureDesc& desc, std::span<const TexelBlock> blocks) {
    size_t total = 0;
    for (const TexelBlock& b : blocks) {
        if (b.texels.size() != texture_bytes({b.size, desc.format})) throw GpuError("upload size does not match the texture region");
        total += b.texels.size();
    }
    return total;
}

size_t texture_bytes(const TextureDesc& desc) { return static_cast<size_t>(volume(desc.size)) * bytes_per_texel(desc.format); }

void require_fitting(const TextureDesc& desc, int longest_flat, int longest_volume) {
    const Vec3i s = desc.size;
    const int longest = desc.volume ? longest_volume : longest_flat;
    if (std::min({s.x, s.y, s.z}) < 1 || std::max({s.x, s.y, s.z}) > longest)
        throw GpuError("the graphics chip takes no texture of " + std::to_string(s.x) + "x" + std::to_string(s.y) + "x" + std::to_string(s.z) + ", at most " + std::to_string(longest) + " per side");
}

void Device::upload_all(const TexturePtr& texture, std::span<const std::byte> texels) { upload(texture, std::array{TexelBlock{{}, texture->desc().size, texels}}); }

std::unique_ptr<Device> create_offscreen_device() {
#if defined(VOXELER_METAL)
    return create_metal_device({});
#elif defined(_WIN32)
    return create_direct3d_device({});
#else
    return create_vulkan_device({});
#endif
}

}  // namespace vxl::gpu
