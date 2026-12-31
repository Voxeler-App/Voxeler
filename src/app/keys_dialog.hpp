#pragma once

#include <optional>
#include <string>

#include "platform/platform.hpp"
#include "shortcuts.hpp"

namespace vxl {

// Where the user chooses the keys of all commands.
class KeysDialog {
public:
    void open() { open_ = true; }
    bool is_open() const { return open_; }
    // What is in the window.
    void draw(Shortcuts& keys, platform::Host& host);

private:
    void take_keys(Shortcuts& keys, platform::Host& host);

    bool open_ = false;
    std::optional<Command> chosen_;  // waits for its new keys
    std::string note_;
};

}  // namespace vxl
