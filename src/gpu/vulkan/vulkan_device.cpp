#include <volk.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <string>
#include <utility>

#include "core/errors.hpp"
#include "gpu/gpu.hpp"

namespace vxl::gpu {
namespace {

constexpr VkDeviceSize kUniformBytes = 2 << 20;
constexpr VkDeviceSize kUniformRange = 1024;  // more than any pass uses
constexpr VkDeviceSize kScratchBytes = 2 << 20;
constexpr uint32_t kTextureSets = 4096;

void check(VkResult result, const char* what) {
    if (result != VK_SUCCESS) throw GpuError(std::string(what) + " failed with VkResult " + std::to_string(static_cast<int>(result)));
}

template <typename Info>
Info tagged(VkStructureType type) {
    Info info{};
    info.sType = type;
    return info;
}

VkFormat pixel_format(Format f) {
    switch (f) {
        case Format::R32Uint: return VK_FORMAT_R32_UINT;
        case Format::RG8Uint: return VK_FORMAT_R8G8_UINT;
        case Format::RGBA8: return VK_FORMAT_R8G8B8A8_UNORM;
        case Format::BGRA8: return VK_FORMAT_B8G8R8A8_UNORM;
        case Format::RGBA32F: return VK_FORMAT_R32G32B32A32_SFLOAT;
    }
    throw GpuError("unknown texture format");
}

VkExtent3D extent_of(Vec3i v) { return {static_cast<uint32_t>(v.x), static_cast<uint32_t>(v.y), static_cast<uint32_t>(v.z)}; }

struct VulkanTexture final : Texture {
    VulkanTexture(const TextureDesc& d, VkDevice dev) : Texture(d), device(dev) {}
    ~VulkanTexture() override {
        vkDestroyImageView(device, view, nullptr);
        if (borrowed) return;
        vkDestroyImage(device, image, nullptr);
        vkFreeMemory(device, memory, nullptr);
    }
    VkDevice device;
    VkImage image = VK_NULL_HANDLE;
    bool borrowed = false;  // belongs to the swapchain
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
};

struct VulkanPipeline final : Pipeline {
    explicit VulkanPipeline(VkDevice d) : device(d) {}
    ~VulkanPipeline() override {
        vkDeviceWaitIdle(device);
        vkDestroyPipeline(device, pipeline, nullptr);
        vkDestroyPipelineLayout(device, layout, nullptr);
        vkDestroyDescriptorSetLayout(device, textures, nullptr);
    }
    VkDevice device;
    VkDescriptorSetLayout textures = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
};

VulkanTexture& texture_ref(const TexturePtr& t) { return static_cast<VulkanTexture&>(*t); }

struct Buffer {
    VkDevice device;
    VkBuffer handle = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    void* mapped = nullptr;
    explicit Buffer(VkDevice d) : device(d) {}
    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;
    ~Buffer() {
        vkDestroyBuffer(device, handle, nullptr);
        vkFreeMemory(device, memory, nullptr);
    }
};
using BufferPtr = std::shared_ptr<Buffer>;

struct Slice {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceSize offset = 0;
    std::byte* mapped = nullptr;
};

// What one submission uses, kept until the GPU is done with it.
struct Slot {
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    VkFence done = VK_NULL_HANDLE;
    VkSemaphore acquired = VK_NULL_HANDLE;
    VkDescriptorPool descriptors = VK_NULL_HANDLE;
    VkDescriptorPool uniform_pool = VK_NULL_HANDLE;
    VkDescriptorSet uniform_set = VK_NULL_HANDLE;
    BufferPtr uniforms;
    VkDeviceSize uniform_used = 0;
    BufferPtr scratch;  // for small uploads and UI vertices
    VkDeviceSize scratch_used = 0;
    std::vector<std::shared_ptr<void>> in_use;
    VkQueryPool times = VK_NULL_HANDLE;
    std::shared_ptr<std::atomic<double>> work_time;  // of the submission being timed
};

class VulkanDevice final : public Device {
public:
    explicit VulkanDevice(const VulkanSurface& surface) : surface_info_(surface) {}

    // Apart from the constructor, so that the destructor cleans up when this throws.
    void start() {
        check(volkInitialize(), "loading Vulkan");
        create_instance();
        if (surface_info_.create) surface_ = reinterpret_cast<VkSurfaceKHR>(surface_info_.create(instance_));
        choose_physical_device();
        create_device();
        create_samplers();
        create_slots();
    }

    ~VulkanDevice() override {
        if (device_) destroy_device();
        if (surface_) vkDestroySurfaceKHR(instance_, surface_, nullptr);
        if (instance_) vkDestroyInstance(instance_, nullptr);
    }

