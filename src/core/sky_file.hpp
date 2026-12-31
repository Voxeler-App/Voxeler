#pragma once

#include <filesystem>
#include <optional>

#include "render_settings.hpp"

namespace vxl {

// Scenes name their sky image, but do not hold it. In a file the name starts from the folder of that file, so that both can move together.
// In an open document it is the whole path, or as it was in the file when the image is missing.
std::optional<std::filesystem::path> sky_file(const RenderSettings& s);

// After reading a scene from this file. Whole paths in there are not followed, since they could lead to other computers.
Document with_sky_found(Document doc, const std::filesystem::path& scene);
// Before writing it to this file.
Document with_sky_beside(Document doc, const std::filesystem::path& scene);

}  // namespace vxl
