#pragma once

#include <vector>

#include "format/document.hpp"
#include "json.hpp"

// Palette colors and materials as tools read and write them.
namespace vxl::mcp {

// Which colors there are, which are in use, and the materials that are not matte.
Json palette_facts(const Document& doc);
// What may be said about one color.
Json color_change_schema();
Document with_color_changes(Document doc, const Json& changes);

}  // namespace vxl::mcp
