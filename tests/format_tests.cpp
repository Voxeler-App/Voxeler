// Only needs the library voxeler_format, like other programs that read the files.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <cstring>

#include "format/checksum.hpp"
#include "format/errors.hpp"
#include "format/voxel_coder.hpp"
#include "format/vxlr_io.hpp"
#include "random_model.hpp"

using namespace vxl;

namespace {

VoxelModel solid(Vec3i size, uint8_t color) {
    VoxelModel m(size);
    for_each_cell(size, [&](Vec3i p) { m.set(p, color); });
    return m;
}

VoxelModel ball(Vec3i size, int radius) {
    VoxelModel m(size);
    for_each_cell(size, [&](Vec3i p) {
        const Vec3i d = p - size / 2;
        if (d.x * d.x + d.y * d.y + d.z * d.z < radius * radius) m.set(p, 3);
    });
    return m;
}

// Shows the first one.
Document with_models(const std::vector<VoxelModel>& models) {
    Document d = new_document({1, 1, 1});
    d.models.clear();
    for (const VoxelModel& m : models) d.models.push_back(std::make_shared<VoxelModel>(m));
    return d;
}

}  // namespace

TEST_CASE("packed voxels come back the same") {
    const auto unpacked = [](Vec3i size, const std::vector<PlacedBlock>& blocks, std::span<const std::byte> bytes) {
        VoxelModel out(size);
        std::vector<Block*> to;
        for (const PlacedBlock& b : blocks) to.push_back(&out.edit_block(b.at));
        unpack(bytes, to);
        return out;
    };
    const Vec3i size{48, 32, 32};
    VoxelModel last(size);
    last.set({47, 31, 31}, 255);
    for (const VoxelModel& m : {solid(size, 7), last, ball(size, 10), random_model(size, 1, 3), random_model(size, 2, 50), random_model(size, 3, 100)}) {
        const std::vector<PlacedBlock> blocks = blocks_of(m);
        const std::vector<std::byte> bytes = packed(blocks);
        CHECK(unpacked(size, blocks, bytes) == m);
        CHECK_THROWS_AS(unpacked(size, blocks, std::span(bytes).first(bytes.size() - 1)), VoxFormatError);
        std::vector<std::byte> longer = bytes;
        longer.push_back({});
        CHECK_THROWS_AS(unpacked(size, blocks, longer), VoxFormatError);
    }
    // A solid block takes a few bytes, and noise hardly more than it has.
    CHECK(packed(blocks_of(solid(size, 7))).size() < 200);
    CHECK(packed(blocks_of(random_model(size, 3, 100))).size() < 48 * 32 * 32 * 11 / 10);
    CHECK(unpacked(size, {}, packed({})) == VoxelModel(size));
}

TEST_CASE("any damage to a .vxlr file is noticed") {
    const std::vector<std::byte> good = write_vxlr(with_models({VoxelModel({4, 4, 4}), random_model({20, 3, 3}, 2, 30)}));
    REQUIRE_NOTHROW(read_vxlr(good));
    int missed = 0;
    for (size_t i = 0; i < good.size(); ++i) {
        std::vector<std::byte> bad = good;
        bad[i] ^= std::byte{0x10};
        for (const std::span<const std::byte> bytes : {std::span<const std::byte>(bad), std::span(good).first(i)}) {
            try {
                read_vxlr(bytes);
                ++missed;
            } catch (const VoxFormatError&) {
            }
        }
    }
    CHECK(missed == 0);
    std::vector<std::byte> longer = good, newer = good;
    longer.push_back({});
    CHECK_THROWS_WITH_AS(read_vxlr(longer), "the file goes on after its end", VoxFormatError);
    newer[4] = std::byte{2};
    CHECK_THROWS_WITH_AS(read_vxlr(newer), "the file was made by a newer version of Voxeler", VoxFormatError);
    // A part of a later version, in front of the last one.
    constexpr size_t kLast = 16;
    std::vector<std::byte> unknown(good.end() - kLast, good.end());
    std::memcpy(unknown.data(), "MORE", 4);
    const uint32_t checksum = crc32(std::span(unknown).first(12));
    std::memcpy(&unknown[12], &checksum, 4);
    newer = good;
    newer.insert(newer.end() - kLast, unknown.begin(), unknown.end());
    CHECK_THROWS_WITH_AS(read_vxlr(newer), "the file was made by a newer version of Voxeler, which added MORE", VoxFormatError);
    CHECK(crc32(std::as_bytes(std::span("123456789", 9))) == 0xcbf43926u);
}

TEST_CASE("a .vxlr file holds large objects in one piece") {
    VoxelModel wide({16384, 16384, 128}), long_one({1, 16384, 17});
    wide.set({16383, 16383, 127}, 9);
    wide.set({0, 8000, 3}, 200);
    long_one.set({0, 16383, 16}, 1);
    const Document doc = with_models({wide, long_one, ball({200, 200, 200}, 90)});
    const std::vector<std::byte> bytes = write_vxlr(doc);
    CHECK(same_content(read_vxlr(bytes), doc));
    CHECK(bytes.size() < 40'000);
    // Blocks that lost their voxels do not come back.
    VoxelModel cleared({40, 40, 40});
    cleared.set({20, 20, 20}, 1);
    cleared.set({20, 20, 20}, 0);
    CHECK(blocks_of(*read_vxlr(write_vxlr(with_models({cleared}))).models[0]).empty());
}
