#pragma once

#include <array>
#include <filesystem>
#include <vector>

#include <imgui.h>

#include "editor.hpp"
#include "platform/platform.hpp"

namespace vxl {

// Where stamps are drawn or taken from the scene or a file.
class StampPanel {
public:
    struct Face {
        std::array<ImVec2, 4> corners;
        ImU32 color = 0;
    };

    void controls(Editor& editor, platform::Host& host);

private:
    void flat_controls(FlatStamp& stamp);
    void solid_controls(Editor& editor, platform::Host& host);

    struct Picture {
        ModelPtr pattern;
        Palette palette{};
        float width = 0.0f;
        std::vector<Face> faces;
    };
    Picture picture_;
    uint8_t drawing_value_ = 1;  // what the current drag draws on the flat stamp
};

}  // namespace vxl
