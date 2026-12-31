#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

#include <algorithm>
#include <map>
#include <mutex>
#include <string>

#include "core/errors.hpp"
#include "gpu/gpu.hpp"

namespace vxl::gpu {
namespace {

// Of every Mac, and of iPhones and iPads since 2015.
constexpr int kLongestFlat = 16384, kLongestVolume = 2048;
constexpr NSUInteger kVertexBufferSlot = 1;

MTLPixelFormat pixel_format(Format f) {
    switch (f) {
        case Format::R32Uint: return MTLPixelFormatR32Uint;
        case Format::RG8Uint: return MTLPixelFormatRG8Uint;
        case Format::RGBA8: return MTLPixelFormatRGBA8Unorm;
        case Format::BGRA8: return MTLPixelFormatBGRA8Unorm;
        case Format::RGBA32F: return MTLPixelFormatRGBA32Float;
    }
    throw GpuError("unknown texture format");
}

MTLSize metal_size(Vec3i v) { return MTLSizeMake(static_cast<NSUInteger>(v.x), static_cast<NSUInteger>(v.y), static_cast<NSUInteger>(v.z)); }

struct MetalTexture final : Texture {
    MetalTexture(const TextureDesc& d, id<MTLTexture> t) : Texture(d), handle(t) {}
    id<MTLTexture> handle;
};
struct MetalPipeline final : Pipeline {
    explicit MetalPipeline(id<MTLRenderPipelineState> s) : state(s) {}
    id<MTLRenderPipelineState> state;
};

id<MTLTexture> handle_of(const TexturePtr& t) { return static_cast<const MetalTexture&>(*t).handle; }

class MetalDevice final : public Device {
public:
    explicit MetalDevice(CAMetalLayer* layer) : layer_(layer) {
        device_ = MTLCreateSystemDefaultDevice();
        if (!device_) throw GpuError("no Metal device");
        queue_ = [device_ newCommandQueue];
        free_ = dispatch_semaphore_create(kSubmissionsInFlight);
        if (layer_) {
            layer_.device = device_;
            layer_.pixelFormat = MTLPixelFormatBGRA8Unorm;
            layer_.framebufferOnly = YES;
            // Without a color space, wide-gamut screens show palette colors too saturated.
            CGColorSpaceRef srgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
            layer_.colorspace = srgb;
            CGColorSpaceRelease(srgb);
        }
        MTLSamplerDescriptor* s = [MTLSamplerDescriptor new];
        nearest_ = [device_ newSamplerStateWithDescriptor:s];
        s.minFilter = s.magFilter = MTLSamplerMinMagFilterLinear;
        linear_ = [device_ newSamplerStateWithDescriptor:s];
    }

    ~MetalDevice() override {
        submit();
        [last_ waitUntilCompleted];
    }

    TexturePtr create_texture(const TextureDesc& d) override {
        require_fitting(d, kLongestFlat, kLongestVolume);
        MTLTextureDescriptor* t = [MTLTextureDescriptor new];
        t.textureType = d.volume ? MTLTextureType3D : MTLTextureType2D;
        t.pixelFormat = pixel_format(d.format);
        t.width = static_cast<NSUInteger>(d.size.x);
        t.height = static_cast<NSUInteger>(d.size.y);
        t.depth = d.volume ? static_cast<NSUInteger>(d.size.z) : 1;
        t.storageMode = MTLStorageModePrivate;
        t.usage = MTLTextureUsageShaderRead | (d.target ? MTLTextureUsageRenderTarget : MTLTextureUsageUnknown);
        id<MTLTexture> handle = [device_ newTextureWithDescriptor:t];
        if (!handle) throw GpuError("cannot create a " + std::to_string(d.size.x) + "x" + std::to_string(d.size.y) + "x" + std::to_string(d.size.z) + " texture");
        return std::make_shared<MetalTexture>(d, handle);
    }

    PipelinePtr create_fullscreen_pipeline(const PipelineDesc& d) override { return pipeline_from(descriptor(d)); }

