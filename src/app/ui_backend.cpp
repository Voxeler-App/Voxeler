#include "ui_backend.hpp"

#include <algorithm>
#include <array>
#include <cstring>

#include <imgui_internal.h>

#include "generated/shaders.hpp"

namespace vxl {
namespace {

static_assert(sizeof(ImDrawVert) == sizeof(gpu::UiVertex) && sizeof(ImDrawIdx) == sizeof(uint16_t));

ImTextureID id_of(const gpu::TexturePtr& t) { return static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(t.get())); }

template <typename... Handlers>
struct Overloaded : Handlers... {
    using Handlers::operator()...;
};
template <typename... Handlers>
Overloaded(Handlers...) -> Overloaded<Handlers...>;

void add_modifiers(ImGuiIO& io, platform::Key key, bool down) {
    using platform::Key;
    if (key == Key::kLeftCtrl || key == Key::kRightCtrl) io.AddKeyEvent(ImGuiMod_Ctrl, down);
    if (key == Key::kLeftShift || key == Key::kRightShift) io.AddKeyEvent(ImGuiMod_Shift, down);
    if (key == Key::kLeftAlt || key == Key::kRightAlt) io.AddKeyEvent(ImGuiMod_Alt, down);
    if (key == Key::kLeftSuper || key == Key::kRightSuper) io.AddKeyEvent(ImGuiMod_Super, down);
}

}  // namespace

ImGuiKey imgui_key(platform::Key key) {
    switch (key) {
#define X(name) \
    case platform::Key::k##name: return ImGuiKey_##name;
        VOXELER_KEYS(X)
#undef X
    }
    return ImGuiKey_None;
}

UiBackend::UiBackend(gpu::Device& device, platform::Host& host) : device_(device), host_(host) {
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.BackendFlags |= ImGuiBackendFlags_HasMouseCursors;
    io.ConfigWindowsMoveFromTitleBarOnly = true;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset | ImGuiBackendFlags_RendererHasTextures;
    io.Fonts->AddFontDefaultVector();
    ImGuiPlatformIO& platform_io = ImGui::GetPlatformIO();
    platform_io.Platform_ClipboardUserData = this;
    platform_io.Platform_SetClipboardTextFn = [](ImGuiContext*, const char* text) {
        static_cast<UiBackend*>(ImGui::GetPlatformIO().Platform_ClipboardUserData)->host_.set_clipboard(text);
    };
    platform_io.Platform_GetClipboardTextFn = [](ImGuiContext*) -> const char* {
        auto* self = static_cast<UiBackend*>(ImGui::GetPlatformIO().Platform_ClipboardUserData);
        self->clipboard_ = self->host_.clipboard();
        return self->clipboard_.c_str();
    };
    pipeline_ = device.create_ui_pipeline({shaders::ui_vert, shaders::ui_frag, {device.backbuffer_format()}, 1});
}

UiBackend::~UiBackend() {
    for (ImTextureData* t : ImGui::GetPlatformIO().Textures) {
        t->SetTexID(ImTextureID_Invalid);
        t->SetStatus(ImTextureStatus_Destroyed);
    }
    ImGui::DestroyContext();
}

void UiBackend::forget_all() {
    for (ImTextureData* t : ImGui::GetPlatformIO().Textures) {
        if (t->WantDestroyNextFrame || (t->Status != ImTextureStatus_OK && t->Status != ImTextureStatus_WantUpdates)) continue;
        atlases_.erase(t->TexID);
        t->SetTexID(ImTextureID_Invalid);
        t->SetStatus(ImTextureStatus_WantCreate);
    }
}

void UiBackend::feed(const platform::Event& event) {
    ImGuiIO& io = ImGui::GetIO();
    std::visit(Overloaded{
                   [&](const platform::PointerMove& e) { io.AddMousePosEvent(e.x, e.y); },
                   [&](const platform::PointerButton& e) { io.AddMouseButtonEvent(e.button, e.down); },
                   [&](const platform::PointerLeave&) { io.AddMousePosEvent(-FLT_MAX, -FLT_MAX); },
                   [&](const platform::Wheel& e) { io.AddMouseWheelEvent(e.x, e.y); },
                   [&](const platform::KeyChange& e) {
                       add_modifiers(io, e.key, e.down);
                       io.AddKeyEvent(imgui_key(e.key), e.down);
                   },
                   [&](const platform::TextInput& e) { io.AddInputCharacter(e.codepoint); },
                   [&](const platform::FocusChange& e) { io.AddFocusEvent(e.focused); },
                   [](const platform::Pinch&) {},
                   [](const platform::FileDrop&) {},
                   [](const platform::QuitRequest&) {},
               },
               event);
}

