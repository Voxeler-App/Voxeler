#define NOMINMAX
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_3.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>

#include "core/errors.hpp"
#include "gpu/gpu.hpp"

namespace vxl::gpu {
namespace {

using Microsoft::WRL::ComPtr;

constexpr UINT kUniformBytes = 1024;  // more than any pass uses
constexpr UINT kSwapchainFlags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
constexpr DWORD kLongestWait = 1000;  // milliseconds

void check(HRESULT result, const char* what) {
    if (SUCCEEDED(result)) return;
    std::array<char, 16> code{};
    std::snprintf(code.data(), code.size(), "%08lX", static_cast<unsigned long>(result));
    throw GpuError(std::string(what) + " failed with HRESULT " + code.data());
}

DXGI_FORMAT pixel_format(Format f) {
    switch (f) {
        case Format::R32Uint: return DXGI_FORMAT_R32_UINT;
        case Format::RG8Uint: return DXGI_FORMAT_R8G8_UINT;
        case Format::RGBA8: return DXGI_FORMAT_R8G8B8A8_UNORM;
        case Format::BGRA8: return DXGI_FORMAT_B8G8R8A8_UNORM;
        case Format::RGBA32F: return DXGI_FORMAT_R32G32B32A32_FLOAT;
    }
    throw GpuError("unknown texture format");
}

class Event {
public:
    explicit Event(HANDLE h) : handle_(h) {
        if (!handle_) throw GpuError("cannot create an event");
    }
    Event(const Event&) = delete;
    Event& operator=(const Event&) = delete;
    ~Event() { CloseHandle(handle_); }
    HANDLE get() const { return handle_; }

private:
    HANDLE handle_;
};

struct Direct3DTexture final : Texture {
    using Texture::Texture;
    ComPtr<ID3D11Resource> handle;
    ComPtr<ID3D11ShaderResourceView> view;
    ComPtr<ID3D11RenderTargetView> target;
};

struct Direct3DPipeline final : Pipeline {
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> fragment;
    ComPtr<ID3D11InputLayout> input;
    ComPtr<ID3D11BlendState> blend;
};

Direct3DTexture& texture_ref(const TexturePtr& t) { return static_cast<Direct3DTexture&>(*t); }

// What follows one submission until the GPU is done with it.
struct Slot {
    Event done{CreateEventW(nullptr, FALSE, TRUE, nullptr)};
    ComPtr<ID3D11Query> clock, start, end;
    std::shared_ptr<std::atomic<double>> work_time;
};

class Direct3DDevice final : public Device {
public:
    explicit Direct3DDevice(HWND window) {
        create_device();
        if (window) create_swapchain(window);
        create_states();
        for (Slot& s : slots_) {
            s.clock = create_query(D3D11_QUERY_TIMESTAMP_DISJOINT);
            s.start = create_query(D3D11_QUERY_TIMESTAMP);
            s.end = create_query(D3D11_QUERY_TIMESTAMP);
        }
    }

    TexturePtr create_texture(const TextureDesc& d) override {
        require_fitting(d, D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION, D3D11_REQ_TEXTURE3D_U_V_OR_W_DIMENSION);
        auto t = std::make_shared<Direct3DTexture>(d);
        const auto width = static_cast<UINT>(d.size.x), height = static_cast<UINT>(d.size.y), depth = static_cast<UINT>(d.size.z);
        const UINT use = D3D11_BIND_SHADER_RESOURCE | (d.target ? UINT{D3D11_BIND_RENDER_TARGET} : 0u);
        if (d.volume) {
            const D3D11_TEXTURE3D_DESC info{width, height, depth, 1, pixel_format(d.format), D3D11_USAGE_DEFAULT, use, 0, 0};
            ComPtr<ID3D11Texture3D> volume;
            check(device_->CreateTexture3D(&info, nullptr, &volume), "creating a texture");
            t->handle = volume;
        } else {
            t->handle = create_flat(d, D3D11_USAGE_DEFAULT, use, 0);
        }
        check(device_->CreateShaderResourceView(t->handle.Get(), nullptr, &t->view), "creating a texture view");
        if (d.target) check(device_->CreateRenderTargetView(t->handle.Get(), nullptr, &t->target), "creating a texture view");
        return t;
    }

