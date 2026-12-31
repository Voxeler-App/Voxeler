// Loads each scene, saves it to memory in both formats and reloads it, then checks nothing changed. Never writes files.
#include <cstdio>
#include <exception>

#include "core/brickmap.hpp"
#include "core/mesh.hpp"
#include "core/render_settings.hpp"
#include "core/material.hpp"
#include "core/vox_io.hpp"
#include "format/vxlr_io.hpp"

int main(int argc, char** argv) {
    int failures = 0;
    for (int i = 1; i < argc; ++i) {
        try {
            const std::vector<std::byte> file = vxl::read_file(argv[i]);
            const vxl::Document doc = vxl::read_scene(file);
            const std::vector<std::byte> own = vxl::write_vxlr(doc);
            const bool same = vxl::same_content(doc, vxl::read_vox(vxl::write_vox(doc))) && vxl::same_content(doc, vxl::read_vxlr(own));
            for (const vxl::Dict& m : *doc.materials) vxl::material_from(m);
            vxl::render_settings_from(doc.render_objects);
            const vxl::BrickMap map = vxl::brickmap_of_instances(doc, vxl::flatten(doc, 0));
            std::printf("%s %s bytes=%zu vxlr=%zu models=%zu bricks=%d quads=%zu\n", same ? "ok  " : "DIFF", argv[i], file.size(), own.size(), doc.models.size(), static_cast<int>(map.atlas.size()), vxl::scene_mesh(doc, 0).size());
            failures += same ? 0 : 1;
        } catch (const std::exception& e) {
            std::printf("FAIL %s: %s\n", argv[i], e.what());
            ++failures;
        }
    }
    return failures == 0 ? 0 : 1;
}