    TexturePtr create_texture(const TextureDesc& d) override {
        require_fitting(d, longest_flat_, longest_volume_);
        auto t = std::make_shared<VulkanTexture>(d, device_);
        auto info = tagged<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
        info.imageType = d.volume ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
        info.format = pixel_format(d.format);
        info.extent = extent_of(d.size);
        info.mipLevels = info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (d.target) info.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        check(vkCreateImage(device_, &info, nullptr, &t->image), "creating a texture");
        VkMemoryRequirements needs;
        vkGetImageMemoryRequirements(device_, t->image, &needs);
        t->memory = allocate(needs, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
        check(vkBindImageMemory(device_, t->image, t->memory, 0), "binding texture memory");
        t->view = create_view(t->image, info.format, d.volume ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D);
        return t;
    }

    PipelinePtr create_fullscreen_pipeline(const PipelineDesc& d) override { return create_pipeline(d, false); }
    PipelinePtr create_ui_pipeline(const PipelineDesc& d) override { return create_pipeline(d, true); }

    void upload(const TexturePtr& t, std::span<const TexelBlock> blocks) override {
        Slot& f = slot();
        const Slice staging = scratch(f, upload_size(t->desc(), blocks));
        std::vector<VkBufferImageCopy> regions;
        regions.reserve(blocks.size());
        VkDeviceSize offset = 0;
        for (const TexelBlock& b : blocks) {
            std::memcpy(staging.mapped + offset, b.texels.data(), b.texels.size());
            regions.push_back({staging.offset + offset, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {b.origin.x, b.origin.y, b.origin.z}, extent_of(b.size)});
            offset += b.texels.size();
        }
        f.in_use.push_back(t);
        transition(f, texture_ref(t), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        vkCmdCopyBufferToImage(f.commands, staging.buffer, texture_ref(t).image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, static_cast<uint32_t>(regions.size()), regions.data());
    }

    void draw_fullscreen(std::span<const TexturePtr> targets, const Pipeline& pipeline, std::span<const TexturePtr> inputs,
                         std::span<const std::byte> uniforms, std::optional<Rows> rows) override {
        const auto& p = static_cast<const VulkanPipeline&>(pipeline);
        Slot& f = slot();
        for (const TexturePtr& t : inputs) use(f, t, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        begin_pass(f, targets, rows ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE, {}, rows);
        vkCmdBindPipeline(f.commands, VK_PIPELINE_BIND_POINT_GRAPHICS, p.pipeline);
        bind_uniforms(f, p, uniforms);
        bind_textures(f, p, inputs, nearest_);
        vkCmdDraw(f.commands, 3, 1, 0, 0);
        vkCmdEndRendering(f.commands);
    }

    void draw_ui(const TexturePtr& target, const Pipeline& pipeline, const UiDraw& d) override {
        const auto& p = static_cast<const VulkanPipeline&>(pipeline);
        Slot& f = slot();
        for (const UiCommand& c : d.commands) use(f, c.texture, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        const size_t vertex_bytes = d.vertices.size() * sizeof(UiVertex), index_bytes = d.indices.size() * sizeof(uint16_t);
        const Slice geometry = scratch(f, std::max<VkDeviceSize>(vertex_bytes + index_bytes, 4));
        std::memcpy(geometry.mapped, d.vertices.data(), vertex_bytes);
        std::memcpy(geometry.mapped + vertex_bytes, d.indices.data(), index_bytes);
        begin_pass(f, std::span(&target, 1), VK_ATTACHMENT_LOAD_OP_CLEAR, d.background, std::nullopt);
        vkCmdBindPipeline(f.commands, VK_PIPELINE_BIND_POINT_GRAPHICS, p.pipeline);
        vkCmdBindVertexBuffers(f.commands, 0, 1, &geometry.buffer, &geometry.offset);
        vkCmdBindIndexBuffer(f.commands, geometry.buffer, geometry.offset + vertex_bytes, VK_INDEX_TYPE_UINT16);
        bind_uniforms(f, p, bytes_of(std::array<float, 4>{d.width, d.height, 0.0f, 0.0f}));
        const Texture* bound = nullptr;
        for (const UiCommand& c : d.commands) {
            if (std::exchange(bound, c.texture.get()) != c.texture.get()) bind_textures(f, p, std::span(&c.texture, 1), linear_);
            const VkRect2D scissor{{c.clip_x, c.clip_y}, {static_cast<uint32_t>(c.clip_w), static_cast<uint32_t>(c.clip_h)}};
            vkCmdSetScissor(f.commands, 0, 1, &scissor);
            vkCmdDrawIndexed(f.commands, c.index_count, 1, c.first_index, c.vertex_offset, 0);
        }
        vkCmdEndRendering(f.commands);
    }

    WorkTime submit() override { return submit_slot(false); }

    std::vector<std::byte> read_back(const TexturePtr& t) override {
        std::vector<std::byte> out(texture_bytes(t->desc()));
        const BufferPtr buffer = create_buffer(out.size(), VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
        Slot& f = slot();
        use(f, t, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = extent_of(t->desc().size);
        vkCmdCopyImageToBuffer(f.commands, texture_ref(t).image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer->handle, 1, &region);
        auto barrier = tagged<VkMemoryBarrier2>(VK_STRUCTURE_TYPE_MEMORY_BARRIER_2);
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
        barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
        barrier.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
        auto visible = tagged<VkDependencyInfo>(VK_STRUCTURE_TYPE_DEPENDENCY_INFO);
        visible.memoryBarrierCount = 1;
        visible.pMemoryBarriers = &barrier;
        vkCmdPipelineBarrier2(f.commands, &visible);
        submit();
        check(vkQueueWaitIdle(queue_), "waiting for the GPU");
        std::memcpy(out.data(), buffer->mapped, out.size());
        return out;
    }

    TexturePtr acquire_backbuffer(Vec3i window_pixels) override {
        if (!surface_ || window_pixels.x < 1 || window_pixels.y < 1) return nullptr;
        if (window_pixels != swapchain_size_) create_swapchain(window_pixels);
        const VkResult r = vkAcquireNextImageKHR(device_, swapchain_, UINT64_MAX, slot().acquired, VK_NULL_HANDLE, &image_index_);
        if (r == VK_ERROR_OUT_OF_DATE_KHR) {
            swapchain_size_ = {};
            return nullptr;
        }
        if (r != VK_SUBOPTIMAL_KHR) check(r, "acquiring a window image");
        texture_ref(backbuffers_[image_index_]).layout = VK_IMAGE_LAYOUT_UNDEFINED;
        acquired_ = wait_for_image_ = true;
        return backbuffers_[image_index_];
    }
    Format backbuffer_format() const override { return Format::BGRA8; }

    void present() override {
        if (!acquired_) {
            submit();
            return;
        }
        transition(slot(), texture_ref(backbuffers_[image_index_]), VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        submit_slot(true);
        auto info = tagged<VkPresentInfoKHR>(VK_STRUCTURE_TYPE_PRESENT_INFO_KHR);
        info.waitSemaphoreCount = 1;
        info.pWaitSemaphores = &rendered_[image_index_];
        info.swapchainCount = 1;
        info.pSwapchains = &swapchain_;
        info.pImageIndices = &image_index_;
        acquired_ = false;
        const VkResult r = vkQueuePresentKHR(queue_, &info);
        if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) swapchain_size_ = {};
        else check(r, "presenting");
    }

private:
    static constexpr VkBufferUsageFlags kScratchUsage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT;

    void create_instance() {
        auto app = tagged<VkApplicationInfo>(VK_STRUCTURE_TYPE_APPLICATION_INFO);
        app.pApplicationName = "Voxeler";
        app.apiVersion = VK_API_VERSION_1_3;
        auto info = tagged<VkInstanceCreateInfo>(VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO);
        info.pApplicationInfo = &app;
        info.enabledExtensionCount = static_cast<uint32_t>(surface_info_.instance_extensions.size());
        info.ppEnabledExtensionNames = surface_info_.instance_extensions.data();
        check(vkCreateInstance(&info, nullptr, &instance_), "creating a Vulkan instance");
        volkLoadInstance(instance_);
    }

    void choose_physical_device() {
        uint32_t count = 0;
        check(vkEnumeratePhysicalDevices(instance_, &count, nullptr), "listing GPUs");
        std::vector<VkPhysicalDevice> all(count);
        check(vkEnumeratePhysicalDevices(instance_, &count, all.data()), "listing GPUs");
        int best = -1;
        for (const VkPhysicalDevice d : all) {
            VkPhysicalDeviceProperties p;
            vkGetPhysicalDeviceProperties(d, &p);
            if (p.apiVersion < VK_API_VERSION_1_3) continue;
            uint32_t families = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(d, &families, nullptr);
            std::vector<VkQueueFamilyProperties> list(families);
            vkGetPhysicalDeviceQueueFamilyProperties(d, &families, list.data());
            for (uint32_t i = 0; i < families; ++i) {
                VkBool32 presents = VK_TRUE;
                if (surface_) check(vkGetPhysicalDeviceSurfaceSupportKHR(d, i, surface_, &presents), "checking window support");
                if (!(list[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) || !presents) continue;
                const int score = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 2 : (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 1 : 0);
                if (score > best) {
                    best = score, physical_ = d, family_ = i;
                    const uint32_t bits = list[i].timestampValidBits;
                    tick_seconds_ = bits > 0 ? static_cast<double>(p.limits.timestampPeriod) * 1e-9 : 0.0;
                    tick_mask_ = bits < 64 ? (uint64_t{1} << bits) - 1 : ~uint64_t{0};
                }
                break;
            }
        }
        if (best < 0) throw GpuError("no GPU with Vulkan 1.3 support");
        vkGetPhysicalDeviceMemoryProperties(physical_, &memory_);
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(physical_, &p);
        uniform_alignment_ = std::max<VkDeviceSize>(p.limits.minUniformBufferOffsetAlignment, 16);
        longest_flat_ = static_cast<int>(p.limits.maxImageDimension2D);
        longest_volume_ = static_cast<int>(p.limits.maxImageDimension3D);
    }

    void create_device() {
        const float priority = 1.0f;
        auto queue = tagged<VkDeviceQueueCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO);
        queue.queueFamilyIndex = family_;
        queue.queueCount = 1;
        queue.pQueuePriorities = &priority;
        auto features = tagged<VkPhysicalDeviceVulkan13Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES);
        features.dynamicRendering = VK_TRUE;
        features.synchronization2 = VK_TRUE;
        const char* swapchain = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
        auto info = tagged<VkDeviceCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO);
        info.pNext = &features;
        info.queueCreateInfoCount = 1;
        info.pQueueCreateInfos = &queue;
        info.enabledExtensionCount = surface_ ? 1 : 0;
        info.ppEnabledExtensionNames = &swapchain;
        check(vkCreateDevice(physical_, &info, nullptr, &device_), "creating a Vulkan device");
        volkLoadDevice(device_);
        vkGetDeviceQueue(device_, family_, 0, &queue_);
    }

    void destroy_device() {
        vkDeviceWaitIdle(device_);
        backbuffers_.clear();
        for (Slot& f : slots_) {
            f.in_use.clear();
            f.uniforms.reset();
            f.scratch.reset();
            vkDestroyDescriptorPool(device_, f.descriptors, nullptr);
            vkDestroyDescriptorPool(device_, f.uniform_pool, nullptr);
            vkDestroyQueryPool(device_, f.times, nullptr);
            vkDestroySemaphore(device_, f.acquired, nullptr);
            vkDestroyFence(device_, f.done, nullptr);
            vkDestroyCommandPool(device_, f.pool, nullptr);
        }
        for (const VkSemaphore s : rendered_) vkDestroySemaphore(device_, s, nullptr);
        vkDestroyDescriptorSetLayout(device_, uniform_layout_, nullptr);
        vkDestroySampler(device_, nearest_, nullptr);
        vkDestroySampler(device_, linear_, nullptr);
        if (swapchain_) vkDestroySwapchainKHR(device_, swapchain_, nullptr);
        vkDestroyDevice(device_, nullptr);
    }

    void create_samplers() {
        auto info = tagged<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
        info.addressModeU = info.addressModeV = info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        check(vkCreateSampler(device_, &info, nullptr, &nearest_), "creating a sampler");
        info.minFilter = info.magFilter = VK_FILTER_LINEAR;
        check(vkCreateSampler(device_, &info, nullptr, &linear_), "creating a sampler");
    }

    void create_slots() {
        VkDescriptorSetLayoutBinding uniform{0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        auto layout = tagged<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
        layout.bindingCount = 1;
        layout.pBindings = &uniform;
        check(vkCreateDescriptorSetLayout(device_, &layout, nullptr, &uniform_layout_), "creating a descriptor layout");
        for (Slot& f : slots_) {
            auto pool = tagged<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
            pool.queueFamilyIndex = family_;
            check(vkCreateCommandPool(device_, &pool, nullptr, &f.pool), "creating a command pool");
            auto buffer = tagged<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
            buffer.commandPool = f.pool;
            buffer.commandBufferCount = 1;
            check(vkAllocateCommandBuffers(device_, &buffer, &f.commands), "allocating commands");
            VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT};
            check(vkCreateFence(device_, &fence, nullptr, &f.done), "creating a fence");
            f.acquired = create_semaphore();
            f.descriptors = create_descriptor_pool({VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kTextureSets * 4}, kTextureSets);
            f.uniforms = create_buffer(kUniformBytes, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
            f.scratch = create_buffer(kScratchBytes, kScratchUsage);
            create_uniform_set(f);
            auto times = tagged<VkQueryPoolCreateInfo>(VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO);
            times.queryType = VK_QUERY_TYPE_TIMESTAMP;
            times.queryCount = 2;
            check(vkCreateQueryPool(device_, &times, nullptr, &f.times), "creating a timer");
        }
    }

    VkDescriptorPool create_descriptor_pool(const VkDescriptorPoolSize& size, uint32_t sets) {
        auto info = tagged<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
        info.maxSets = sets;
        info.poolSizeCount = 1;
        info.pPoolSizes = &size;
        VkDescriptorPool pool = VK_NULL_HANDLE;
        check(vkCreateDescriptorPool(device_, &info, nullptr, &pool), "creating a descriptor pool");
        return pool;
    }

    // One set serves every pass: only the offset into the buffer changes.
    void create_uniform_set(Slot& f) {
        f.uniform_pool = create_descriptor_pool({VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1}, 1);
        f.uniform_set = allocate_set(f.uniform_pool, uniform_layout_);
        const VkDescriptorBufferInfo buffer{f.uniforms->handle, 0, kUniformRange};
        auto write = tagged<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        write.dstSet = f.uniform_set;
        write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
        write.descriptorCount = 1;
        write.pBufferInfo = &buffer;
        vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
    }

    VkSemaphore create_semaphore() {
        auto info = tagged<VkSemaphoreCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
        VkSemaphore s = VK_NULL_HANDLE;
        check(vkCreateSemaphore(device_, &info, nullptr, &s), "creating a semaphore");
        return s;
    }

    VkDeviceMemory allocate(const VkMemoryRequirements& needs, VkMemoryPropertyFlags wanted, VkMemoryPropertyFlags preferred) {
        for (const VkMemoryPropertyFlags flags : {wanted | preferred, wanted})
            for (uint32_t i = 0; i < memory_.memoryTypeCount; ++i) {
                if (!(needs.memoryTypeBits & (1u << i)) || (memory_.memoryTypes[i].propertyFlags & flags) != flags) continue;
                VkMemoryAllocateInfo info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, needs.size, i};
                VkDeviceMemory memory = VK_NULL_HANDLE;
                check(vkAllocateMemory(device_, &info, nullptr, &memory), "allocating GPU memory");
                return memory;
            }
        throw GpuError("no suitable GPU memory type");
    }

    BufferPtr create_buffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags preferred = 0) {
        auto b = std::make_shared<Buffer>(device_);
        auto info = tagged<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
        info.size = size;
        info.usage = usage;
        check(vkCreateBuffer(device_, &info, nullptr, &b->handle), "creating a buffer");
        VkMemoryRequirements needs;
        vkGetBufferMemoryRequirements(device_, b->handle, &needs);
        b->memory = allocate(needs, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, preferred);
        check(vkBindBufferMemory(device_, b->handle, b->memory, 0), "binding buffer memory");
        check(vkMapMemory(device_, b->memory, 0, VK_WHOLE_SIZE, 0, &b->mapped), "mapping a buffer");
        return b;
    }

    // Memory the GPU can read, valid until the submission is done.
    Slice scratch(Slot& f, VkDeviceSize size) {
        constexpr VkDeviceSize kAlignment = 16;  // the largest texel
        const VkDeviceSize at = (f.scratch_used + kAlignment - 1) / kAlignment * kAlignment;
        if (at + size <= kScratchBytes) {
            f.scratch_used = at + size;
            return {f.scratch->handle, at, static_cast<std::byte*>(f.scratch->mapped) + at};
        }
        const BufferPtr own = create_buffer(size, kScratchUsage);
        f.in_use.push_back(own);
        return {own->handle, 0, static_cast<std::byte*>(own->mapped)};
    }

    VkImageView create_view(VkImage image, VkFormat format, VkImageViewType type) {
        auto info = tagged<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
        info.image = image;
        info.viewType = type;
        info.format = format;
        info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkImageView view = VK_NULL_HANDLE;
        check(vkCreateImageView(device_, &info, nullptr, &view), "creating a texture view");
        return view;
    }

    VkShaderModule create_module(std::span<const uint32_t> code) {
        auto info = tagged<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
        info.codeSize = code.size_bytes();
        info.pCode = code.data();
        VkShaderModule m = VK_NULL_HANDLE;
        check(vkCreateShaderModule(device_, &info, nullptr, &m), "creating a shader");
        return m;
    }

    PipelinePtr create_pipeline(const PipelineDesc& d, bool ui) {
        auto p = std::make_shared<VulkanPipeline>(device_);
        std::vector<VkDescriptorSetLayoutBinding> bindings;
        for (int i = 0; i < d.texture_count; ++i)
            bindings.push_back({static_cast<uint32_t>(i), VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr});
        auto textures = tagged<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
        textures.bindingCount = static_cast<uint32_t>(bindings.size());
        textures.pBindings = bindings.data();
        check(vkCreateDescriptorSetLayout(device_, &textures, nullptr, &p->textures), "creating a descriptor layout");
        const std::array sets{p->textures, uniform_layout_};
        auto layout = tagged<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
        layout.setLayoutCount = static_cast<uint32_t>(sets.size());
        layout.pSetLayouts = sets.data();
        check(vkCreatePipelineLayout(device_, &layout, nullptr, &p->layout), "creating a pipeline layout");

        const VkShaderModule vertex = create_module(d.vertex.spirv), fragment = create_module(d.fragment.spirv);
        std::array<VkPipelineShaderStageCreateInfo, 2> stages{};
        stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vertex, "main", nullptr};
        stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fragment, "main", nullptr};
        const VkVertexInputBindingDescription binding{0, sizeof(UiVertex), VK_VERTEX_INPUT_RATE_VERTEX};
        const std::array attributes{VkVertexInputAttributeDescription{0, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(UiVertex, x)},
                                    VkVertexInputAttributeDescription{1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(UiVertex, u)},
                                    VkVertexInputAttributeDescription{2, 0, VK_FORMAT_R8G8B8A8_UNORM, offsetof(UiVertex, color)}};
        auto input = tagged<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
        if (ui) {
            input.vertexBindingDescriptionCount = 1;
            input.pVertexBindingDescriptions = &binding;
            input.vertexAttributeDescriptionCount = static_cast<uint32_t>(attributes.size());
            input.pVertexAttributeDescriptions = attributes.data();
        }
        auto assembly = tagged<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
        assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        auto viewport = tagged<VkPipelineViewportStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
        viewport.viewportCount = viewport.scissorCount = 1;
        auto raster = tagged<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
        raster.lineWidth = 1.0f;
        auto samples = tagged<VkPipelineMultisampleStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
        samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState blend{};
        blend.blendEnable = ui ? VK_TRUE : VK_FALSE;
        blend.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        blend.dstColorBlendFactor = blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        const std::vector<VkPipelineColorBlendAttachmentState> blends(d.targets.size(), blend);
        auto blending = tagged<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
        blending.attachmentCount = static_cast<uint32_t>(blends.size());
        blending.pAttachments = blends.data();
        const std::array dynamic_states{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        auto dynamic = tagged<VkPipelineDynamicStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO);
        dynamic.dynamicStateCount = static_cast<uint32_t>(dynamic_states.size());
        dynamic.pDynamicStates = dynamic_states.data();
        std::vector<VkFormat> formats;
        for (const Format f : d.targets) formats.push_back(pixel_format(f));
        auto rendering = tagged<VkPipelineRenderingCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO);
        rendering.colorAttachmentCount = static_cast<uint32_t>(formats.size());
        rendering.pColorAttachmentFormats = formats.data();
        auto info = tagged<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
        info.pNext = &rendering;
        info.stageCount = static_cast<uint32_t>(stages.size());
        info.pStages = stages.data();
        info.pVertexInputState = &input;
        info.pInputAssemblyState = &assembly;
        info.pViewportState = &viewport;
        info.pRasterizationState = &raster;
        info.pMultisampleState = &samples;
        info.pColorBlendState = &blending;
        info.pDynamicState = &dynamic;
        info.layout = p->layout;
        const VkResult result = vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &info, nullptr, &p->pipeline);
        vkDestroyShaderModule(device_, vertex, nullptr);
        vkDestroyShaderModule(device_, fragment, nullptr);
        check(result, "creating a pipeline");
        return p;
    }