    PipelinePtr create_fullscreen_pipeline(const PipelineDesc& d) override { return create_pipeline(d); }

    PipelinePtr create_ui_pipeline(const PipelineDesc& d) override {
        const auto p = create_pipeline(d);
        // The shader translator names all inputs this way.
        const std::array elements{D3D11_INPUT_ELEMENT_DESC{"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(UiVertex, x), D3D11_INPUT_PER_VERTEX_DATA, 0},
                                  D3D11_INPUT_ELEMENT_DESC{"TEXCOORD", 1, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(UiVertex, u), D3D11_INPUT_PER_VERTEX_DATA, 0},
                                  D3D11_INPUT_ELEMENT_DESC{"TEXCOORD", 2, DXGI_FORMAT_R8G8B8A8_UNORM, 0, offsetof(UiVertex, color), D3D11_INPUT_PER_VERTEX_DATA, 0}};
        check(device_->CreateInputLayout(elements.data(), static_cast<UINT>(elements.size()), d.vertex.dxbc.data(), d.vertex.dxbc.size_bytes(), &p->input), "creating a vertex layout");
        D3D11_BLEND_DESC blend{};
        blend.RenderTarget[0] = {TRUE, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD,
                                 D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL};
        check(device_->CreateBlendState(&blend, &p->blend), "creating a blend state");
        return p;
    }

    void upload(const TexturePtr& t, std::span<const TexelBlock> blocks) override {
        upload_size(t->desc(), blocks);
        begin_work();
        for (const TexelBlock& b : blocks) {
            const Vec3i end = b.origin + b.size;
            const D3D11_BOX box{static_cast<UINT>(b.origin.x), static_cast<UINT>(b.origin.y), static_cast<UINT>(b.origin.z), static_cast<UINT>(end.x), static_cast<UINT>(end.y), static_cast<UINT>(end.z)};
            const UINT row = static_cast<UINT>(b.size.x) * static_cast<UINT>(bytes_per_texel(t->desc().format));
            context_->UpdateSubresource(texture_ref(t).handle.Get(), 0, &box, b.texels.data(), row, row * static_cast<UINT>(b.size.y));
        }
    }

    void draw_fullscreen(std::span<const TexturePtr> targets, const Pipeline& pipeline, std::span<const TexturePtr> inputs,
                         std::span<const std::byte> uniforms, std::optional<Rows> rows) override {
        begin_pass(targets, static_cast<const Direct3DPipeline&>(pipeline), uniforms);
        const Vec3i size = targets.front()->desc().size;
        const D3D11_RECT area{0, rows ? rows->first : 0, size.x, rows ? rows->first + rows->count : size.y};
        context_->RSSetScissorRects(1, &area);
        for (UINT i = 0; i < inputs.size(); ++i) {
            context_->PSSetShaderResources(i, 1, texture_ref(inputs[i]).view.GetAddressOf());
            context_->PSSetSamplers(i, 1, nearest_.GetAddressOf());
        }
        context_->Draw(3, 0);
    }

    void draw_ui(const TexturePtr& target, const Pipeline& pipeline, const UiDraw& d) override {
        begin_pass(std::span(&target, 1), static_cast<const Direct3DPipeline&>(pipeline), bytes_of(std::array<float, 4>{d.width, d.height, 0.0f, 0.0f}));
        context_->ClearRenderTargetView(texture_ref(target).target.Get(), d.background.data());
        if (d.vertices.empty() || d.indices.empty()) return;
        const ComPtr<ID3D11Buffer> vertices = create_geometry(std::as_bytes(std::span(d.vertices)), D3D11_BIND_VERTEX_BUFFER);
        const ComPtr<ID3D11Buffer> indices = create_geometry(std::as_bytes(std::span(d.indices)), D3D11_BIND_INDEX_BUFFER);
        const UINT stride = sizeof(UiVertex), offset = 0;
        context_->IASetVertexBuffers(0, 1, vertices.GetAddressOf(), &stride, &offset);
        context_->IASetIndexBuffer(indices.Get(), DXGI_FORMAT_R16_UINT, 0);
        context_->PSSetSamplers(0, 1, linear_.GetAddressOf());
        for (const UiCommand& c : d.commands) {
            const D3D11_RECT clip{c.clip_x, c.clip_y, c.clip_x + c.clip_w, c.clip_y + c.clip_h};
            context_->RSSetScissorRects(1, &clip);
            context_->PSSetShaderResources(0, 1, texture_ref(c.texture).view.GetAddressOf());
            context_->DrawIndexed(c.index_count, c.first_index, c.vertex_offset);
        }
    }

    WorkTime submit() override {
        const auto time = std::make_shared<std::atomic<double>>(0.0);
        if (!recording_) return time;
        Slot& s = slots_[slot_index_];
        context_->End(s.end.Get());
        context_->End(s.clock.Get());
        s.work_time = time;
        // Also sends the work.
        check_alive(timing_->EnqueueSetEvent(s.done.get()), "submitting");
        recording_ = false;
        slot_index_ = (slot_index_ + 1) % kSubmissionsInFlight;
        return time;
    }

    std::vector<std::byte> read_back(const TexturePtr& t) override {
        const TextureDesc& d = t->desc();
        const ComPtr<ID3D11Resource> copy = create_flat(d, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ);
        begin_work();
        context_->CopyResource(copy.Get(), texture_ref(t).handle.Get());
        submit();
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check_alive(context_->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &mapped), "reading a texture");
        std::vector<std::byte> out(texture_bytes(d));
        const size_t row = static_cast<size_t>(d.size.x) * bytes_per_texel(d.format);
        for (size_t y = 0; y < static_cast<size_t>(d.size.y); ++y) std::memcpy(out.data() + y * row, static_cast<const std::byte*>(mapped.pData) + y * mapped.RowPitch, row);
        context_->Unmap(copy.Get(), 0);
        return out;
    }

