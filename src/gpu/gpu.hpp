#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

#include "core/vec.hpp"

// Fullscreen passes, one UI pass, uploads and readback. Work is recorded in order and sent by submit().
namespace vxl::gpu {

enum class Format { R32Uint, RG8Uint, RGBA8, BGRA8, RGBA16F, RGBA32F };
size_t bytes_per_texel(Format f);

struct TextureDesc {
    Vec3i size{1, 1, 1};
    Format format = Format::RGBA8;
    bool volume = false;
    bool target = false;  // can be drawn to and read back
};
class Texture {
public:
    explicit Texture(const TextureDesc& desc) : desc_(desc) {}
    virtual ~Texture() = default;
    Texture(const Texture&) = delete;
    Texture& operator=(const Texture&) = delete;
    const TextureDesc& desc() const { return desc_; }

private:
    TextureDesc desc_;
};
using TexturePtr = std::shared_ptr<Texture>;

struct ShaderCode {
    std::span<const uint32_t> spirv;
    std::string_view msl;
};
struct PipelineDesc {
    ShaderCode vertex;
    ShaderCode fragment;
    std::vector<Format> targets;
    int texture_count = 0;
};
class Pipeline {
public:
    Pipeline() = default;
    virtual ~Pipeline() = default;
    Pipeline(const Pipeline&) = delete;
    Pipeline& operator=(const Pipeline&) = delete;
};
using PipelinePtr = std::shared_ptr<Pipeline>;

struct UiVertex {
    float x, y, u, v;
    uint32_t color;
};
struct UiCommand {
    TexturePtr texture;
    int clip_x = 0, clip_y = 0, clip_w = 0, clip_h = 0;
    uint32_t first_index = 0, index_count = 0;
    int32_t vertex_offset = 0;
};
struct UiDraw {
    std::vector<UiVertex> vertices;
    std::vector<uint16_t> indices;
    std::vector<UiCommand> commands;
    float width = 1.0f, height = 1.0f;  // logical size the vertex positions span
};

class Device {
public:
    Device() = default;
    virtual ~Device() = default;
    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;

    virtual TexturePtr create_texture(const TextureDesc& desc) = 0;
    // Samples nearest and does not blend.
    virtual PipelinePtr create_fullscreen_pipeline(const PipelineDesc& desc) = 0;
    // Samples linearly, blends over the target, reads UiVertex input.
    virtual PipelinePtr create_ui_pipeline(const PipelineDesc& desc) = 0;

    // Replaces the whole texture.
    virtual void upload(const TexturePtr& texture, std::span<const std::byte> texels) = 0;
    virtual void upload_region(const TexturePtr& texture, Vec3i origin, Vec3i size, std::span<const std::byte> texels) = 0;
    virtual void draw_fullscreen(std::span<const TexturePtr> targets, const Pipeline& pipeline,
                                 std::span<const TexturePtr> inputs, std::span<const std::byte> uniforms) = 0;
    virtual void draw_ui(const TexturePtr& target, const Pipeline& pipeline, const UiDraw& draw) = 0;
    virtual void submit() = 0;
    // Submits pending work and waits.
    virtual std::vector<std::byte> read_back(const TexturePtr& texture) = 0;

    // Null when there is nothing to draw to, for example a minimized window.
    virtual TexturePtr acquire_backbuffer() = 0;
    virtual Format backbuffer_format() const = 0;
    virtual void present() = 0;
};

// Opaque handles, so windowing code and gpu code never see each other's types.
struct MetalSurface {
    void* layer = nullptr;  // CAMetalLayer*, null for offscreen use
};
struct VulkanSurface {
    std::vector<const char*> instance_extensions;
    std::function<uint64_t(void* instance)> create;  // VkInstance to VkSurfaceKHR, empty for offscreen use
    std::function<Vec3i()> framebuffer_size;
};
std::unique_ptr<Device> create_metal_device(const MetalSurface& surface);
std::unique_ptr<Device> create_vulkan_device(const VulkanSurface& surface);
std::unique_ptr<Device> create_offscreen_device();

template <typename T>
std::span<const std::byte> bytes_of(const T& value) {
    return std::as_bytes(std::span<const T, 1>(&value, 1));
}

}  // namespace vxl::gpu
