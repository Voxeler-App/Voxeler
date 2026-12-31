#pragma once

#include <filesystem>
#include <optional>
#include <string>

#include "core/paths.hpp"
#include "platform/platform.hpp"

namespace vxl {

// Scenes are saved as .vxlr. A .vox file stays one until it is saved under another name.
inline const platform::FileType kSceneFile{"Voxel scene", "vxlr", {"vox"}};

// Asks where to save, and suggests the name of the scene.
inline std::optional<std::filesystem::path> choose_target(platform::Host& host, const std::filesystem::path& scene, const platform::FileType& type, const std::string& fallback_stem, const std::string& suffix = {}) {
    return host.choose_save(type, (scene.empty() ? fallback_stem : to_utf8(scene.stem())) + suffix + "." + type.extension);
}

}  // namespace vxl
