#include "scene_file.hpp"

#include "core/errors.hpp"
#include "core/material.hpp"
#include "core/paths.hpp"
#include "core/render_settings.hpp"
#include "core/scene.hpp"
#include "core/sky_file.hpp"
#include "core/vox_io.hpp"
#include "format/vxlr_io.hpp"

namespace vxl::mcp {

bool is_scene(const std::filesystem::path& path) { return is_save_file(path) || extension_of(path) == ".vox"; }

Document read_scene(const std::filesystem::path& path) {
    if (!is_scene(path)) throw FileError(to_utf8(path.filename()) + " is not a scene. Its name must end in .vxlr or .vox");
    Document doc = with_sky_found(vxl::read_scene(read_file(path)), path);
    // Unreadable values fail here, not in the middle of an edit later.
    render_settings_from(doc.render_objects);
    for (const Dict& d : *doc.materials) material_from(d);
    frame_rate(doc);
    return doc;
}

void write_scene(const std::filesystem::path& path, const Document& doc) { write_file(path, write_vxlr(with_sky_beside(doc, path))); }
void write_vox_scene(const std::filesystem::path& path, const Document& doc) { write_file(path, write_vox(with_sky_beside(doc, path))); }

}  // namespace vxl::mcp
