#include "gpu.hpp"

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
        if (b.texels.size() != static_cast<size_t>(volume(b.size)) * bytes_per_texel(desc.format)) throw GpuError("upload size does not match the texture region");
        total += b.texels.size();
    }
    return total;
}

void Device::upload_all(const TexturePtr& texture, std::span<const std::byte> texels) { upload(texture, std::array{TexelBlock{{}, texture->desc().size, texels}}); }

std::unique_ptr<Device> create_offscreen_device() {
#ifdef VOXELER_METAL
    return create_metal_device({});
#else
    return create_vulkan_device({});
#endif
}

}  // namespace vxl::gpu
