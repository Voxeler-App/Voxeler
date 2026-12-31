// Usage: vox_fuzz <rounds> <seed>. Corrupts valid files at random. The parser must either throw VoxFormatError or return a document that round-trips.
#include <cstdio>
#include <cstdlib>
#include <random>

#include "core/brickmap.hpp"
#include "core/errors.hpp"
#include "core/scene.hpp"
#include "core/vox_io.hpp"

int main(int argc, char** argv) {
    const int rounds = argc > 1 ? std::atoi(argv[1]) : 1000;
    vxl::Document doc = vxl::new_document({5, 4, 3});
    vxl::VoxelModel m({5, 4, 3});
    m.set({1, 2, 1}, 7);
    m.set({4, 3, 2}, 9);
    doc = vxl::with_model(doc, 0, m);
    doc = vxl::add_instance(doc, m, {9, 0, 0}).doc;
    doc = vxl::with_transform_key(doc, 2, 4);
    doc.cameras.push_back({3, {{"_radius", "40"}, {"_focus", "1 2 3"}}});
    doc.extra_chunks = std::make_shared<std::vector<vxl::RawChunk>>(1, vxl::RawChunk{"NOTE", std::vector<std::byte>(9), {}});
    const std::vector<std::byte> seed = vxl::write_vox(doc);

    std::mt19937 rng(argc > 2 ? static_cast<unsigned>(std::atoi(argv[2])) : 1u);
    int rejected = 0, accepted = 0;
    for (int round = 0; round < rounds; ++round) {
        std::vector<std::byte> bytes = seed;
        const int edits = 1 + static_cast<int>(rng() % 4);
        for (int e = 0; e < edits; ++e) {
            // Favor the structured header region over palette and material bulk.
            const size_t limit = rng() % 3 == 0 ? bytes.size() : std::min<size_t>(bytes.size(), 700);
            const size_t at = rng() % limit;
            switch (rng() % 4) {
                case 0: bytes[at] = static_cast<std::byte>(rng()); break;
                case 1: bytes[at] = static_cast<std::byte>(rng() % 2 ? 0xff : 0x00); break;
                case 2: bytes.resize(at + 1); break;
                default: bytes.insert(bytes.begin() + static_cast<std::ptrdiff_t>(at), static_cast<std::byte>(rng())); break;
            }
        }
        try {
            const vxl::Document parsed = vxl::read_vox(bytes);
            const std::vector<vxl::Instance> shown = vxl::flatten(parsed, 0);
            try {
                vxl::brickmap_of_instances(parsed, shown);
            } catch (const vxl::InvalidArgument&) {
                // Too far apart to be shown.
            }
            if (!vxl::same_content(parsed, vxl::read_vox(vxl::write_vox(parsed)))) {
                std::printf("round %d: accepted file does not round-trip\n", round);
                return 1;
            }
            ++accepted;
        } catch (const vxl::VoxFormatError&) {
            ++rejected;
        }
    }
    std::printf("fuzz: %d rejected, %d accepted\n", rejected, accepted);
    return 0;
}
