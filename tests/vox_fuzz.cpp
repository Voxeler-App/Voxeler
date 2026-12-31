// Usage: vox_fuzz <vox or vxlr> <rounds> <seed>. Corrupts valid files at random. The parser must either throw VoxFormatError or return a document
// that round-trips.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string_view>

#include "core/brickmap.hpp"
#include "core/errors.hpp"
#include "core/scene.hpp"
#include "core/vox_io.hpp"
#include "format/checksum.hpp"
#include "format/vxlr_io.hpp"

namespace {

using Bytes = std::vector<std::byte>;

void damage(Bytes& bytes, std::mt19937& rng, size_t limit) {
    if (bytes.empty()) return;
    const size_t at = rng() % limit;
    switch (rng() % 4) {
        case 0: bytes[at] = static_cast<std::byte>(rng()); break;
        case 1: bytes[at] = static_cast<std::byte>(rng() % 2 ? 0xff : 0x00); break;
        case 2: bytes.resize(at + 1); break;
        default: bytes.insert(bytes.begin() + static_cast<std::ptrdiff_t>(at), static_cast<std::byte>(rng())); break;
    }
}

Bytes damaged_vox(Bytes bytes, std::mt19937& rng) {
    const int edits = 1 + static_cast<int>(rng() % 4);
    // Favor the structured header region over palette and material bulk.
    for (int e = 0; e < edits; ++e) damage(bytes, rng, rng() % 3 == 0 ? bytes.size() : std::min<size_t>(bytes.size(), 700));
    return bytes;
}

// Damages what is in the parts, and corrects their sizes and checksums. Otherwise no file would get past those.
Bytes damaged_vxlr(const Bytes& file, std::mt19937& rng) {
    constexpr size_t kStart = 8, kHeader = 16;
    std::vector<Bytes> parts;
    for (size_t at = kStart; at < file.size();) {
        uint64_t size = 0;
        std::memcpy(&size, &file[at + 4], 8);
        const auto first = file.begin() + static_cast<std::ptrdiff_t>(at);
        parts.emplace_back(first, first + static_cast<std::ptrdiff_t>(kHeader + size));
        at += kHeader + size;
    }
    const int edits = 1 + static_cast<int>(rng() % 3);
    for (int e = 0; e < edits; ++e) {
        Bytes& part = parts[rng() % parts.size()];
        Bytes content(part.begin() + kHeader, part.end());
        damage(content, rng, content.size());
        const uint64_t size = content.size();
        part.resize(kHeader);
        std::memcpy(&part[4], &size, 8);
        const uint32_t checksum = vxl::crc32(content, vxl::crc32(std::span(part).first(12)));
        std::memcpy(&part[12], &checksum, 4);
        part.insert(part.end(), content.begin(), content.end());
    }
    if (rng() % 20 == 0) std::swap(parts[rng() % parts.size()], parts[rng() % parts.size()]);
    if (rng() % 20 == 0) parts.push_back(parts[rng() % parts.size()]);
    Bytes out(file.begin(), file.begin() + kStart);
    for (const Bytes& p : parts) out.insert(out.end(), p.begin(), p.end());
    return rng() % 10 == 0 ? damaged_vox(out, rng) : out;
}

// Large empty models are fine, but take long to bake.
bool is_small(const vxl::Document& doc, const std::vector<vxl::Instance>& shown) {
    int64_t space = 0;
    for (const vxl::Instance& i : shown) space += vxl::volume(vxl::model_at(doc, i.model).size());
    return space < int64_t{1} << 26;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 4) return 2;
    const bool own = std::string_view(argv[1]) == "vxlr";
    const auto write = own ? vxl::write_vxlr : vxl::write_vox;
    const int rounds = std::atoi(argv[2]);
    vxl::Document doc = vxl::new_document({5, 4, 3});
    vxl::VoxelModel m({5, 4, 3});
    m.set({1, 2, 1}, 7);
    m.set({4, 3, 2}, 9);
    doc = vxl::with_model(doc, 0, m);
    doc = vxl::add_instance(doc, m, {9, 0, 0}).doc;
    doc = vxl::with_transform_key(doc, 2, 4);
    doc.cameras.push_back({3, {{"_radius", "40"}, {"_focus", "1 2 3"}}});
    doc.extra_chunks = std::make_shared<std::vector<vxl::RawChunk>>(1, vxl::RawChunk{"NOTE", std::vector<std::byte>(9), {}});
    if (own) {
        vxl::VoxelModel larger({40, 20, 18});
        for (int x = 0; x < 40; ++x) larger.set({x, x / 2, x % 18}, static_cast<uint8_t>(1 + x / 4));
        doc = vxl::add_instance(doc, larger, {0, 30, 0}).doc;
    }
    const Bytes seed = write(doc);

    std::mt19937 rng(static_cast<unsigned>(std::atoi(argv[3])));
    int rejected = 0, accepted = 0;
    for (int round = 0; round < rounds; ++round) {
        const Bytes bytes = own ? damaged_vxlr(seed, rng) : damaged_vox(seed, rng);
        try {
            const vxl::Document parsed = vxl::read_scene(bytes);
            const std::vector<vxl::Instance> shown = vxl::flatten(parsed, 0);
            try {
                if (is_small(parsed, shown)) vxl::brickmap_of_instances(parsed, shown);
            } catch (const vxl::InvalidArgument&) {
                // Too far apart to be shown.
            }
            if (!vxl::same_content(parsed, vxl::read_scene(write(parsed)))) {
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
