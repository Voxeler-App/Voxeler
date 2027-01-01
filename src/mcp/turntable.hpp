#pragma once

#include "background.hpp"
#include "folders.hpp"
#include "photographer.hpp"

namespace vxl::mcp {

struct TurntableOrder {
    std::filesystem::path place;  // an .mp4 or .gif file, or a folder for numbered .png files
    Shot first;                   // the others are turned further, once around
    std::vector<int> frames;      // of the animation, one for each picture
    bool overwrite = false;
};

// Starts to make pictures from all around a scene. Refuses what cannot be written, before any work. An unfinished video leaves no file.
std::unique_ptr<Background> start_turntable(const Folders& folders, Document doc, TurntableOrder order);

}  // namespace vxl::mcp
