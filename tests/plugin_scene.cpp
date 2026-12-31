// Makes the file that plugin_tests.c reads.
#include <cstring>

#include "core/history.hpp"
#include "core/material.hpp"
#include "core/scene.hpp"
#include "fixtures.hpp"
#include "format/vxlr_io.hpp"

using namespace vxl;

// A block of 4x4x2 that rises by 5 at frame 4 and is a glass one from frame 8 on, at 4 frames per second. A copy of it stands still.
extern "C" size_t test_scene(unsigned char* out, size_t room) {
    Document doc = with_model(new_document({4, 4, 4}), 0, with_box(VoxelModel{{4, 4, 4}}, {0, 0, 0}, {3, 3, 1}, 1));
    const int node = flatten(doc, 0)[0].node;
    doc = duplicate_linked(with_name(doc, node, "Bl\xc3\xb6"
                                                "ck"),
                           node, 0, {10, 0, 0})
              .doc;
    doc = with_transform_key(doc, node, 0);
    Transform up = flatten(doc, 0)[0].transform;
    up.translation.z += 5;
    doc = with_transform(with_transform_key(doc, node, 4), node, 4, up);
    doc = with_model_key(doc, node, 8);
    doc = with_model(doc, flatten(doc, 8)[0].model, with_box(VoxelModel{{4, 4, 4}}, {0, 0, 0}, {3, 3, 3}, 2));
    auto materials = std::make_shared<Materials>(*doc.materials);
    (*materials)[2] = with_material({}, {.kind = MaterialKind::Glass, .transparency = 1.0f});
    doc.materials = materials;
    const std::vector<std::byte> bytes = write_vxlr(with_frame_rate(doc, 4));
    if (bytes.size() <= room) std::memcpy(out, bytes.data(), bytes.size());
    return bytes.size();
}
