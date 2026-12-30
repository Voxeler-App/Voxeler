#include <volk.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <string>

#include "core/errors.hpp"
#include "gpu/gpu.hpp"

namespace vxl::gpu {
namespace {

constexpr uint32_t kFramesInFlight = 2;
constexpr VkDeviceSize kUniformBytes = 4 << 20;
constexpr uint32_t kSetsPerFrame = 8192;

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
        case Format::RGBA16F: return VK_FORMAT_R16G16B16A16_SFLOAT;
        case Format::RGBA32F: return VK_FORMAT_R32G32B32A32_SFLOAT;
    }
    throw GpuError("unknown texture format");
}

VkExtent3D extent_of(Vec3i v) { return {static_cast<uint32_t>(v.x), static_cast<uint32_t>(v.y), static_cast<uint32_t>(v.z)}; }

struct VulkanTexture final : Texture {
    VulkanTexture(const TextureDesc& d, VkDevice dev) : Texture(d), device(dev) {}
    ~VulkanTexture() override {
        vkDestroyImageView(device, view, nullptr);
        if (memory) {
            vkDestroyImage(device, image, nullptr);
            vkFreeMemory(device, memory, nullptr);
        }
    }
    VkDevice device;
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;  // null for swapchain images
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

struct Frame {
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    VkFence done = VK_NULL_HANDLE;
    VkSemaphore acquired = VK_NULL_HANDLE;
    VkDescriptorPool descriptors = VK_NULL_HANDLE;
    BufferPtr uniforms;
    VkDeviceSize uniform_used = 0;
    std::vector<std::shared_ptr<void>> in_use;
};

class VulkanDevice final : public Device {
public:
    explicit VulkanDevice(const VulkanSurface& surface) : surface_info_(surface) {
        check(volkInitialize(), "loading Vulkan");
        create_instance();
        if (surface.create) surface_ = reinterpret_cast<VkSurfaceKHR>(surface.create(instance_));
        choose_physical_device();
        create_device();
        create_samplers();
        create_frames();
    }