    PipelinePtr create_ui_pipeline(const PipelineDesc& d) override {
        MTLRenderPipelineDescriptor* p = descriptor(d);
        MTLVertexDescriptor* v = [MTLVertexDescriptor vertexDescriptor];
        const MTLVertexFormat formats[] = {MTLVertexFormatFloat2, MTLVertexFormatFloat2, MTLVertexFormatUChar4Normalized};
        const NSUInteger offsets[] = {offsetof(UiVertex, x), offsetof(UiVertex, u), offsetof(UiVertex, color)};
        for (NSUInteger i = 0; i < 3; ++i) {
            v.attributes[i].format = formats[i];
            v.attributes[i].offset = offsets[i];
            v.attributes[i].bufferIndex = kVertexBufferSlot;
        }
        v.layouts[kVertexBufferSlot].stride = sizeof(UiVertex);
        p.vertexDescriptor = v;
        MTLRenderPipelineColorAttachmentDescriptor* c = p.colorAttachments[0];
        c.blendingEnabled = YES;
        c.sourceRGBBlendFactor = MTLBlendFactorSourceAlpha;
        c.destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
        c.sourceAlphaBlendFactor = MTLBlendFactorOne;
        c.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
        return pipeline_from(p);
    }

    void upload(const TexturePtr& t, std::span<const TexelBlock> blocks) override {
        @autoreleasepool {
            const size_t bytes = upload_size(t->desc(), blocks);
            id<MTLBuffer> staging = [device_ newBufferWithLength:bytes options:MTLResourceStorageModeShared | MTLResourceCPUCacheModeWriteCombined];
            if (!staging) throw GpuError("cannot allocate an upload buffer");
            id<MTLBlitCommandEncoder> blit = [commands() blitCommandEncoder];
            size_t offset = 0;
            for (const TexelBlock& b : blocks) {
                std::memcpy(static_cast<std::byte*>(staging.contents) + offset, b.texels.data(), b.texels.size());
                const size_t row = static_cast<size_t>(b.size.x) * bytes_per_texel(t->desc().format);
                const MTLSize at = metal_size(b.origin);
                [blit copyFromBuffer:staging sourceOffset:offset sourceBytesPerRow:row sourceBytesPerImage:row * static_cast<size_t>(b.size.y) sourceSize:metal_size(b.size)
                           toTexture:handle_of(t) destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(at.width, at.height, at.depth)];
                offset += b.texels.size();
            }
            [blit endEncoding];
        }
    }

