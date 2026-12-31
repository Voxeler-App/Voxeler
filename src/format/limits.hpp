#pragma once

#include <optional>
#include <string>

#include "document.hpp"

namespace vxl {

// Far beyond any real scene, and small enough that no position overflows.
inline constexpr int kMaxPosition = 1 << 24;  // with all groups above
inline constexpr int kMaxFrame = 1 << 20;
inline constexpr int kMaxDepth = 256;  // nodes below each other
// What is beyond these limits, if anything. Edits throw then, so that every scene can be saved and opened again.
std::optional<std::string> beyond_limits(const Document& doc);

}  // namespace vxl
