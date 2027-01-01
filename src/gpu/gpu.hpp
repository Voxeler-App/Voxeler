#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "core/errors.hpp"
#include "format/vec.hpp"

// Fullscreen passes, one UI pass, uploads and readback. Work is recorded in order and sent by submit().
namespace vxl::gpu {

enum class Format { R32Uint, RG8Uint, RGBA8, BGRA8, RGBA32F };
size_t bytes_per_texel(Format f);

inline constexpr int kSubmissionsInFlight = 4;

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
    std::span<const uint32_t> dxbc;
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
    int clip_x = 0, clip_y = 0, clip_w = 0, clip_h = 0;  // inside the target, and not empty
    uint32_t first_index = 0, index_count = 0;
    int32_t vertex_offset = 0;
};
struct UiDraw {
    std::vector<UiVertex> vertices;
    std::vector<uint16_t> indices;
    std::vector<UiCommand> commands;
    float width = 1.0f, height = 1.0f;  // logical size the vertex positions span
    std::array<float, 4> background{};
};

struct TexelBlock {
    Vec3i origin, size;
    std::span<const std::byte> texels;
};
// Total bytes. Throws when a block does not match its texels.
size_t upload_size(const TextureDesc& desc, std::span<const TexelBlock> blocks);
size_t texture_bytes(const TextureDesc& desc);
// Throws when the texture is empty or longer on a side than the GPU can take.
void require_fitting(const TextureDesc& desc, int longest_flat, int longest_volume);
struct Rows {
    int first = 0, count = 0;
};

// Seconds the GPU worked on a submission. 0 until it has finished, when it failed, and where the GPU has no timer.
using WorkTime = std::shared_ptr<const std::atomic<double>>;

// A submission can fail after it was sent. The next work or read_back then throws a GpuError, once. After that
// the device works again, but every texture may hold anything until it is uploaded or drawn anew.
// Only a lost device throws from then on.
class Device {
public:
    Device() = default;
    virtual ~Device() = default;
    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;

    // Grows with every failure that was reported.
    int failures() const { return failures_; }

    virtual TexturePtr create_texture(const TextureDesc& desc) = 0;
    // Samples nearest and does not blend.
    virtual PipelinePtr create_fullscreen_pipeline(const PipelineDesc& desc) = 0;
    // Samples linearly, blends over the target, reads UiVertex input.
    virtual PipelinePtr create_ui_pipeline(const PipelineDesc& desc) = 0;

    virtual void upload(const TexturePtr& texture, std::span<const TexelBlock> blocks) = 0;
    void upload_all(const TexturePtr& texture, std::span<const std::byte> texels);
    // Given rows, the rest of the targets keeps its content.
    virtual void draw_fullscreen(std::span<const TexturePtr> targets, const Pipeline& pipeline, std::span<const TexturePtr> inputs,
                                 std::span<const std::byte> uniforms, std::optional<Rows> rows = std::nullopt) = 0;
    // Fills the target with the background first.
    virtual void draw_ui(const TexturePtr& target, const Pipeline& pipeline, const UiDraw& draw) = 0;
    virtual WorkTime submit() = 0;
    // Submits pending work and waits.
    virtual std::vector<std::byte> read_back(const TexturePtr& texture) = 0;

    // Waits for the display. Null when the window has no image to draw to right now.
    virtual TexturePtr acquire_backbuffer(Vec3i window_pixels) = 0;
    virtual Format backbuffer_format() const = 0;
    virtual void present() = 0;

protected:
    int failures_ = 0;
};

// Opaque handles, so windowing code and gpu code never see each other's types.
struct MetalSurface {
    void* layer = nullptr;  // CAMetalLayer*, null for offscreen use
};
struct VulkanSurface {
    std::vector<const char*> instance_extensions;
    std::function<uint64_t(void* instance)> create;  // VkInstance to VkSurfaceKHR, empty for offscreen use
};
struct Direct3DSurface {
    void* window = nullptr;  // HWND, null for offscreen use
};
std::unique_ptr<Device> create_metal_device(const MetalSurface& surface);
std::unique_ptr<Device> create_vulkan_device(const VulkanSurface& surface);
std::unique_ptr<Device> create_direct3d_device(const Direct3DSurface& surface);
std::unique_ptr<Device> create_offscreen_device();

template <typename T>
std::span<const std::byte> bytes_of(const T& value) {
    return std::as_bytes(std::span<const T, 1>(&value, 1));
}

}  // namespace vxl::gpu