void UiBackend::begin_frame(const platform::FrameInfo& info) {
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = {info.width, info.height};
    io.DisplayFramebufferScale = {info.scale, info.scale};
    io.DeltaTime = std::max(static_cast<float>(info.seconds), 1e-4f);
    scale_ = info.scale;
    ImGui::GetCurrentContext()->ConfigNavEnableTabbing = io.WantTextInput;
    shown_.clear();
    ImGui::NewFrame();
}

ImTextureID UiBackend::show(const gpu::TexturePtr& texture) {
    shown_[id_of(texture)] = texture;
    return id_of(texture);
}

void UiBackend::update_texture(ImTextureData& t) {
    if (t.Status == ImTextureStatus_WantCreate) {
        const gpu::TexturePtr texture = device_.create_texture({{t.Width, t.Height, 1}, gpu::Format::RGBA8});
        const size_t size = static_cast<size_t>(t.Width) * static_cast<size_t>(t.Height) * 4;
        device_.upload_all(texture, std::as_bytes(std::span(static_cast<const unsigned char*>(t.GetPixels()), size)));
        atlases_[id_of(texture)] = texture;
        t.SetTexID(id_of(texture));
        t.SetStatus(ImTextureStatus_OK);
    } else if (t.Status == ImTextureStatus_WantUpdates) {
        for (const ImTextureRect& r : t.Updates) {
            const size_t row = static_cast<size_t>(r.w) * 4;
            std::vector<std::byte> block(row * r.h);
            for (int y = 0; y < r.h; ++y) std::memcpy(block.data() + row * static_cast<size_t>(y), t.GetPixelsAt(r.x, r.y + y), row);
            device_.upload(atlases_.at(t.TexID), std::array{gpu::TexelBlock{{r.x, r.y, 0}, {r.w, r.h, 1}, block}});
        }
        t.SetStatus(ImTextureStatus_OK);
    } else if (t.Status == ImTextureStatus_WantDestroy && t.UnusedFrames > 0) {
        atlases_.erase(t.TexID);
        t.SetTexID(ImTextureID_Invalid);
        t.SetStatus(ImTextureStatus_Destroyed);
    }
}

void UiBackend::end_frame(const gpu::TexturePtr& target) {
    ImGui::Render();
    const ImDrawData& data = *ImGui::GetDrawData();
    if (data.Textures)
        for (ImTextureData* t : *data.Textures)
            if (t->Status != ImTextureStatus_OK) update_texture(*t);

    gpu::UiDraw& draw = draw_;
    draw.indices.clear();
    draw.commands.clear();
    draw.width = data.DisplaySize.x;
    draw.height = data.DisplaySize.y;
    draw.background = {0.11f, 0.118f, 0.137f, 1.0f};
    draw.vertices.resize(static_cast<size_t>(data.TotalVtxCount));
    draw.indices.reserve(static_cast<size_t>(data.TotalIdxCount));
    size_t vertex_base = 0;
    const Vec3i size = target->desc().size;
    for (const ImDrawList* list : data.CmdLists) {
        const size_t index_base = draw.indices.size();
        std::memcpy(draw.vertices.data() + vertex_base, list->VtxBuffer.Data, static_cast<size_t>(list->VtxBuffer.Size) * sizeof(ImDrawVert));
        draw.indices.insert(draw.indices.end(), list->IdxBuffer.begin(), list->IdxBuffer.end());
        for (const ImDrawCmd& c : list->CmdBuffer) {
            if (c.ElemCount == 0) continue;
            const int x0 = std::clamp(static_cast<int>(c.ClipRect.x * scale_), 0, size.x), y0 = std::clamp(static_cast<int>(c.ClipRect.y * scale_), 0, size.y);
            const int x1 = std::clamp(static_cast<int>(c.ClipRect.z * scale_), 0, size.x), y1 = std::clamp(static_cast<int>(c.ClipRect.w * scale_), 0, size.y);
            if (x1 <= x0 || y1 <= y0) continue;
            const ImTextureID id = c.GetTexID();
            const auto atlas = atlases_.find(id);
            draw.commands.push_back({atlas != atlases_.end() ? atlas->second : shown_.at(id), x0, y0, x1 - x0, y1 - y0,
                                     static_cast<uint32_t>(index_base) + c.IdxOffset, c.ElemCount, static_cast<int32_t>(vertex_base + c.VtxOffset)});
        }
        vertex_base += static_cast<size_t>(list->VtxBuffer.Size);
    }
    device_.draw_ui(target, *pipeline_, draw);
}

}  // namespace vxl