    ~VulkanDevice() override {
        vkDeviceWaitIdle(device_);
        backbuffers_.clear();
        for (Frame& f : frames_) {
            f.in_use.clear();
            f.uniforms.reset();
            vkDestroyDescriptorPool(device_, f.descriptors, nullptr);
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
        if (surface_) vkDestroySurfaceKHR(instance_, surface_, nullptr);
        vkDestroyInstance(instance_, nullptr);
    }

    TexturePtr create_texture(const TextureDesc& d) override {
        auto t = std::make_shared<VulkanTexture>(d, device_);
        auto info = tagged<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
        info.imageType = d.volume ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
        info.format = pixel_format(d.format);
        info.extent = extent_of(d.size);
        info.mipLevels = info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (d.target) info.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        VkImage image = VK_NULL_HANDLE;
        check(vkCreateImage(device_, &info, nullptr, &image), "creating a texture");
        VkMemoryRequirements needs;
        vkGetImageMemoryRequirements(device_, image, &needs);
        t->image = image;
        t->memory = allocate(needs, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        check(vkBindImageMemory(device_, t->image, t->memory, 0), "binding texture memory");
        t->view = create_view(t->image, info.format, d.volume ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D);
        return t;
    }

    PipelinePtr create_fullscreen_pipeline(const PipelineDesc& d) override { return create_pipeline(d, false); }
    PipelinePtr create_ui_pipeline(const PipelineDesc& d) override { return create_pipeline(d, true); }

    void upload(const TexturePtr& t, std::span<const std::byte> texels) override { upload_region(t, {}, t->desc().size, texels); }

    void upload_region(const TexturePtr& t, Vec3i origin, Vec3i size, std::span<const std::byte> texels) override {
        if (texels.size() != static_cast<size_t>(volume(size)) * bytes_per_texel(t->desc().format)) throw GpuError("upload size does not match the texture region");
        const BufferPtr staging = create_buffer(texels.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        std::memcpy(staging->mapped, texels.data(), texels.size());
        Frame& f = frame();
        f.in_use.push_back(staging);
        f.in_use.push_back(t);
        transition(f, texture_ref(t), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageOffset = {origin.x, origin.y, origin.z};
        region.imageExtent = extent_of(size);
        vkCmdCopyBufferToImage(f.commands, staging->handle, texture_ref(t).image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    }

    void draw_fullscreen(std::span<const TexturePtr> targets, const Pipeline& pipeline, std::span<const TexturePtr> inputs,
                         std::span<const std::byte> uniforms) override {
        const auto& p = static_cast<const VulkanPipeline&>(pipeline);
        Frame& f = frame();
        for (const TexturePtr& t : inputs) use(f, t, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        begin_pass(f, targets, VK_ATTACHMENT_LOAD_OP_DONT_CARE);
        vkCmdBindPipeline(f.commands, VK_PIPELINE_BIND_POINT_GRAPHICS, p.pipeline);
        bind(f, p, texture_set(f, p, inputs, nearest_), uniforms);
        vkCmdDraw(f.commands, 3, 1, 0, 0);
        vkCmdEndRendering(f.commands);
    }

    void draw_ui(const TexturePtr& target, const Pipeline& pipeline, const UiDraw& d) override {
        if (d.indices.empty()) return;
        const auto& p = static_cast<const VulkanPipeline&>(pipeline);
        Frame& f = frame();
        for (const UiCommand& c : d.commands) use(f, c.texture, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        const BufferPtr vertices = create_buffer(d.vertices.size() * sizeof(UiVertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        const BufferPtr indices = create_buffer(d.indices.size() * sizeof(uint16_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        std::memcpy(vertices->mapped, d.vertices.data(), d.vertices.size() * sizeof(UiVertex));
        std::memcpy(indices->mapped, d.indices.data(), d.indices.size() * sizeof(uint16_t));
        f.in_use.push_back(vertices);
        f.in_use.push_back(indices);
        begin_pass(f, std::span(&target, 1), VK_ATTACHMENT_LOAD_OP_LOAD);
        vkCmdBindPipeline(f.commands, VK_PIPELINE_BIND_POINT_GRAPHICS, p.pipeline);
        const VkDeviceSize zero = 0;
        vkCmdBindVertexBuffers(f.commands, 0, 1, &vertices->handle, &zero);
        vkCmdBindIndexBuffer(f.commands, indices->handle, 0, VK_INDEX_TYPE_UINT16);
        const std::array<float, 4> extent{d.width, d.height, 0.0f, 0.0f};
        for (const UiCommand& c : d.commands) {
            if (c.clip_w <= 0 || c.clip_h <= 0) continue;
            bind(f, p, texture_set(f, p, std::span(&c.texture, 1), linear_), bytes_of(extent));
            const VkRect2D scissor{{c.clip_x, c.clip_y}, {static_cast<uint32_t>(c.clip_w), static_cast<uint32_t>(c.clip_h)}};
            vkCmdSetScissor(f.commands, 0, 1, &scissor);
            vkCmdDrawIndexed(f.commands, c.index_count, 1, c.first_index, c.vertex_offset, 0);
        }
        vkCmdEndRendering(f.commands);
    }

    void submit() override { submit_frame(false); }

    std::vector<std::byte> read_back(const TexturePtr& t) override {
        std::vector<std::byte> out(static_cast<size_t>(volume(t->desc().size)) * bytes_per_texel(t->desc().format));
        const BufferPtr buffer = create_buffer(out.size(), VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        Frame& f = frame();
        use(f, t, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = extent_of(t->desc().size);
        vkCmdCopyImageToBuffer(f.commands, texture_ref(t).image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer->handle, 1, &region);
        submit();
        check(vkQueueWaitIdle(queue_), "waiting for the GPU");
        std::memcpy(out.data(), buffer->mapped, out.size());
        return out;
    }

    TexturePtr acquire_backbuffer() override {
        if (!surface_) return nullptr;
        const Vec3i size = surface_info_.framebuffer_size();
        if (size.x < 1 || size.y < 1) return nullptr;
        if (!swapchain_ || size != swapchain_size_) create_swapchain(size);
        Frame& f = frame();
        VkResult r = vkAcquireNextImageKHR(device_, swapchain_, UINT64_MAX, f.acquired, VK_NULL_HANDLE, &image_index_);
        if (r == VK_ERROR_OUT_OF_DATE_KHR) {
            create_swapchain(size);
            r = vkAcquireNextImageKHR(device_, swapchain_, UINT64_MAX, f.acquired, VK_NULL_HANDLE, &image_index_);
        }
        if (r != VK_SUBOPTIMAL_KHR) check(r, "acquiring a window image");
        texture_ref(backbuffers_[image_index_]).layout = VK_IMAGE_LAYOUT_UNDEFINED;
        acquired_ = true;
        return backbuffers_[image_index_];
    }
    Format backbuffer_format() const override { return Format::BGRA8; }

    void present() override {
        if (!acquired_) return submit();
        transition(frame(), texture_ref(backbuffers_[image_index_]), VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        submit_frame(true);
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
                if (score > best) best = score, physical_ = d, family_ = i;
                break;
            }
        }
        if (best < 0) throw GpuError("no GPU with Vulkan 1.3 support");
        vkGetPhysicalDeviceMemoryProperties(physical_, &memory_);
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(physical_, &p);
        uniform_alignment_ = std::max<VkDeviceSize>(p.limits.minUniformBufferOffsetAlignment, 16);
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

    void create_samplers() {
        auto info = tagged<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
        info.addressModeU = info.addressModeV = info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        check(vkCreateSampler(device_, &info, nullptr, &nearest_), "creating a sampler");
        info.minFilter = info.magFilter = VK_FILTER_LINEAR;
        check(vkCreateSampler(device_, &info, nullptr, &linear_), "creating a sampler");
    }

    void create_frames() {
        VkDescriptorSetLayoutBinding uniform{0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        auto layout = tagged<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
        layout.bindingCount = 1;
        layout.pBindings = &uniform;
        check(vkCreateDescriptorSetLayout(device_, &layout, nullptr, &uniform_layout_), "creating a descriptor layout");
        for (Frame& f : frames_) {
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
            const std::array sizes{VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kSetsPerFrame * 2},
                                   VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, kSetsPerFrame}};
            auto descriptors = tagged<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
            descriptors.maxSets = kSetsPerFrame;
            descriptors.poolSizeCount = static_cast<uint32_t>(sizes.size());
            descriptors.pPoolSizes = sizes.data();
            check(vkCreateDescriptorPool(device_, &descriptors, nullptr, &f.descriptors), "creating a descriptor pool");
            f.uniforms = create_buffer(kUniformBytes, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
        }
    }

    VkSemaphore create_semaphore() {
        auto info = tagged<VkSemaphoreCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
        VkSemaphore s = VK_NULL_HANDLE;
        check(vkCreateSemaphore(device_, &info, nullptr, &s), "creating a semaphore");
        return s;
    }

    VkDeviceMemory allocate(const VkMemoryRequirements& needs, VkMemoryPropertyFlags wanted) {
        for (uint32_t i = 0; i < memory_.memoryTypeCount; ++i) {
            if (!(needs.memoryTypeBits & (1u << i)) || (memory_.memoryTypes[i].propertyFlags & wanted) != wanted) continue;
            VkMemoryAllocateInfo info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, needs.size, i};
            VkDeviceMemory memory = VK_NULL_HANDLE;
            check(vkAllocateMemory(device_, &info, nullptr, &memory), "allocating GPU memory");
            return memory;
        }
        throw GpuError("no suitable GPU memory type");
    }

    BufferPtr create_buffer(VkDeviceSize size, VkBufferUsageFlags usage) {
        auto b = std::make_shared<Buffer>(device_);
        auto info = tagged<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
        info.size = size;
        info.usage = usage;
        check(vkCreateBuffer(device_, &info, nullptr, &b->handle), "creating a buffer");
        VkMemoryRequirements needs;
        vkGetBufferMemoryRequirements(device_, b->handle, &needs);
        b->memory = allocate(needs, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        check(vkBindBufferMemory(device_, b->handle, b->memory, 0), "binding buffer memory");
        check(vkMapMemory(device_, b->memory, 0, VK_WHOLE_SIZE, 0, &b->mapped), "mapping a buffer");
        return b;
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

    // Opens the current frame's command buffer, waiting for its previous use to finish.
    Frame& frame() {
        Frame& f = frames_[frame_index_];
        if (recording_) return f;
        check(vkWaitForFences(device_, 1, &f.done, VK_TRUE, UINT64_MAX), "waiting for a frame");
        f.in_use.clear();
        f.uniform_used = 0;
        check(vkResetCommandPool(device_, f.pool, 0), "resetting commands");
        check(vkResetDescriptorPool(device_, f.descriptors, 0), "resetting descriptors");
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
        check(vkBeginCommandBuffer(f.commands, &begin), "starting commands");
        recording_ = true;
        return f;
    }

    void submit_frame(bool presenting) {
        if (!recording_) return;
        Frame& f = frames_[frame_index_];
        check(vkEndCommandBuffer(f.commands), "ending commands");
        check(vkResetFences(device_, 1, &f.done), "resetting a fence");
        VkCommandBufferSubmitInfo commands{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, nullptr, f.commands, 0};
        auto wait = tagged<VkSemaphoreSubmitInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO);
        wait.semaphore = f.acquired;
        wait.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        VkSemaphoreSubmitInfo signal = wait;
        auto info = tagged<VkSubmitInfo2>(VK_STRUCTURE_TYPE_SUBMIT_INFO_2);
        info.commandBufferInfoCount = 1;
        info.pCommandBufferInfos = &commands;
        if (presenting) {
            signal.semaphore = rendered_[image_index_];
            info.waitSemaphoreInfoCount = info.signalSemaphoreInfoCount = 1;
            info.pWaitSemaphoreInfos = &wait;
            info.pSignalSemaphoreInfos = &signal;
        }
        check(vkQueueSubmit2(queue_, 1, &info, f.done), "submitting");
        recording_ = false;
        frame_index_ = (frame_index_ + 1) % kFramesInFlight;
    }

    void transition(Frame& f, VulkanTexture& t, VkImageLayout layout) {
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

    void use(Frame& f, const TexturePtr& t, VkImageLayout layout) {
        f.in_use.push_back(t);
        if (texture_ref(t).layout != layout) transition(f, texture_ref(t), layout);
    }

    void begin_pass(Frame& f, std::span<const TexturePtr> targets, VkAttachmentLoadOp load) {
        std::vector<VkRenderingAttachmentInfo> attachments;
        for (const TexturePtr& t : targets) {
            f.in_use.push_back(t);
            transition(f, texture_ref(t), VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            auto a = tagged<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
            a.imageView = texture_ref(t).view;
            a.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            a.loadOp = load;
            a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            attachments.push_back(a);
        }
        const VkExtent3D e = extent_of(targets.front()->desc().size);
        const VkRect2D area{{0, 0}, {e.width, e.height}};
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

    VkDescriptorSet allocate_set(Frame& f, VkDescriptorSetLayout layout) {
        VkDescriptorSetAllocateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, f.descriptors, 1, &layout};
        VkDescriptorSet set = VK_NULL_HANDLE;
        check(vkAllocateDescriptorSets(device_, &info, &set), "allocating descriptors");
        return set;
    }

    VkDescriptorSet texture_set(Frame& f, const VulkanPipeline& p, std::span<const TexturePtr> inputs, VkSampler sampler) {
        const VkDescriptorSet set = allocate_set(f, p.textures);
        std::vector<VkDescriptorImageInfo> images;
        for (const TexturePtr& t : inputs) images.push_back({sampler, texture_ref(t).view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        auto write = tagged<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        write.dstSet = set;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.descriptorCount = static_cast<uint32_t>(images.size());
        write.pImageInfo = images.data();
        vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
        return set;
    }

    void bind(Frame& f, const VulkanPipeline& p, VkDescriptorSet textures, std::span<const std::byte> uniforms) {
        const VkDeviceSize size = std::max<VkDeviceSize>(uniforms.size(), 16);
        if (f.uniform_used + size > kUniformBytes) throw GpuError("too many draws in one submission");
        const auto offset = static_cast<uint32_t>(f.uniform_used);
        std::memcpy(static_cast<std::byte*>(f.uniforms->mapped) + offset, uniforms.data(), uniforms.size());
        f.uniform_used += (size + uniform_alignment_ - 1) / uniform_alignment_ * uniform_alignment_;
        const VkDescriptorSet set = allocate_set(f, uniform_layout_);
        const VkDescriptorBufferInfo buffer{f.uniforms->handle, 0, size};
        auto write = tagged<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        write.dstSet = set;
        write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
        write.descriptorCount = 1;
        write.pBufferInfo = &buffer;
        vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
        const std::array sets{textures, set};
        vkCmdBindDescriptorSets(f.commands, VK_PIPELINE_BIND_POINT_GRAPHICS, p.layout, 0, static_cast<uint32_t>(sets.size()), sets.data(), 1, &offset);
    }

    void create_swapchain(Vec3i size) {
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
        for (Frame& f : frames_) std::erase_if(f.in_use, [](const std::shared_ptr<void>&) { return true; });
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
    uint32_t family_ = 0;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue queue_ = VK_NULL_HANDLE;
    VkSampler nearest_ = VK_NULL_HANDLE, linear_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout uniform_layout_ = VK_NULL_HANDLE;
    std::array<Frame, kFramesInFlight> frames_;
    uint32_t frame_index_ = 0;
    bool recording_ = false;
    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    Vec3i swapchain_size_{};
    std::vector<TexturePtr> backbuffers_;
    std::vector<VkSemaphore> rendered_;
    uint32_t image_index_ = 0;
    bool acquired_ = false;
};

}  // namespace

std::unique_ptr<Device> create_vulkan_device(const VulkanSurface& surface) { return std::make_unique<VulkanDevice>(surface); }

}  // namespace vxl::gpu
