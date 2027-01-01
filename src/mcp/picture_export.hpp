#pragma once

#include "background.hpp"
#include "core/render_settings.hpp"
#include "folders.hpp"
#include "photographer.hpp"

namespace vxl::mcp {

struct PicturesOrder {
    std::vector<std::filesystem::path> from;  // folders with the same files in them, such as before and after
    std::filesystem::path to;
    std::optional<Look> look;  // for all files. Without one, each has its own
    Shot shot;
    bool overwrite = false;
};

// Starts to take a picture of every scene in the folders and in those in them. Those of the same name go side by side into one file, seen from the same place.
// A last file shows all of them, smaller. Refuses what cannot be read or written, before any work.
std::unique_ptr<Background> start_pictures(const Folders& folders, PicturesOrder order);

}  // namespace vxl::mcp
