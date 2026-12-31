#pragma once

#include <filesystem>
#include <string>

#include "platform/platform.hpp"

namespace vxl {

// Tells how to connect an assistant, such as Claude Code, to the server that comes with Voxeler. The assistant starts it by itself.
class AssistantDialog {
public:
    // Throws when the server is missing.
    void open(platform::Host& host);
    bool is_open() const { return !server_.empty(); }
    // What is in the window.
    void draw(platform::Host& host);

private:
    std::filesystem::path server_, folder_;
    std::string note_;
};

}  // namespace vxl
