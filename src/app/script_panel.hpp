#pragma once

#include <string>

#include "editor.hpp"
#include "platform/platform.hpp"

namespace vxl {

// The script of the brush, and the window to edit it.
class ScriptPanel {
public:
    void use(Editor& editor, const std::string& name, const std::string& source);
    // True when the user wants to open a file.
    bool controls(Editor& editor);
    void window(Editor& editor, platform::Host& host);

private:
    void compile(Editor& editor);
    void save(platform::Host& host);

    std::string name_, source_, error_;
    bool open_ = false;
    int frames_ = 8;
};

}  // namespace vxl
