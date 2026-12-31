#pragma once

#include <map>
#include <vector>

#include <imgui.h>

#include "gpu/gpu.hpp"
#include "platform/platform.hpp"

namespace vxl {

ImGuiKey imgui_key(platform::Key key);

// Runs Dear ImGui on neutral events and the gpu interface.
class UiBackend {
public:
    UiBackend(gpu::Device& device, platform::Host& host);
    ~UiBackend();
    UiBackend(const UiBackend&) = delete;
    UiBackend& operator=(const UiBackend&) = delete;

    void feed(const platform::Event& event);
    void begin_frame(const platform::FrameInfo& info);
    // Keeps the texture alive until this frame is drawn.
    ImTextureID show(const gpu::TexturePtr& texture);
    void end_frame(const gpu::TexturePtr& target);
    // After a failure of the device: the next frame uploads the letters again.
    void forget_all();

private:
    void update_texture(ImTextureData& data);

    gpu::Device& device_;
    platform::Host& host_;
    gpu::PipelinePtr pipeline_;
    std::map<ImTextureID, gpu::TexturePtr> atlases_;
    std::map<ImTextureID, gpu::TexturePtr> shown_;
    std::string clipboard_;
    float scale_ = 1.0f;
    gpu::UiDraw draw_;  // kept to reuse its memory
};

}  // namespace vxl