    // Opens the current slot for recording, waiting for its previous use to finish.
    Slot& slot() {
        Slot& f = slots_[slot_index_];
        if (recording_) return f;
        if (lost_) throw GpuError("the graphics chip stopped working. Voxeler has to be started again");
        check(vkWaitForFences(device_, 1, &f.done, VK_TRUE, UINT64_MAX), "waiting for the GPU");
        read_time(f);
        f.in_use.clear();
        f.uniform_used = f.scratch_used = 0;
        check(vkResetCommandPool(device_, f.pool, 0), "resetting commands");
        check(vkResetDescriptorPool(device_, f.descriptors, 0), "resetting descriptors");
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
        check(vkBeginCommandBuffer(f.commands, &begin), "starting commands");
        if (tick_seconds_ > 0.0) {
            vkCmdResetQueryPool(f.commands, f.times, 0, 2);
            vkCmdWriteTimestamp2(f.commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, f.times, 0);
        }
        recording_ = true;
        return f;
    }

    void read_time(Slot& f) {
        const auto time = std::exchange(f.work_time, nullptr);
        std::array<uint64_t, 2> ticks{};
        if (!time || vkGetQueryPoolResults(device_, f.times, 0, 2, sizeof ticks, ticks.data(), sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) != VK_SUCCESS) return;
        // The counter may have started over in between.
        *time = static_cast<double>(std::max<uint64_t>((ticks[1] - ticks[0]) & tick_mask_, 1)) * tick_seconds_;
    }

