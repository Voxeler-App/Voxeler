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
namespace {

void check_ending(const std::filesystem::path& path) {
    const std::string ending = extension_of(path);
    if (ending != ".vxlr" && ending != ".vox") throw FileError(to_utf8(path.filename()) + " is not a scene. Its name must end in .vxlr or .vox");
}

}  // namespace

Document read_scene(const std::filesystem::path& path) {
    check_ending(path);
    Document doc = with_sky_found(vxl::read_scene(read_file(path)), path);
    // Unreadable values fail here, not in the middle of an edit later.
    render_settings_from(doc.render_objects);
    for (const Dict& d : *doc.materials) material_from(d);
    frame_rate(doc);
    return doc;
}

void write_scene(const std::filesystem::path& path, const Document& doc) {
    check_ending(path);
    const Document out = with_sky_beside(doc, path);
    write_file(path, extension_of(path) == ".vox" ? write_vox(out) : write_vxlr(out));
}

}  // namespace vxl::mcp