    TexturePtr acquire_backbuffer(Vec3i window_pixels) override {
        if (!swapchain_ || window_pixels.x < 1 || window_pixels.y < 1) return nullptr;
        if (!backbuffer_ || backbuffer_->desc().size != window_pixels) resize_swapchain(window_pixels);
        // Ends by itself too, as nothing is shown while the screen is locked.
        WaitForSingleObject(frame_ready_->get(), kLongestWait);
        return backbuffer_;
    }
    Format backbuffer_format() const override { return Format::BGRA8; }

    void present() override {
        submit();
        if (swapchain_) check_alive(swapchain_->Present(1, 0), "presenting");
    }

private:
    void create_device() {
        const std::array levels{D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
        HRESULT result = E_FAIL;
        // The second one is part of Windows and draws without a graphics chip.
        for (const D3D_DRIVER_TYPE type : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) {
            result = D3D11CreateDevice(nullptr, type, nullptr, 0, levels.data(), static_cast<UINT>(levels.size()), D3D11_SDK_VERSION, &device_, nullptr, &context_);
            if (SUCCEEDED(result)) break;
        }
        check(result, "starting Direct3D 11");
        check(device_.As(&timing_), "starting Direct3D 11");
    }

    void create_swapchain(HWND window) {
        ComPtr<IDXGIAdapter> adapter;
        check(timing_->GetAdapter(&adapter), "finding the graphics chip");
        ComPtr<IDXGIFactory2> factory;
        check(adapter->GetParent(IID_PPV_ARGS(&factory)), "finding the graphics chip");
        DXGI_SWAP_CHAIN_DESC1 info{};
        info.Format = pixel_format(backbuffer_format());
        info.SampleDesc.Count = 1;
        info.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        info.BufferCount = 3;
        info.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        info.Flags = kSwapchainFlags;
        ComPtr<IDXGISwapChain1> swapchain;
        check(factory->CreateSwapChainForHwnd(device_.Get(), window, &info, nullptr, nullptr, &swapchain), "creating a swapchain");
        check(factory->MakeWindowAssociation(window, DXGI_MWA_NO_WINDOW_CHANGES | DXGI_MWA_NO_ALT_ENTER), "creating a swapchain");
        check(swapchain.As(&swapchain_), "creating a swapchain");
        check(swapchain_->SetMaximumFrameLatency(2), "creating a swapchain");
        frame_ready_.emplace(swapchain_->GetFrameLatencyWaitableObject());
    }

    void resize_swapchain(Vec3i size) {
        submit();
        // Nothing may refer to the old images.
        backbuffer_.reset();
        context_->ClearState();
        context_->Flush();
        check_alive(swapchain_->ResizeBuffers(0, static_cast<UINT>(size.x), static_cast<UINT>(size.y), DXGI_FORMAT_UNKNOWN, kSwapchainFlags), "resizing the swapchain");
        auto t = std::make_shared<Direct3DTexture>(TextureDesc{{size.x, size.y, 1}, backbuffer_format(), false, true});
        ComPtr<ID3D11Texture2D> image;
        check(swapchain_->GetBuffer(0, IID_PPV_ARGS(&image)), "reading the window image");
        t->handle = image;
        check(device_->CreateRenderTargetView(image.Get(), nullptr, &t->target), "creating a texture view");
        backbuffer_ = std::move(t);
    }

    void create_states() {
        D3D11_SAMPLER_DESC sampler{};
        sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
        check(device_->CreateSamplerState(&sampler, &nearest_), "creating a sampler");
        sampler.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        check(device_->CreateSamplerState(&sampler, &linear_), "creating a sampler");
        D3D11_RASTERIZER_DESC raster{};
        raster.FillMode = D3D11_FILL_SOLID;
        raster.CullMode = D3D11_CULL_NONE;
        raster.DepthClipEnable = raster.ScissorEnable = TRUE;
        check(device_->CreateRasterizerState(&raster, &raster_), "creating a rasterizer state");
        const D3D11_BUFFER_DESC uniforms{kUniformBytes, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
        check(device_->CreateBuffer(&uniforms, nullptr, &uniforms_), "creating a buffer");
    }

    ComPtr<ID3D11Query> create_query(D3D11_QUERY kind) {
        const D3D11_QUERY_DESC info{kind, 0};
        ComPtr<ID3D11Query> query;
        check(device_->CreateQuery(&info, &query), "creating a timer");
        return query;
    }

    ComPtr<ID3D11Resource> create_flat(const TextureDesc& d, D3D11_USAGE usage, UINT use, UINT access) {
        const D3D11_TEXTURE2D_DESC info{static_cast<UINT>(d.size.x), static_cast<UINT>(d.size.y), 1, 1, pixel_format(d.format), {1, 0}, usage, use, access, 0};
        ComPtr<ID3D11Texture2D> texture;
        check(device_->CreateTexture2D(&info, nullptr, &texture), "creating a texture");
        return texture;
    }

    ComPtr<ID3D11Buffer> create_geometry(std::span<const std::byte> content, UINT use) {
        const D3D11_BUFFER_DESC info{static_cast<UINT>(content.size()), D3D11_USAGE_IMMUTABLE, use, 0, 0, 0};
        const D3D11_SUBRESOURCE_DATA data{content.data(), 0, 0};
        ComPtr<ID3D11Buffer> buffer;
        check(device_->CreateBuffer(&info, &data, &buffer), "creating a buffer");
        return buffer;
    }

    std::shared_ptr<Direct3DPipeline> create_pipeline(const PipelineDesc& d) {
        auto p = std::make_shared<Direct3DPipeline>();
        check(device_->CreateVertexShader(d.vertex.dxbc.data(), d.vertex.dxbc.size_bytes(), nullptr, &p->vertex), "creating a shader");
        check(device_->CreatePixelShader(d.fragment.dxbc.data(), d.fragment.dxbc.size_bytes(), nullptr, &p->fragment), "creating a shader");
        return p;
    }

    // Only a lost device fails at this.
    void check_alive(HRESULT result, const char* what) {
        if (FAILED(device_->GetDeviceRemovedReason())) throw GpuError("the graphics chip stopped working. Voxeler has to be started again");
        check(result, what);
    }

    // Waits until the submission that last used this slot has finished.
    void begin_work() {
        if (recording_) return;
        Slot& s = slots_[slot_index_];
        do check_alive(S_OK, "waiting for the GPU");
        while (WaitForSingleObject(s.done.get(), kLongestWait) == WAIT_TIMEOUT);
        read_time(s);
        context_->Begin(s.clock.Get());
        context_->End(s.start.Get());
        recording_ = true;
    }

    void read_time(Slot& s) {
        const auto time = std::exchange(s.work_time, nullptr);
        if (!time) return;
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT clock{};
        UINT64 start = 0, end = 0;
        if (context_->GetData(s.clock.Get(), &clock, sizeof clock, 0) != S_OK || context_->GetData(s.start.Get(), &start, sizeof start, 0) != S_OK || context_->GetData(s.end.Get(), &end, sizeof end, 0) != S_OK) return;
        if (!clock.Disjoint && end >= start) *time = std::max(static_cast<double>(end - start) / static_cast<double>(clock.Frequency), 1e-9);
    }

    void begin_pass(std::span<const TexturePtr> targets, const Direct3DPipeline& p, std::span<const std::byte> uniforms) {
        if (uniforms.size() > kUniformBytes) throw GpuError("too many uniforms in one pass");
        begin_work();
        // A texture cannot be read while it is still bound as a target, nor the other way around.
        context_->ClearState();
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check_alive(context_->Map(uniforms_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped), "writing uniforms");
        if (!uniforms.empty()) std::memcpy(mapped.pData, uniforms.data(), uniforms.size());
        context_->Unmap(uniforms_.Get(), 0);
        std::vector<ID3D11RenderTargetView*> views;
        for (const TexturePtr& t : targets) views.push_back(texture_ref(t).target.Get());
        context_->OMSetRenderTargets(static_cast<UINT>(views.size()), views.data(), nullptr);
        context_->OMSetBlendState(p.blend.Get(), nullptr, D3D11_DEFAULT_SAMPLE_MASK);
        const Vec3i size = targets.front()->desc().size;
        const D3D11_VIEWPORT viewport{0.0f, 0.0f, static_cast<float>(size.x), static_cast<float>(size.y), 0.0f, 1.0f};
        context_->RSSetViewports(1, &viewport);
        context_->RSSetState(raster_.Get());
        context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context_->IASetInputLayout(p.input.Get());
        context_->VSSetShader(p.vertex.Get(), nullptr, 0);
        context_->PSSetShader(p.fragment.Get(), nullptr, 0);
        context_->VSSetConstantBuffers(0, 1, uniforms_.GetAddressOf());
        context_->PSSetConstantBuffers(0, 1, uniforms_.GetAddressOf());
    }

    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> context_;
    ComPtr<IDXGIDevice2> timing_;
    ComPtr<IDXGISwapChain2> swapchain_;
    std::optional<Event> frame_ready_;
    TexturePtr backbuffer_;
    ComPtr<ID3D11SamplerState> nearest_, linear_;
    ComPtr<ID3D11RasterizerState> raster_;
    ComPtr<ID3D11Buffer> uniforms_;
    std::array<Slot, kSubmissionsInFlight> slots_;
    size_t slot_index_ = 0;
    bool recording_ = false;
};

}  // namespace

std::unique_ptr<Device> create_direct3d_device(const Direct3DSurface& surface) { return std::make_unique<Direct3DDevice>(static_cast<HWND>(surface.window)); }

}  // namespace vxl::gpu