    void draw_fullscreen(std::span<const TexturePtr> targets, const Pipeline& pipeline, std::span<const TexturePtr> inputs,
                         std::span<const std::byte> uniforms, std::optional<Rows> rows) override {
        @autoreleasepool {
            MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
            for (size_t i = 0; i < targets.size(); ++i) {
                pass.colorAttachments[i].texture = handle_of(targets[i]);
                pass.colorAttachments[i].loadAction = rows ? MTLLoadActionLoad : MTLLoadActionDontCare;
                pass.colorAttachments[i].storeAction = MTLStoreActionStore;
            }
            id<MTLRenderCommandEncoder> e = [commands() renderCommandEncoderWithDescriptor:pass];
            [e setRenderPipelineState:static_cast<const MetalPipeline&>(pipeline).state];
            if (rows) [e setScissorRect:MTLScissorRect{0, static_cast<NSUInteger>(rows->first), static_cast<NSUInteger>(targets.front()->desc().size.x), static_cast<NSUInteger>(rows->count)}];
            for (size_t i = 0; i < inputs.size(); ++i) {
                [e setFragmentTexture:handle_of(inputs[i]) atIndex:i];
                [e setFragmentSamplerState:nearest_ atIndex:i];
            }
            if (!uniforms.empty()) [e setFragmentBytes:uniforms.data() length:uniforms.size() atIndex:0];
            [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
            [e endEncoding];
        }
    }

    void draw_ui(const TexturePtr& target, const Pipeline& pipeline, const UiDraw& d) override {
        @autoreleasepool {
            MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
            pass.colorAttachments[0].texture = handle_of(target);
            pass.colorAttachments[0].loadAction = MTLLoadActionClear;
            pass.colorAttachments[0].clearColor = MTLClearColorMake(d.background[0], d.background[1], d.background[2], d.background[3]);
            pass.colorAttachments[0].storeAction = MTLStoreActionStore;
            id<MTLBuffer> vertices = [device_ newBufferWithBytes:d.vertices.data() length:d.vertices.size() * sizeof(UiVertex) options:MTLResourceStorageModeShared];
            id<MTLBuffer> indices = [device_ newBufferWithBytes:d.indices.data() length:d.indices.size() * sizeof(uint16_t) options:MTLResourceStorageModeShared];
            id<MTLRenderCommandEncoder> e = [commands() renderCommandEncoderWithDescriptor:pass];
            [e setRenderPipelineState:static_cast<const MetalPipeline&>(pipeline).state];
            const float extent[4] = {d.width, d.height, 0.0f, 0.0f};
            [e setVertexBytes:extent length:sizeof extent atIndex:0];
            [e setVertexBuffer:vertices offset:0 atIndex:kVertexBufferSlot];
            [e setFragmentSamplerState:linear_ atIndex:0];
            for (const UiCommand& c : d.commands) {
                [e setScissorRect:MTLScissorRect{static_cast<NSUInteger>(c.clip_x), static_cast<NSUInteger>(c.clip_y), static_cast<NSUInteger>(c.clip_w), static_cast<NSUInteger>(c.clip_h)}];
                [e setFragmentTexture:handle_of(c.texture) atIndex:0];
                [e drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:c.index_count indexType:MTLIndexTypeUInt16 indexBuffer:indices
                       indexBufferOffset:c.first_index * sizeof(uint16_t) instanceCount:1 baseVertex:c.vertex_offset baseInstance:0];
            }
            [e endEncoding];
        }
    }

    WorkTime submit() override {
        const auto time = std::make_shared<std::atomic<double>>(0.0);
        if (!commands_) return time;
        dispatch_semaphore_t free = free_;
        const std::shared_ptr<Report> report = report_;
        [commands_ addCompletedHandler:^(id<MTLCommandBuffer> done) {
            {
                const std::scoped_lock alone(report->lock);
                if (NSError* error = done.error) {
                    report->failure = error.localizedDescription.UTF8String;
                } else {
                    // Submissions overlap, so count from the end of the previous one.
                    *time = std::max(done.GPUEndTime - std::max(done.GPUStartTime, report->end), 1e-9);
                    report->end = std::max(report->end, done.GPUEndTime);
                }
            }
            dispatch_semaphore_signal(free);
        }];
        [commands_ commit];
        last_ = commands_;
        commands_ = nil;
        return time;
    }

    std::vector<std::byte> read_back(const TexturePtr& t) override {
        @autoreleasepool {
            const TextureDesc& d = t->desc();
            const size_t row = static_cast<size_t>(d.size.x) * bytes_per_texel(d.format);
            std::vector<std::byte> out(texture_bytes(d));
            id<MTLBuffer> buffer = [device_ newBufferWithLength:out.size() options:MTLResourceStorageModeShared];
            if (!buffer) throw GpuError("cannot allocate a readback buffer");
            id<MTLBlitCommandEncoder> blit = [commands() blitCommandEncoder];
            [blit copyFromTexture:handle_of(t) sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:metal_size(d.size)
                         toBuffer:buffer destinationOffset:0 destinationBytesPerRow:row destinationBytesPerImage:row * static_cast<size_t>(d.size.y)];
            [blit endEncoding];
            submit();
            [last_ waitUntilCompleted];
            check();
            std::memcpy(out.data(), buffer.contents, out.size());
            return out;
        }
    }

    TexturePtr acquire_backbuffer(Vec3i window_pixels) override {
        if (!layer_ || window_pixels.x < 1 || window_pixels.y < 1) return nullptr;
        @autoreleasepool {
            const CGSize size = CGSizeMake(window_pixels.x, window_pixels.y);
            if (!CGSizeEqualToSize(layer_.drawableSize, size)) layer_.drawableSize = size;
            drawable_ = [layer_ nextDrawable];
            if (!drawable_) return nullptr;
            id<MTLTexture> t = drawable_.texture;
            const TextureDesc d{{static_cast<int>(t.width), static_cast<int>(t.height), 1}, Format::BGRA8, false, true};
            return std::make_shared<MetalTexture>(d, t);
        }
    }
    Format backbuffer_format() const override { return Format::BGRA8; }

    void present() override {
        @autoreleasepool {
            if (drawable_) [commands() presentDrawable:drawable_];
            drawable_ = nil;
            submit();
        }
    }

private:
    // Shared with completion handlers, which run on other threads.
    struct Report {
        std::mutex lock;
        double end = 0.0;
        std::optional<std::string> failure;  // not reported yet
    };

    std::optional<std::string> take_failure() {
        const std::scoped_lock alone(report_->lock);
        return std::exchange(report_->failure, std::nullopt);
    }

    void check() {
        const std::optional<std::string> failure = take_failure();
        if (!failure) return;
        // What was sent since then may have failed with it, which is no news.
        [last_ waitUntilCompleted];
        take_failure();
        ++failures_;
        throw GpuError("Metal command failed: " + *failure);
    }

    id<MTLCommandBuffer> commands() {
        if (!commands_) {
            check();
            dispatch_semaphore_wait(free_, DISPATCH_TIME_FOREVER);
            commands_ = [queue_ commandBuffer];
        }
        return commands_;
    }

    id<MTLFunction> function(std::string_view source) {
        if (const auto known = functions_.find(source.data()); known != functions_.end()) return known->second;
        NSError* error = nil;
        NSString* text = [[NSString alloc] initWithBytes:source.data() length:source.size() encoding:NSUTF8StringEncoding];
        id<MTLLibrary> library = [device_ newLibraryWithSource:text options:nil error:&error];
        if (!library) throw GpuError(std::string("shader does not compile: ") + error.localizedDescription.UTF8String);
        return functions_[source.data()] = [library newFunctionWithName:@"main0"];
    }

    MTLRenderPipelineDescriptor* descriptor(const PipelineDesc& d) {
        MTLRenderPipelineDescriptor* p = [MTLRenderPipelineDescriptor new];
        p.vertexFunction = function(d.vertex.msl);
        p.fragmentFunction = function(d.fragment.msl);
        for (size_t i = 0; i < d.targets.size(); ++i) p.colorAttachments[i].pixelFormat = pixel_format(d.targets[i]);
        return p;
    }

    PipelinePtr pipeline_from(MTLRenderPipelineDescriptor* p) {
        NSError* error = nil;
        id<MTLRenderPipelineState> state = [device_ newRenderPipelineStateWithDescriptor:p error:&error];
        if (!state) throw GpuError(std::string("cannot create a pipeline: ") + error.localizedDescription.UTF8String);
        return std::make_shared<MetalPipeline>(state);
    }

    CAMetalLayer* layer_;
    id<MTLDevice> device_;
    id<MTLCommandQueue> queue_;
    id<MTLCommandBuffer> commands_;
    id<MTLCommandBuffer> last_;
    id<CAMetalDrawable> drawable_;
    id<MTLSamplerState> nearest_;
    id<MTLSamplerState> linear_;
    dispatch_semaphore_t free_;
    std::shared_ptr<Report> report_ = std::make_shared<Report>();
    std::map<const char*, id<MTLFunction>> functions_;  // by source text, which is part of the program
};

}  // namespace

std::unique_ptr<Device> create_metal_device(const MetalSurface& surface) {
    return std::make_unique<MetalDevice>((__bridge CAMetalLayer*)surface.layer);
}

}  // namespace vxl::gpu