    WorkTime submit_slot(bool presenting) {
        const auto time = std::make_shared<std::atomic<double>>(0.0);
        if (!recording_) return time;
        Slot& f = slots_[slot_index_];
        if (tick_seconds_ > 0.0) {
            vkCmdWriteTimestamp2(f.commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, f.times, 1);
            f.work_time = time;
        }
        recording_ = false;
        // Unless this goes through, nothing signals the fence, and the textures are not in the layouts they are thought to be in.
        lost_ = true;
        check(vkEndCommandBuffer(f.commands), "ending commands");
        check(vkResetFences(device_, 1, &f.done), "resetting a fence");
        VkCommandBufferSubmitInfo commands{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, nullptr, f.commands, 0};
        // The first submission after an acquire waits for the image, and later ones run after it.
        auto wait = tagged<VkSemaphoreSubmitInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO);
        wait.semaphore = f.acquired;
        wait.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        VkSemaphoreSubmitInfo signal = wait;
        auto info = tagged<VkSubmitInfo2>(VK_STRUCTURE_TYPE_SUBMIT_INFO_2);
        info.commandBufferInfoCount = 1;
        info.pCommandBufferInfos = &commands;
        info.waitSemaphoreInfoCount = std::exchange(wait_for_image_, false) ? 1 : 0;
        info.pWaitSemaphoreInfos = &wait;
        if (presenting) {
            signal.semaphore = rendered_[image_index_];
            info.signalSemaphoreInfoCount = 1;
            info.pSignalSemaphoreInfos = &signal;
        }
        check(vkQueueSubmit2(queue_, 1, &info, f.done), "submitting");
        lost_ = false;
        slot_index_ = (slot_index_ + 1) % kSubmissionsInFlight;
        return time;
    }

