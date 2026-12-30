#include "gpu.hpp"

#include "core/errors.hpp"

namespace vxl::gpu {

size_t bytes_per_texel(Format f) {
    switch (f) {
        case Format::RG8Uint: return 2;
        case Format::R32Uint:
        case Format::RGBA8:
        case Format::BGRA8: return 4;
        case Format::RGBA16F: return 8;
        case Format::RGBA32F: return 16;
    }
    throw InvalidArgument("unknown texture format");
}

std::unique_ptr<Device> create_offscreen_device() {
#ifdef VOXELER_METAL
    return create_metal_device({});
#else
    return create_vulkan_device({});
#endif
}

}  // namespace vxl::gpu