    void transition(Slot& f, VulkanTexture& t, VkImageLayout layout) {
        auto barrier = tagged<VkImageMemoryBarrier2>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2);
        barrier.srcStageMask = barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        barrier.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        barrier.oldLayout = t.layout;
        barrier.newLayout = layout;
        barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = t.image;
        barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        auto info = tagged<VkDependencyInfo>(VK_STRUCTURE_TYPE_DEPENDENCY_INFO);
        info.imageMemoryBarrierCount = 1;
        info.pImageMemoryBarriers = &barrier;
        vkCmdPipelineBarrier2(f.commands, &info);
        t.layout = layout;
    }

    void use(Slot& f, const TexturePtr& t, VkImageLayout layout) {
        f.in_use.push_back(t);
        if (texture_ref(t).layout != layout) transition(f, texture_ref(t), layout);
    }

    void begin_pass(Slot& f, std::span<const TexturePtr> targets, VkAttachmentLoadOp load, const std::array<float, 4>& background, std::optional<Rows> rows) {
        std::vector<VkRenderingAttachmentInfo> attachments;
        for (const TexturePtr& t : targets) {
            f.in_use.push_back(t);
            transition(f, texture_ref(t), VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            auto a = tagged<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
            a.imageView = texture_ref(t).view;
            a.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            a.loadOp = load;
            a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            std::copy(background.begin(), background.end(), a.clearValue.color.float32);
            attachments.push_back(a);
        }
        const VkExtent3D e = extent_of(targets.front()->desc().size);
        const VkRect2D area{{0, rows ? rows->first : 0}, {e.width, rows ? static_cast<uint32_t>(rows->count) : e.height}};
        auto info = tagged<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO);
        info.renderArea = area;
        info.layerCount = 1;
        info.colorAttachmentCount = static_cast<uint32_t>(attachments.size());
        info.pColorAttachments = attachments.data();
        vkCmdBeginRendering(f.commands, &info);
        const VkViewport viewport{0.0f, 0.0f, static_cast<float>(e.width), static_cast<float>(e.height), 0.0f, 1.0f};
        vkCmdSetViewport(f.commands, 0, 1, &viewport);
        vkCmdSetScissor(f.commands, 0, 1, &area);
    }

    VkDescriptorSet allocate_set(VkDescriptorPool pool, VkDescriptorSetLayout layout) {
        VkDescriptorSetAllocateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, pool, 1, &layout};
        VkDescriptorSet set = VK_NULL_HANDLE;
        check(vkAllocateDescriptorSets(device_, &info, &set), "allocating descriptors");
        return set;
    }

    void bind_textures(Slot& f, const VulkanPipeline& p, std::span<const TexturePtr> inputs, VkSampler sampler) {
        const VkDescriptorSet set = allocate_set(f.descriptors, p.textures);
        std::vector<VkDescriptorImageInfo> images;
        for (const TexturePtr& t : inputs) images.push_back({sampler, texture_ref(t).view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        auto write = tagged<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        write.dstSet = set;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.descriptorCount = static_cast<uint32_t>(images.size());
        write.pImageInfo = images.data();
        vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
        vkCmdBindDescriptorSets(f.commands, VK_PIPELINE_BIND_POINT_GRAPHICS, p.layout, 0, 1, &set, 0, nullptr);
    }

    void bind_uniforms(Slot& f, const VulkanPipeline& p, std::span<const std::byte> uniforms) {
        if (uniforms.size() > kUniformRange) throw GpuError("too many uniforms in one pass");
        if (f.uniform_used + kUniformRange > kUniformBytes) throw GpuError("too many draws in one submission");
        const auto offset = static_cast<uint32_t>(f.uniform_used);
        std::memcpy(static_cast<std::byte*>(f.uniforms->mapped) + offset, uniforms.data(), uniforms.size());
        f.uniform_used += (uniforms.size() + uniform_alignment_ - 1) / uniform_alignment_ * uniform_alignment_;
        vkCmdBindDescriptorSets(f.commands, VK_PIPELINE_BIND_POINT_GRAPHICS, p.layout, 1, 1, &f.uniform_set, 1, &offset);
    }

    void create_swapchain(Vec3i size) {
        submit();
        check(vkDeviceWaitIdle(device_), "waiting for the GPU");
        VkSurfaceCapabilitiesKHR caps;
        check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical_, surface_, &caps), "reading window capabilities");
        VkExtent2D extent = caps.currentExtent;
        if (extent.width == UINT32_MAX)
            extent = {std::clamp(static_cast<uint32_t>(size.x), caps.minImageExtent.width, caps.maxImageExtent.width),
                      std::clamp(static_cast<uint32_t>(size.y), caps.minImageExtent.height, caps.maxImageExtent.height)};
        auto info = tagged<VkSwapchainCreateInfoKHR>(VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR);
        info.surface = surface_;
        info.minImageCount = caps.maxImageCount == 0 ? caps.minImageCount + 1 : std::min(caps.minImageCount + 1, caps.maxImageCount);
        info.imageFormat = VK_FORMAT_B8G8R8A8_UNORM;
        info.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        info.imageExtent = extent;
        info.imageArrayLayers = 1;
        info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        info.preTransform = caps.currentTransform;
        info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        info.presentMode = VK_PRESENT_MODE_FIFO_KHR;
        info.clipped = VK_TRUE;
        info.oldSwapchain = swapchain_;
        VkSwapchainKHR next = VK_NULL_HANDLE;
        check(vkCreateSwapchainKHR(device_, &info, nullptr, &next), "creating a swapchain");
        backbuffers_.clear();
        for (Slot& f : slots_) f.in_use.clear();
        if (swapchain_) vkDestroySwapchainKHR(device_, swapchain_, nullptr);
        swapchain_ = next;
        uint32_t count = 0;
        check(vkGetSwapchainImagesKHR(device_, swapchain_, &count, nullptr), "listing window images");
        std::vector<VkImage> images(count);
        check(vkGetSwapchainImagesKHR(device_, swapchain_, &count, images.data()), "listing window images");
        const TextureDesc desc{{static_cast<int>(extent.width), static_cast<int>(extent.height), 1}, Format::BGRA8, false, true};
        for (const VkImage image : images) {
            auto t = std::make_shared<VulkanTexture>(desc, device_);
            t->image = image;
            t->borrowed = true;
            t->view = create_view(image, info.imageFormat, VK_IMAGE_VIEW_TYPE_2D);
            backbuffers_.push_back(std::move(t));
        }
        while (rendered_.size() < images.size()) rendered_.push_back(create_semaphore());
        swapchain_size_ = size;
    }

    VulkanSurface surface_info_;
    VkInstance instance_ = VK_NULL_HANDLE;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    VkPhysicalDevice physical_ = VK_NULL_HANDLE;
    VkPhysicalDeviceMemoryProperties memory_{};
    VkDeviceSize uniform_alignment_ = 256;
    int longest_flat_ = 0, longest_volume_ = 0;
    uint32_t family_ = 0;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue queue_ = VK_NULL_HANDLE;
    VkSampler nearest_ = VK_NULL_HANDLE, linear_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout uniform_layout_ = VK_NULL_HANDLE;
    std::array<Slot, kSubmissionsInFlight> slots_;
    size_t slot_index_ = 0;
    bool recording_ = false;
    bool lost_ = false;  // a submission did not go through
    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    Vec3i swapchain_size_{};
    std::vector<TexturePtr> backbuffers_;
    std::vector<VkSemaphore> rendered_;
    uint32_t image_index_ = 0;
    bool acquired_ = false, wait_for_image_ = false;
    double tick_seconds_ = 0.0;  // 0 when the queue has no timer
    uint64_t tick_mask_ = 0;     // the bits it counts with
};

}  // namespace

std::unique_ptr<Device> create_vulkan_device(const VulkanSurface& surface) {
    auto device = std::make_unique<VulkanDevice>(surface);
    device->start();
    return device;
}

}  // namespace vxl::gpu
