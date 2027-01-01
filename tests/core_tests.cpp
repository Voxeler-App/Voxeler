#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <cstring>
#include <filesystem>
#include <iterator>
#include <limits>
#include <random>
#include <set>
#include <tuple>

#include "core/brickmap.hpp"
#include "core/edges.hpp"
#include "core/edit_ops.hpp"
#include "core/errors.hpp"
#include "core/gif.hpp"
#include "core/history.hpp"
#include "core/import.hpp"
#include "core/material.hpp"
#include "core/mesh.hpp"
#include "core/mp4.hpp"
#include "core/paths.hpp"
#include "core/render_settings.hpp"
#include "core/scene.hpp"
#include "core/script.hpp"
#include "core/sha256.hpp"
#include "core/sky_file.hpp"
#include "core/stamp.hpp"
#include "core/tags.hpp"
#include "core/tiles.hpp"
#include "core/vox_io.hpp"
#include "fixtures.hpp"
#include "format/parallel.hpp"
#include "format/scene_io.hpp"
#include "format/vxlr_io.hpp"
#include "gif_reader.hpp"
#include "random_model.hpp"

using namespace vxl;

namespace {

bool survives_files(const Document& d) { return same_content(read_vox(write_vox(d)), d) && same_content(read_vxlr(write_vxlr(d)), d); }

std::vector<Rotation> all_rotations() {
    std::vector<Rotation> out;
    for (int bits = 0; bits < 128; ++bits) {
        const int a = bits & 3, b = (bits >> 2) & 3;
        if (a != 3 && b != 3 && a != b) out.push_back(decode_rotation(static_cast<uint8_t>(bits)));
    }
    return out;
}

}  // namespace

TEST_CASE("the speed of the animation stays with the scene") {
    const Document doc = new_document({4, 4, 4});
    CHECK(frame_rate(doc) == kUsualRate);
    const Document fast = with_frame_rate(doc, 24);
    CHECK(frame_rate(read_vxlr(write_vxlr(fast))) == 24);
    CHECK(frame_rate(read_vox(write_vox(fast))) == 24);
    for (const int bad : {0, -1, kHighestRate + 1}) CHECK_THROWS_AS(with_frame_rate(doc, bad), InvalidArgument);
    for (const char* bad : {"", "x", "8x", "0", "61", "99999999999", " 8"}) {
        Document broken = doc;
        std::get<TransformNode>(broken.nodes.at(kRootNode)).attributes["_vxl_rate"] = bad;
        CHECK_THROWS_AS(frame_rate(broken), SceneError);
    }
}

TEST_CASE("work on all cores passes an exception on") {
    std::atomic<int> done{0};
    parallel_for(1000, [&](int) { ++done; });
    CHECK(done == 1000);
    CHECK_THROWS_AS(parallel_for(1000, [&](int i) { if (i % 10 == 3) throw InvalidArgument("no"); }), InvalidArgument);
}

TEST_CASE("model rejects bad sizes") {
    CHECK_THROWS_AS(VoxelModel({0, 1, 1}), InvalidArgument);
    CHECK_THROWS_AS(VoxelModel({1, kMaxModelSize + 1, 1}), InvalidArgument);
    CHECK_THROWS_AS(VoxelModel({kMaxModelSize, kMaxModelSize, 1024}), InvalidArgument);
}

TEST_CASE("rotation byte round-trips for all 48 signed permutations") {
    const auto rotations = all_rotations();
    CHECK(rotations.size() == 48);
    for (const Rotation& r : rotations) {
        CHECK(decode_rotation(encode_rotation(r)) == r);
        CHECK(r * r.transposed() == Rotation{});
    }
    CHECK_THROWS_AS(decode_rotation(0), VoxFormatError);
}

TEST_CASE("files keep everything") {
    Document d = new_document({7, 5, 9});
    d = with_model(d, 0, random_model({7, 5, 9}, 1, 40));
    d = add_instance(d, random_model({3, 3, 3}, 2, 90), {20, -4, 6}).doc;
    d = with_transform_key(d, 4, 10);
    d = with_transform(d, 4, 10, {quarter_turn(2), {1, 2, 3}});
    d = with_model_key(d, 2, 5);
    d = with_name(d, 4, "tower");
    Materials materials{};
    materials[12] = with_material({}, {MaterialKind::Glass, 0.2f, 1.0f, 0.7f, 1.5f, 0.1f, 1.0f, 0.0f});
    d.materials = std::make_shared<Materials>(materials);
    d.render_objects = with_render_settings({}, {});
    d.extra_chunks = std::make_shared<std::vector<RawChunk>>(1, RawChunk{"ABCD", std::vector<std::byte>(5, std::byte{3}), {}});
    d.cameras.push_back({3, {{"_radius", "40"}, {"_focus", "1 2 3"}}});
    CHECK(survives_files(d));
    CHECK(same_content(read_scene(write_vox(d)), d));
    CHECK(same_content(read_scene(write_vxlr(d)), d));
    CHECK(write_vxlr(d) == write_vxlr(read_vxlr(write_vxlr(d))));
}

TEST_CASE("vox reader rejects malformed files") {
    CHECK_THROWS_AS(read_vox({}), VoxFormatError);
    auto bytes = write_vox(new_document({4, 4, 4}));
    bytes.resize(bytes.size() - 3);
    CHECK_THROWS_AS(read_vox(bytes), VoxFormatError);
}

TEST_CASE("fallback palette") {
    const Palette p = vox_fallback_palette();
    CHECK(p[1] == Rgba{255, 255, 255, 255});
    CHECK(p[2] == Rgba{255, 255, 204, 255});
    CHECK(p[215] == Rgba{0, 0, 51, 255});
    CHECK(p[216] == Rgba{238, 0, 0, 255});
    CHECK(p[255] == Rgba{17, 17, 17, 255});
}

TEST_CASE("brush shapes") {
    const std::vector<Vec3i> line = line_cells({0, 0, 0}, {-9, 4, 2});
    CHECK(line.size() == 10);
    CHECK(line.back() == Vec3i{-9, 4, 2});
    CHECK(cells_in(cube_boxes(3)) == 27);
    CHECK(cells_in(ball_boxes(1)) == 1);
    CHECK(cells_in(ball_boxes(3)) == 19);
    CHECK_THROWS_AS(cube_boxes(0), InvalidArgument);
    CHECK_THROWS_AS(ball_boxes(kMaxBrushSize + 1), InvalidArgument);
}

TEST_CASE("balls hold the cells within their radius") {
    for (int d = 1; d <= 12; ++d) {
        int inside = 0;
        for_each_cell({d, d, d}, [&](Vec3i p) {
            const Vec3i twice = p * 2 + Vec3i{1 - d, 1 - d, 1 - d};
            inside += dot(twice, twice) <= d * d ? 1 : 0;
        });
        CAPTURE(d);
        CHECK(cells_in(ball_boxes(d)) == inside);
    }
}

TEST_CASE("add, erase and paint only touch the cells they should") {
    VoxelModel m({4, 4, 4});
    m.set({1, 1, 1}, 5);
    const std::array row{colored({box_between({-3, 0, 0}, {9, 0, 0})}, 3)};
    const std::array both{colored({box_between({0, 1, 1}, {1, 1, 1})}, 3)};
    CHECK(count(add(m, row)) == 5);
    CHECK(add(m, both).at({1, 1, 1}) == 5);
    CHECK(paint(m, both).at({1, 1, 1}) == 3);
    CHECK(count(paint(m, both)) == 1);
    CHECK(count(erase(m, both)) == 0);
    CHECK(m.at({1, 1, 1}) == 5);
    CHECK(cells_of(marked(VoxelModel(m.size()), both)) == std::vector<Vec3i>{{0, 1, 1}, {1, 1, 1}});
}

TEST_CASE("prints repeat their tile and leave its gaps alone") {
    VoxelModel tile({3, 2, 1});
    tile.set({0, 0, 0}, 7);
    tile.set({2, 1, 0}, 8);
    const VoxelModel m = random_model({11, 9, 5}, 3, 50);
    const Box area{{-2, 1, 1}, {10, 8, 4}};
    const Vec3i origin{4, -3, 2};
    for (const auto& axes : {std::array{false, false, false}, std::array{true, false, false}, std::array{true, true, true}}) {
        const std::vector<Print> prints = with_mirrors({{area}, tile, origin}, m.size(), axes);
        VoxelModel expected = m;
        for (int copy = 0; copy < 8; ++copy) {
            if ((copy & 1 && !axes[0]) || (copy & 2 && !axes[1]) || (copy & 4 && !axes[2])) continue;
            for_each_cell(area.size(), [&](Vec3i i) {
                const Vec3i p = area.lo + i;
                Vec3i in_tile, to = p;
                for (int a = 0; a < 3; ++a) {
                    in_tile[a] = ((p[a] - origin[a]) % tile.size()[a] + tile.size()[a]) % tile.size()[a];
                    if (copy >> a & 1) to[a] = m.size()[a] - 1 - p[a];
                }
                if (const uint8_t color = tile.at(in_tile); color != 0 && m.get(to) != 0) expected.set(to, color);
            });
        }
        CHECK(paint(m, prints) == expected);
    }
}

TEST_CASE("face, region and mirror") {
    VoxelModel m({6, 6, 6});
    m = with_box(m, {0, 0, 0}, {5, 5, 0}, 1);
    m = with_box(m, {2, 0, 1}, {2, 5, 1}, 2);
    CHECK(count(face_marks(m, {0, 0, 0}, {0, 0, 1})) == 12);
    CHECK(count(face_marks(m, {0, 0, 0}, {0, 0, -1})) == 36);
    CHECK(count(region_marks(m, {2, 3, 1})) == 6);
    CHECK(count(region_marks(m, {4, 4, 4})) == 0);
    CHECK(count(color_marks(m, 1)) == 36);
    CHECK(count(color_marks(m, 0)) == 0);
    CHECK(runs_of(region_marks(m, {0, 0, 0})).size() == 6);
    CHECK(with_boxes(VoxelModel(m.size()), runs_of(m), 1) == paint(m, std::array{colored({m.box()}, 1)}));
    const std::vector<Print> mirrored = with_mirrors(colored({box_between({0, 1, 2}, {0, 1, 2})}, 1), m.size(), {true, true, false});
    REQUIRE(mirrored.size() == 4);
    CHECK(mirrored[3].boxes == Boxes{box_between({5, 4, 2}, {5, 4, 2})});
}

TEST_CASE("model transforms") {
    const VoxelModel m = random_model({5, 3, 4}, 9, 50);
    for (int axis = 0; axis < 3; ++axis) {
        VoxelModel r = m;
        for (int i = 0; i < 4; ++i) r = transformed(r, quarter_turn(axis));
        CHECK(r == m);
        CHECK(transformed(transformed(m, reflection(axis)), reflection(axis)) == m);
    }
    VoxelModel one({3, 3, 3});
    one.set({2, 1, 1}, 1);
    CHECK(transformed(one, quarter_turn(2)).at({1, 2, 1}) == 1);
    CHECK(shifted_wrapping(shifted_wrapping(m, {7, -2, 1}), {-7, 2, -1}) == m);
    CHECK(count(hollowed(solid({4, 4, 4}, 1))) == 56);
    CHECK(count(scaled(m, m.size() * 2)) == count(m) * 8);
    CHECK(scaled(scaled(m, m.size() * 2), m.size()) == m);
    CHECK(count(repeated(m, {2, 3, 1})) == count(m) * 6);
    CHECK(fitted(resized(one, {9, 9, 9}, {3, 3, 3})).size() == Vec3i{1, 1, 1});
}

TEST_CASE("moving a selection") {
    VoxelModel m({6, 6, 6});
    m.set({1, 1, 1}, 4);
    m.set({2, 1, 1}, 5);
    const VoxelModel marks = marks_on(m.size(), {{1, 1, 1}, {2, 1, 1}, {4, 4, 4}});
    Patch patch = lifted(m, marks).value();
    CHECK(patch.origin == Vec3i{1, 1, 1});
    CHECK(patch.voxels.size() == Vec3i{2, 1, 1});
    const VoxelModel rest = without_marked(m, marks);
    CHECK(count(rest) == 0);
    patch.origin.x += 1;
    const VoxelModel moved = pasted(rest, patch);
    CHECK(moved.at({2, 1, 1}) == 4);
    CHECK(moved.at({3, 1, 1}) == 5);
    CHECK(count(moved) == 2);
    CHECK(cells_of(marks_under(patch, m.size())) == std::vector<Vec3i>{{2, 1, 1}, {3, 1, 1}});
    patch.origin.x = 5;
    CHECK(count(pasted(rest, patch)) == 1);
    CHECK_FALSE(lifted(m, marks_on(m.size(), {{4, 4, 4}})).has_value());
    CHECK(painted(m, marks, 9).at({2, 1, 1}) == 9);
    CHECK(count(painted(m, marks, 9)) == 2);
}

TEST_CASE("the history keeps a bounded number of steps") {
    History h(new_document({4, 4, 4}), size_t{1} << 40);
    for (int i = 0; i < 1200; ++i) h.commit(with_name(h.current(), 2, std::to_string(i)));
    int steps = 0;
    while (h.can_undo()) h.undo(), ++steps;
    CHECK(steps <= 1000);
    CHECK(steps >= 990);
}

TEST_CASE("the history counts the scene graph too") {
    Document d = new_document({1, 1, 1});
    for (int i = 0; i < 500; ++i) d = add_instance(d, VoxelModel({1, 1, 1}), {i, 0, 0}).doc;
    History h(d, size_t{4} << 20);
    for (int i = 0; i < 200; ++i) h.commit(with_name(h.current(), 2, std::to_string(i)));
    CHECK(h.current().extra_chunks == d.extra_chunks);
    int steps = 0;
    while (h.can_undo()) h.undo(), ++steps;
    CHECK(steps >= 10);
    CHECK(steps <= 40);
}

TEST_CASE("bricks patched after an edit are those of a fresh build") {
    ModelPtr model = std::make_shared<VoxelModel>(random_model({70, 40, 33}, 4, 1)), marks;
    const Vec3i size = model->size();
    ModelBricks live;
    std::mt19937 rng(8);
    const auto any_box = [&] {
        const Vec3i a{static_cast<int>(rng() % 70), static_cast<int>(rng() % 40), static_cast<int>(rng() % 33)};
        return std::array{colored({{a, min(a + Vec3i{static_cast<int>(1 + rng() % 40), static_cast<int>(1 + rng() % 40), 12}, size)}}, static_cast<uint8_t>(1 + rng() % 255))};
    };
    for (int i = 0; i < 40; ++i) {
        model = std::make_shared<VoxelModel>(i % 3 == 0 ? add(*model, any_box()) : erase(*model, any_box()));
        if (i % 4 == 1) marks = std::make_shared<VoxelModel>(marked(VoxelModel(size), any_box()));
        if (i % 8 == 7) marks.reset();
        live.show(model, marks);
        ModelBricks fresh;
        fresh.show(model, marks);
        const BrickMap &a = live.map(), &b = fresh.map();
        REQUIRE(a.bricks == b.bricks);
        for (size_t n = 0; n < a.index.size(); ++n) REQUIRE(((a.index[n] & kBrickOccupied) != 0 ? kBrickOccupied : a.index[n]) == ((b.index[n] & kBrickOccupied) != 0 ? kBrickOccupied : b.index[n]));
        for_each_cell(size, [&](Vec3i p) { REQUIRE(texel_at(a, p) == texel_at(b, p)); });
        for_each_voxel(*model, [&](Vec3i p, uint8_t c) { REQUIRE(texel_at(a, p) == Texel{c, static_cast<uint8_t>(marks && marks->at(p) ? 1 : 0)}); });
    }
}

TEST_CASE("files from before the scene graph lay their models out along x") {
    const Document two = with_model(new_document({3, 2, 3}), 0, random_model({3, 2, 3}, 1, 60));
    Document old = add_instance(two, random_model({4, 2, 5}, 2, 60), {}).doc;
    old.nodes.clear();
    const Document d = read_vox(write_vox(old));
    const std::vector<Instance> placed = flatten(d, 0);
    REQUIRE(placed.size() == 2);
    const Box first = instance_bounds(d, placed[0]), second = instance_bounds(d, placed[1]);
    CHECK(second.lo.x == first.hi.x + 1);
    CHECK(first.lo.z == 0);
    CHECK(second.lo.z == 0);
    CHECK(*d.models[0] == *old.models[0]);
    CHECK(*d.models[1] == *old.models[1]);
    CHECK(survives_files(d));
}

#ifndef _WIN32
TEST_CASE("saving keeps links and access rights") {
    namespace fs = std::filesystem;
    const fs::path folder = fs::temp_directory_path() / "voxeler_save_test";
    fs::remove_all(folder);
    fs::create_directories(folder / "real");
    const fs::path file = folder / "real" / "a.vox", link = folder / "link.vox";
    write_text(file, "old");
    fs::permissions(file, fs::perms::owner_read | fs::perms::owner_write);
    fs::create_symlink(fs::path("real") / "a.vox", link);
    write_text(link, "newer");
    CHECK(fs::is_symlink(link));
    CHECK(fs::file_size(file) == 5);
    CHECK(fs::status(file).permissions() == (fs::perms::owner_read | fs::perms::owner_write));
    CHECK_THROWS_AS(write_text(folder / "missing" / "b.vox", "x"), FileError);
    CHECK(std::distance(fs::recursive_directory_iterator(folder), {}) == 3);
    fs::remove_all(folder);
}
#endif

TEST_CASE("bricks of a large object never let a ray skip a voxel") {
    const Vec3i size{1200, 900, 300};
    VoxelModel model(size);
    std::mt19937 rng(3);
    const auto any_cell = [&] { return Vec3i{static_cast<int>(rng() % 1200), static_cast<int>(rng() % 900), static_cast<int>(rng() % 300)}; };
    for (int i = 0; i < 300; ++i) model.set(any_cell(), 5);
    ModelBricks live;
    live.show(std::make_shared<VoxelModel>(model), nullptr);
    for (int i = 0; i < 12; ++i) {
        const Vec3i a = any_cell();
        const std::array box{colored({{a, min(a + Vec3i{60, 50, 40}, size)}}, 9)};
        model = i % 3 == 2 ? erase(model, box) : add(model, box);
        live.show(std::make_shared<VoxelModel>(model), nullptr);
    }
    ModelBricks fresh;
    fresh.show(std::make_shared<VoxelModel>(model), nullptr);
    int wrong = 0;
    for (size_t n = 0; n < live.map().index.size(); ++n) {
        const uint32_t a = live.map().index[n], b = fresh.map().index[n];
        wrong += (a & kBrickOccupied) != 0 ? (b & kBrickOccupied) == 0 : (b & kBrickOccupied) != 0 || a < 1 || a > b;
    }
    CHECK(wrong == 0);
    for_each_voxel(model, [&](Vec3i p, uint8_t c) { wrong += texel_at(live.map(), p).color != c; });
    CHECK(wrong == 0);
}

TEST_CASE("a large object only takes the memory of its voxels") {
    VoxelModel m({4096, 4096, 512});
    m.set({}, 1);
    m.set({4095, 4095, 511}, 2);
    m.set({2000, 1000, 300}, 3);
    CHECK(m.bytes() < 150000);
    CHECK(count(m) == 3);
    CHECK(content_bounds(m) == m.box());
    const VoxelModel copy = with_box(m, {2000, 1000, 300}, {2010, 1000, 300}, 4);
    CHECK(copy.bytes_beside(m) < m.bytes());
    CHECK(copy.at({2000, 1000, 300}) == 3);
    CHECK(m.at({2001, 1000, 300}) == 0);
    CHECK(copy != m);
    CHECK(erase(copy, std::array{colored({box_between({2001, 1000, 300}, {2010, 1000, 300})}, 1)}) == m);
    const VoxelModel turned = transformed(m, quarter_turn(1));
    CHECK(turned.size() == Vec3i{512, 4096, 4096});
    CHECK(transformed(turned, quarter_turn(1).transposed()) == m);
    CHECK(resized(resized(m, {4100, 4101, 600}, {3, 4, 5}), m.size(), {-3, -4, -5}) == m);
    CHECK(count(dilated(m, 1).voxels) == 21);
    CHECK_FALSE(content_bounds(eroded(m, 1)));
    CHECK(greedy_mesh(m).size() == 18);
    CHECK_THROWS_AS(solid({1100, 1100, 1100}, 1), InvalidArgument);
}

TEST_CASE("blocks that lose all their voxels free their memory") {
    const VoxelModel full = solid({64, 64, 64}, 1), empty(full.size());
    CHECK(erase(full, std::array{colored({full.box()}, 1)}).bytes() == empty.bytes());
    CHECK(without_marked(full, full).bytes() == empty.bytes());
    CHECK(color_marks(full, 2).bytes() == empty.bytes());
    CHECK(run_script(compile_script("0"), full, nullptr, {}).bytes() == empty.bytes());
    CHECK(blocks_of(hollowed(full)).size() == 64 - 8);
    CHECK(blocks_of(erase(full, std::array{colored({{{}, {64, 64, 40}}}, 1)})).size() == 32);
}

TEST_CASE("objects larger than a .vox model are saved in tiles and come back whole") {
    VoxelModel large({700, 300, 90}), small = random_model({12, 7, 9}, 4, 40);
    std::mt19937 rng(6);
    for (int i = 0; i < 2000; ++i) large.set({static_cast<int>(rng() % 700), static_cast<int>(rng() % 300), static_cast<int>(rng() % 90)}, static_cast<uint8_t>(1 + rng() % 255));
    VoxelModel larger({257, 31, 600});
    larger.set({256, 30, 599}, 8);
    Document doc = add_instance(with_model(new_document({4, 4, 4}), 0, large), small, {5, 6, 7}).doc;
    doc = with_name(with_transform(doc, 2, 0, {quarter_turn(2) * quarter_turn(0), {11, -20, 33}}), 2, "terrain");
    doc = duplicate_linked(doc, 2, 0, {900, 0, 0}).doc;
    SUBCASE("still") {}
    SUBCASE("with voxels of another size at a later frame") { doc = with_model(with_model_key(doc, 2, 4), 2, larger); }
    SUBCASE("empty") {
        doc = with_model(doc, 0, VoxelModel({300, 1, 1}));
        CHECK(survives_files(doc));
        // One that is as large, but not linked to it, stays on its own.
        doc = add_instance(doc, VoxelModel({300, 1, 1}), {0, 50, 0}).doc;
        CHECK(survives_files(doc));
        return;
    }

    const Document tiled = with_tiles(doc);
    for (const ModelPtr& m : tiled.models) CHECK(std::max({m->size().x, m->size().y, m->size().z}) <= kMaxTileSize);
    for (const int frame : {0, 4}) {
        // Other programs see the same voxels in the same places.
        const auto voxels = [&](const Document& d) {
            std::map<std::array<int, 3>, uint8_t> out;
            for (const Instance& i : flatten(d, frame)) {
                const VoxelModel& m = *d.models[static_cast<size_t>(i.model)];
                for_each_voxel(m, [&](Vec3i p, uint8_t c) { const Vec3i w = world_cell(i, m.size(), p); out[{w.x, w.y, w.z}] = c; });
            }
            return out;
        };
        CHECK(voxels(tiled) == voxels(doc));
    }
    CHECK(same_content(without_tiles(tiled), doc));
    CHECK(survives_files(doc));

    // A tile that was moved, hidden or removed by another program is respected.
    const int first = std::get<GroupNode>(tiled.nodes.at(transform_node(tiled, 2).child)).children.front();
    const auto still_a_group = [&](const Document& changed) { return std::holds_alternative<GroupNode>(without_tiles(changed).nodes.at(transform_node(tiled, 2).child)); };
    CHECK(still_a_group(with_transform(tiled, first, 0, {{}, {1, 2, 3}})));
    CHECK(still_a_group(with_visibility(tiled, first, false)));
    CHECK(still_a_group(with_transform(with_transform_key(tiled, first, 3), first, 3, {{}, {1, 2, 3}})));
    for (const char* text : {"", "700 300", "700 300 90 1", "0 300 90", "700 300 99999999", "16384 16384 16384", "x"}) {
        Document damaged = tiled;
        std::get<GroupNode>(damaged.nodes.at(transform_node(tiled, 2).child)).attributes["_vxl_sizes"] = text;
        CHECK(still_a_group(damaged));
    }
}

TEST_CASE("raycast agrees with a brute-force search") {
    const VoxelModel m = random_model({9, 7, 8}, 3, 8);
    std::mt19937 rng(5);
    std::uniform_real_distribution<float> u(-1.0f, 1.0f);
    int hits = 0;
    for (int i = 0; i < 4000; ++i) {
        const Vec3f origin = Vec3f{4.5f, 3.5f, 4.0f} + normalize(Vec3f{u(rng), u(rng), u(rng) + 0.001f}) * 20.0f;
        const Vec3f target{4.5f + 4.0f * u(rng), 3.5f + 3.0f * u(rng), 4.0f + 3.5f * u(rng)};
        const Ray ray{origin, normalize(target - origin)};
        float best = 1e9f;
        for_each_voxel(m, [&](Vec3i p, uint8_t) {
            float t0 = 0.0f, t1 = 1e9f;
            for (int a = 0; a < 3; ++a) {
                const float x = (static_cast<float>(p[a]) - ray.origin[a]) / ray.direction[a], y = (static_cast<float>(p[a] + 1) - ray.origin[a]) / ray.direction[a];
                t0 = std::max(t0, std::min(x, y));
                t1 = std::min(t1, std::max(x, y));
            }
            if (t1 - t0 > 1e-3f) best = std::min(best, t0);
        });
        const auto hit = raycast(m, ray);
        if (best < 1e8f) {
            REQUIRE(hit);
            CHECK(hit->distance <= best + 1e-3f);
            CHECK(m.at(hit->cell) != 0);
            ++hits;
        }
    }
    CHECK(hits > 500);
}

TEST_CASE("numbers beyond any whole one still become one") {
    CHECK(floor_to_int({1e30f, -1e30f, -0.5f}) == Vec3i{1'000'000'000, -1'000'000'000, -1});
    CHECK(floor_to_int({std::numeric_limits<float>::quiet_NaN(), 2.5f, -3.0f}).y == 2);
}

TEST_CASE("a ray that starts in a voxel hits nothing") {
    VoxelModel m({4, 4, 4});
    m.set({1, 1, 1}, 5);
    m.set({1, 1, 3}, 6);
    const Vec3f up{0.0f, 0.0f, 1.0f};
    CHECK_FALSE(raycast(m, {{1.5f, 1.5f, 1.5f}, up}));
    const auto hit = raycast(m, {{1.5f, 1.5f, 2.5f}, up});
    REQUIRE(hit);
    CHECK(hit->cell == Vec3i{1, 1, 3});
    CHECK(hit->normal == Vec3i{0, 0, -1});
}

TEST_CASE("a ray that meets the far walls beyond any whole number ends at their edge") {
    CHECK(nearest_on_far_wall({8, 8, 8}, {{20.0f, -5.0f, 20.0f}, {1.0f, -1.0f, -1e-9f}}) == Vec3i{7, 0, 0});
}

TEST_CASE("far wall gives the floor when looking down") {
    const auto hit = raycast_far_wall({8, 8, 8}, {{4.5f, 4.5f, 20.0f}, {0.0f, 0.0f, -1.0f}});
    REQUIRE(hit);
    CHECK(hit->cell == Vec3i{4, 4, 0});
    CHECK(hit->normal == Vec3i{0, 0, 1});
}

TEST_CASE("a ray past the far walls gets the closest cell at their edge") {
    std::mt19937 rng(5);
    const auto within = [&](float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(rng); };
    const Vec3i size{12, 9, 15};
    const auto cell_of = [&](Vec3f from, Vec3f to) { return nearest_on_far_wall(size, {from, to - from}); };
    int through = 0, past = 0, outside = 0, wrong = 0;
    for (int i = 0; i < 100; ++i) {
        const Vec3f eye{within(-60.0f, 60.0f), within(-60.0f, 60.0f), within(20.0f, 60.0f)};
        const Vec3f from{within(1.0f, 11.0f), within(1.0f, 8.0f), within(1.0f, 14.0f)}, to{within(-9.0f, 21.0f), within(-9.0f, 18.0f), within(-9.0f, 24.0f)};
        Vec3i last = cell_of(eye, from);
        // The pointer moves in small steps, and so does the cell, also across the edge.
        constexpr int kSteps = 4000;
        int farthest = 0;
        for (int k = 0; k <= kSteps; ++k) {
            const Vec3f at = from + (to - from) * (static_cast<float>(k) / kSteps);
            const Vec3i cell = cell_of(eye, at);
            outside += !(cell == clamp(cell, Vec3i{}, size - Vec3i{1, 1, 1}));
            if (const auto hit = raycast_far_wall(size, {eye, at - eye})) {
                ++through;
                wrong += !(hit->cell == cell);
            } else {
                ++past;
            }
            farthest = std::max({farthest, std::abs(cell.x - last.x), std::abs(cell.y - last.y), std::abs(cell.z - last.z)});
            last = cell;
        }
        CHECK(farthest <= 1);
    }
    CHECK(outside == 0);
    CHECK(wrong == 0);
    CHECK(through > 1000);
    CHECK(past > 1000);
}

TEST_CASE("undo, redo and memory bound") {
    History h(new_document({64, 64, 64}), size_t{64 * 64 * 64} * 5);
    const Document first = h.current();
    h.commit(with_model(h.current(), 0, random_model({64, 64, 64}, 1, 10)));
    CHECK(h.modified());
    h.mark_saved();
    h.undo();
    CHECK(same_content(h.current(), first));
    CHECK(h.modified());
    h.redo();
    CHECK_FALSE(h.modified());
    for (unsigned i = 0; i < 40; ++i) h.commit(with_model(h.current(), 0, random_model({64, 64, 64}, i, 10)));
    int steps = 0;
    while (h.can_undo()) h.undo(), ++steps;
    CHECK(steps >= 2);
    CHECK(steps <= 6);
    CHECK(h.modified());
}

TEST_CASE("scene edits") {
    Document d = new_document({4, 4, 4});
    d = with_model(d, 0, solid({4, 4, 4}, 1));
    const Added linked = duplicate_linked(d, 2, 0, {10, 0, 0});
    CHECK(linked.doc.models.size() == 1);
    const Added unique = duplicate_unique(d, 2, 0, {10, 0, 0});
    CHECK(unique.doc.models.size() == 2);
    CHECK(flatten(linked.doc, 0).size() == 2);

    const std::vector<int> both{2, linked.node};
    const Added group = group_nodes(linked.doc, both);
    CHECK(flatten(group.doc, 0).size() == 2);
    const Document moved = with_transform(group.doc, group.node, 0, {quarter_turn(2), {0, 0, 5}});
    const Document flat = ungroup(moved, group.node);
    const auto a = flatten(moved, 0), b = flatten(flat, 0);
    REQUIRE(a.size() == b.size());
    for (size_t i = 0; i < a.size(); ++i) CHECK(a[i].transform == b[i].transform);

    CHECK(flatten(remove_nodes(unique.doc, std::vector<int>{unique.node}), 0).size() == 1);
    CHECK(remove_nodes(unique.doc, std::vector<int>{2}).models.size() == 1);
    const Document empty = remove_nodes(d, std::vector<int>{2});
    CHECK(flatten(empty, 0).empty());
    CHECK(survives_files(empty));

    // One object alone stays where it is, and is shown whatever is hidden above it.
    const Document kept = only_with(with_visibility(with_visibility(moved, group.node, false), unique.node, false), unique.node);
    const std::vector<Instance> left = flatten(kept, 0);
    REQUIRE(left.size() == 1);
    CHECK(left[0].node == unique.node);
    CHECK(left[0].visible);
    CHECK(left[0].transform == std::find_if(a.begin(), a.end(), [&](const Instance& i) { return i.node == unique.node; })->transform);
    CHECK(kept.models.size() == 1);
    CHECK(survives_files(kept));
    CHECK(flatten(only_with(moved, group.node), 0).size() == flatten(only_with(moved, unique.node), 0).size() + 1);

    CHECK_FALSE(flatten(with_visibility(d, 2, false), 0)[0].visible);
}

namespace {

// Two objects in a turned group that moves at frames 5 and 9, one of them moving at 3 and 7 as well.
struct Moving {
    Document doc;
    int group = 0, first = 2, second = 0;
};
Moving moving_group() {
    const Added copy = duplicate_linked(with_model(new_document({4, 4, 4}), 0, solid({4, 4, 4}, 1)), 2, 0, {10, 0, 0});
    const Added group = group_nodes(copy.doc, std::vector<int>{2, copy.node});
    Document d = group.doc;
    for (const auto& [node, frame, at] : {std::tuple{group.node, 0, Vec3i{1, 2, 3}}, {group.node, 5, Vec3i{4, 0, 0}}, {group.node, 9, Vec3i{0, -7, 1}}, {copy.node, 3, Vec3i{12, 0, 0}}, {copy.node, 7, Vec3i{12, 6, 0}}}) {
        d = with_transform_key(d, node, frame);
        d = with_transform(d, node, frame, {node == group.node ? quarter_turn(2) : Rotation{}, at});
    }
    return {d, group.node, 2, copy.node};
}

}  // namespace

TEST_CASE("ungrouping keeps every frame and what was hidden") {
    const Moving m = moving_group();
    const Document flat = ungroup(m.doc, m.group);
    for (int frame = 0; frame < 12; ++frame) {
        CAPTURE(frame);
        const auto a = flatten(m.doc, frame), b = flatten(flat, frame);
        REQUIRE(a.size() == b.size());
        for (size_t i = 0; i < a.size(); ++i) CHECK(a[i] == b[i]);
    }
    CHECK_FALSE(flatten(ungroup(with_visibility(m.doc, m.group, false), m.group), 0)[0].visible);
}

TEST_CASE("a copy of a moving object keeps its distance in every frame") {
    const Moving m = moving_group();
    for (const bool linked : {true, false}) {
        const Added copy = linked ? duplicate_linked(m.doc, m.second, 0, {0, 5, 0}) : duplicate_unique(m.doc, m.second, 0, {0, 5, 0});
        CHECK(copy.doc.models.size() == (linked ? 1 : 2));
        const auto low = [&](int node, int frame) { return node_bounds(copy.doc, node, frame)->lo; };
        for (int frame = 0; frame < 12; ++frame) CHECK(low(copy.node, frame) - low(m.second, frame) == Vec3i{0, 5, 0});
    }
}

TEST_CASE("a copy with voxels of its own shares them between its frames") {
    Document d = with_model(new_document({4, 4, 4}), 0, solid({4, 4, 4}, 1));
    // The same voxels at frames 0 and 8, and others in between.
    d = with_model_key(d, 2, 4);
    std::get<ShapeNode>(d.nodes.at(3)).keys.push_back({8, 0, {}});
    const Added copy = duplicate_unique(d, 2, 0, {9, 0, 0});
    CHECK(copy.doc.models.size() == 4);
    const auto& keys = std::get<ShapeNode>(copy.doc.nodes.at(transform_node(copy.doc, copy.node).child)).keys;
    CHECK(keys[0].model == keys[2].model);
    CHECK_FALSE(are_linked(copy.doc, std::array{2, copy.node}));
}

TEST_CASE("a video plays an animation over and over") {
    const Document still = new_document({2, 2, 2});
    CHECK(in_whole_loops(still, 120, 30) == 120);
    CHECK(frame_at(still, 77, 30) == 0);
    // 12 frames at 8 a second take 45 pictures.
    const Document moving = with_transform_key(still, 2, 11);
    CHECK(in_whole_loops(moving, 120, 30) == 135);
    CHECK(in_whole_loops(moving, 100, 30) == 90);
    CHECK(in_whole_loops(moving, 2, 30) == 45);
    CHECK(frame_at(moving, 3, 30) == 0);
    CHECK(frame_at(moving, 4, 30) == 1);
    CHECK(frame_at(moving, 44, 30) == 11);
    CHECK(frame_at(moving, 45, 30) == 0);
    // Faster than the video, it leaves frames out.
    const Document fast = with_frame_rate(with_transform_key(still, 2, 1), 60);
    CHECK(in_whole_loops(fast, 2, 30) == 2);
    CHECK(frame_at(fast, 1, 30) == 0);
    const Document longest = with_transform_key(still, 2, kMaxFrame);
    CHECK(in_whole_loops(longest, 2, 30) == (int64_t{kMaxFrame} + 1) * 30 / 8);
    CHECK(frame_at(longest, 3932163, 30) == kMaxFrame);
}

namespace {

std::vector<std::byte> bytes_of(std::initializer_list<int> values) {
    std::vector<std::byte> out;
    for (const int v : values) out.push_back(static_cast<std::byte>(v));
    return out;
}

TEST_CASE("the units of a video stream are told apart") {
    const auto stream = bytes_of({0, 0, 0, 1, 0x67, 1, 0, 2, 0, 0, 1, 0x68, 3, 0, 0, 0, 1, 0x65, 0, 0, 3, 1});
    const auto units = h264_units(stream);
    REQUIRE(units.size() == 3);
    CHECK(std::vector(units[0].begin(), units[0].end()) == bytes_of({0x67, 1, 0, 2}));
    CHECK(std::vector(units[1].begin(), units[1].end()) == bytes_of({0x68, 3}));
    CHECK(std::vector(units[2].begin(), units[2].end()) == bytes_of({0x65, 0, 0, 3, 1}));
    CHECK(h264_units(bytes_of({1, 2, 3})).empty());
}

TEST_CASE("a video says which colors it has") {
    CHECK(with_bt709(bytes_of({0x67, 0x42, 0xc0, 0x0a, 0xa6, 0x85, 0x27, 0x88, 0x88, 0x40})) == bytes_of({0x67, 0x42, 0xc0, 0x0a, 0xa6, 0x85, 0x27, 0x88, 0x88, 0x9a, 0x80, 0x80, 0x80, 0x81}));
    CHECK(with_bt709(bytes_of({0x67, 0x42, 0, 0, 3, 1, 0x88, 0x40})) == bytes_of({0x67, 0x42, 0, 0, 3, 1, 0x88, 0x9a, 0x80, 0x80, 0x80, 0x81}));
    CHECK_THROWS_AS(with_bt709(bytes_of({0x67, 0, 0, 0})), InvalidArgument);
    CHECK_THROWS_AS(mp4_index({64, 48, 30, {}, {}, {}, {}}), InvalidArgument);
}

ReadGif gif_of(int width, int height, int rate, bool see_through, const std::vector<std::vector<Rgba>>& pictures) {
    GifEncoder gif(width, height, rate, see_through);
    std::vector<std::byte> bytes = gif.begin();
    for (const auto& p : pictures) std::ranges::copy(gif.add(p), std::back_inserter(bytes));
    std::ranges::copy(GifEncoder::end(), std::back_inserter(bytes));
    return GifReader(bytes).read();
}

double difference(const std::vector<Rgba>& a, const std::vector<Rgba>& b) {
    double sum = 0.0;
    for (size_t i = 0; i < a.size(); ++i) sum += std::abs(a[i].r - b[i].r) + std::abs(a[i].g - b[i].g) + std::abs(a[i].b - b[i].b);
    return sum / static_cast<double>(3 * a.size());
}

}  // namespace

TEST_CASE("a GIF with few colors is exact, however long its codes get") {
    std::mt19937 random(7);
    for (const int width : {1, 2, 3, 100, 253, 254, 255, 256, 257, 511, 765, 766, 767, 768, 1789, 1790, 1791, 1792, 3837, 3838, 3839, 3840, 3841, 9000}) {
        for (const unsigned colors : {1u, 2u, 200u}) {
            std::vector<Rgba> picture;
            for (int i = 0; i < width * 3; ++i) {
                const auto c = static_cast<uint8_t>(random() % colors);
                picture.push_back({c, static_cast<uint8_t>(c / 2), 9, 255});
            }
            const ReadGif gif = gif_of(width, 3, 30, false, {picture});
            CHECK(gif.width == width);
            CHECK(gif.height == 3);
            REQUIRE(gif.pictures.size() == 1);
            CHECK(gif.pictures[0] == picture);
        }
    }
}

TEST_CASE("a GIF keeps its time, and changes only what moves") {
    const Rgba red{200, 0, 0, 255}, blue{0, 0, 200, 255}, almost_red{201, 1, 0, 255};
    const std::vector<std::vector<Rgba>> pictures{{red, red}, {red, blue}, {almost_red, red}, {blue, red}};
    const ReadGif gif = gif_of(2, 1, 30, false, pictures);
    CHECK(gif.delays == std::vector{3, 4, 3, 3});
    CHECK(gif.pictures == std::vector<std::vector<Rgba>>{{red, red}, {red, blue}, {red, red}, {blue, red}});
    // Small steps add up, so they are drawn at some time.
    std::vector<std::vector<Rgba>> slow;
    for (int i = 0; i < 100; ++i) slow.push_back({Rgba{static_cast<uint8_t>(i), 0, 0, 255}});
    const ReadGif faded = gif_of(1, 1, 20, false, slow);
    for (size_t i = 0; i < slow.size(); ++i) CHECK(std::abs(faded.pictures[i][0].r - slow[i][0].r) <= 2);
}

TEST_CASE("a GIF can be see-through") {
    const Rgba red{200, 0, 0, 255}, faint{200, 0, 0, 100}, strong{200, 0, 0, 200}, nothing{};
    const ReadGif gif = gif_of(3, 1, 10, true, {{red, red, red}, {nothing, faint, strong}, {red, nothing, nothing}});
    CHECK(gif.pictures == std::vector<std::vector<Rgba>>{{red, red, red}, {nothing, nothing, red}, {red, nothing, nothing}});
}

TEST_CASE("a GIF mixes the colors it has not got") {
    constexpr int kSize = 128;
    std::vector<Rgba> smooth;
    for (int y = 0; y < kSize; ++y)
        for (int x = 0; x < kSize; ++x) smooth.push_back({static_cast<uint8_t>(x * 2), static_cast<uint8_t>(y * 2), static_cast<uint8_t>(255 - x - y), 255});
    const std::vector<Rgba> got = gif_of(kSize, kSize, 30, false, {smooth}).pictures.at(0);
    CHECK(difference(got, smooth) < 8.0);
    // From further away it looks the same.
    const auto blurred = [](const std::vector<Rgba>& in) {
        std::vector<Rgba> out;
        for (int y = 0; y < kSize; y += 8)
            for (int x = 0; x < kSize; x += 8) {
                std::array<int, 3> sum{};
                for (int i = 0; i < 64; ++i) {
                    const Rgba c = in[static_cast<size_t>((y + i / 8) * kSize + x + i % 8)];
                    sum[0] += c.r, sum[1] += c.g, sum[2] += c.b;
                }
                out.push_back({static_cast<uint8_t>(sum[0] / 64), static_cast<uint8_t>(sum[1] / 64), static_cast<uint8_t>(sum[2] / 64), 255});
            }
        return out;
    };
    CHECK(difference(blurred(got), blurred(smooth)) < 2.0);
}

TEST_CASE("a GIF refuses what it cannot hold") {
    CHECK_THROWS_AS(GifEncoder(0, 4, 30, false), InvalidArgument);
    CHECK_THROWS_AS(GifEncoder(4, 65536, 30, false), InvalidArgument);
    CHECK_THROWS_AS(GifEncoder(4, 4, 0, false), InvalidArgument);
    CHECK_THROWS_AS(GifEncoder(4, 4, 51, false), InvalidArgument);
    GifEncoder gif(4, 4, 30, false);
    CHECK_THROWS_AS(gif.add(std::vector<Rgba>(15)), InvalidArgument);
}

TEST_CASE("turning several objects keeps them together") {
    const Moving m = moving_group();
    const Added other = duplicate_linked(m.doc, m.second, 6, {0, 9, 2});
    const std::vector<int> nodes{m.first, m.second, other.node};
    const Rotation turn = quarter_turn(1);
    const Vec3i pivot{3, -2, 5};
    const auto after = [&](const Box& b) {
        const Vec3i lo = turn * (b.lo - pivot) + pivot, hi = turn * (b.hi - pivot) + pivot;
        return Box{min(lo, hi), max(lo, hi)};
    };
    const Document d = turned_nodes(other.doc, nodes, 6, turn, pivot * 2);
    for (const int n : nodes) CHECK(node_bounds(d, n, 6) == after(*node_bounds(other.doc, n, 6)));
    CHECK(node_bounds(d, nodes, 6) == after(*node_bounds(other.doc, nodes, 6)));

    // The middle of an odd number of voxels is inside of one.
    const Added odd = add_instance(new_document({1, 1, 1}), VoxelModel({5, 3, 7}), {10, 20, 30});
    const Box room = *node_bounds(odd.doc, odd.node, 0);
    const Box turned = *node_bounds(turned_nodes(odd.doc, std::array{odd.node}, 0, quarter_turn(2), room.lo + room.hi), odd.node, 0);
    CHECK(turned.lo + turned.hi == room.lo + room.hi);
    CHECK(turned.size() == Vec3i{3, 5, 7});
    CHECK_THROWS_WITH_AS(turned_nodes(odd.doc, std::array{odd.node}, 0, quarter_turn(2), {1, 0, 0}), doctest::Contains("off the grid"), InvalidArgument);
}

TEST_CASE("new and combined objects stand where they should when the whole scene is moved") {
    const Document d = with_model(new_document({4, 4, 4}), 0, random_model({4, 4, 4}, 3, 50));
    const Document turned = with_transform(with_transform_key(d, kRootNode, 3), kRootNode, 3, {quarter_turn(2), {0, 100, 7}});
    const Added added = add_instance(turned, solid({2, 3, 4}, 1), {10, 20, 30}, 3);
    CHECK(flatten(added.doc, 3).back().transform == Transform{{}, {10, 20, 30}});
    const Added combined = combined_nodes(turned, std::array{2}, 3, Boolean::Union);
    CHECK(node_bounds(combined.doc, combined.node, 3) == node_bounds(turned, 2, 3));
    CHECK(*combined.doc.models.back() == transformed(*d.models[0], quarter_turn(2)));
}

TEST_CASE("bounds of a group are those of its objects") {
    const Moving m = moving_group();
    for (const int frame : {0, 4, 8}) {
        const auto group = node_bounds(m.doc, m.group, frame).value(), a = node_bounds(m.doc, m.first, frame).value(), b = node_bounds(m.doc, m.second, frame).value();
        CHECK(group == joined(a, b));
    }
}

TEST_CASE("the reader drops what the scene does not reach and gives the root a group") {
    Document d = new_document({3, 3, 3});
    Document stray = d;
    stray.nodes[40] = ShapeNode{{}, {ModelKey{0, 0, {}}}};
    CHECK(same_content(read_vox(write_vox(stray)), d));
    CHECK(same_content(read_vxlr(write_vxlr(stray)), d));

    Document bare = d;
    bare.nodes = {{0, TransformNode{{}, 1, {TransformKey{0, {{}, {5, 6, 7}}, {}}}}}, {1, ShapeNode{{}, {ModelKey{0, 0, {}}}}}};
    const Document read = read_vox(write_vox(bare));
    CHECK(same_content(read_vxlr(write_vxlr(bare)), read));
    CHECK(root_group(read).children.size() == 1);
    REQUIRE(flatten(read, 0).size() == 1);
    CHECK(flatten(read, 0)[0].transform.translation == Vec3i{5, 6, 7});
    CHECK(survives_files(read));

    std::vector<std::byte> bytes = write_vox(d);
    constexpr std::string_view kShape = "nSHP";
    const auto shape = std::search(bytes.begin(), bytes.end(), kShape.begin(), kShape.end(), [](std::byte b, char c) { return std::to_integer<char>(b) == c; });
    REQUIRE(shape != bytes.end());
    shape[15] = std::byte{2};
    CHECK_THROWS_WITH_AS(read_vox(bytes), "node id out of range: 33554435", VoxFormatError);
}

TEST_CASE("positions of nested groups in a file may not add up too far") {
    const auto nested = [](int groups, Vec3i each) {
        Document d = with_model(new_document({1, 1, 1}), 0, solid({1, 1, 1}, 1));
        std::vector<int> nodes{2};
        for (int i = 0; i < groups; ++i) {
            Added g = group_nodes(d, std::array{nodes.back()});
            d = std::move(g.doc);
            nodes.push_back(g.node);
        }
        for (int i = 1; i <= groups; ++i) std::get<TransformNode>(d.nodes.at(nodes[static_cast<size_t>(i)])).keys[0].transform.translation = each;
        return d;
    };
    const Document close = nested(16, {0, 0, -kMaxPosition / 16});
    CHECK(survives_files(close));
    CHECK_THROWS_AS(read_vox(write_vox(nested(17, {0, 0, -kMaxPosition / 16}))), VoxFormatError);
    CHECK_THROWS_AS(read_vox(write_vox(nested(120, {kMaxPosition, 0, 0}))), VoxFormatError);
    CHECK_THROWS_AS(read_vxlr(write_vxlr(nested(17, {0, 0, -kMaxPosition / 16}))), VoxFormatError);
}

TEST_CASE("whatever an edit makes can be saved and opened again") {
        const Document little = with_model(new_document({1, 1, 1}), 0, solid({1, 1, 1}, 1)), large = with_model(little, 0, solid({300, 1, 1}, 1));
    for (const Document& d : {little, large}) {
        const Document distant = moved_nodes(d, std::array{2}, 0, {-kMaxPosition, kMaxPosition, 0});
        CHECK(survives_files(distant));
        CHECK_THROWS_AS(moved_nodes(distant, std::array{2}, 0, {0, 1, 0}), SceneError);
        CHECK_THROWS_AS(moved_nodes(distant, std::array{2}, 0, {std::numeric_limits<int>::min(), std::numeric_limits<int>::max(), 0}), SceneError);
        CHECK_THROWS_AS(turned_nodes(distant, std::array{2}, 0, quarter_turn(2), {2 * kMaxPosition, 0, 0}), SceneError);
        CHECK_THROWS_AS(add_instance(d, VoxelModel({1, 1, 1}), {0, 0, kMaxPosition + 1}), SceneError);
        CHECK_THROWS_AS(duplicate_linked(distant, 2, 0, {0, 1, 0}), SceneError);
        const Added outside = group_nodes(distant, std::array{2});
        CHECK_THROWS_AS(moved_nodes(outside.doc, std::array{outside.node}, 0, {0, 1, 0}), SceneError);

        Document deep = d;
        int node = 2, groups = 0;
        try {
            for (; groups < 200; ++groups) {
                Added g = group_nodes(deep, std::array{node});
                deep = std::move(g.doc);
                node = g.node;
            }
        } catch (const SceneError&) {
        }
        CHECK(groups == 126);
        CHECK(survives_files(deep));
        CHECK_THROWS_AS(with_scene(d, deep, "deep"), SceneError);
    }
    CHECK_THROWS_AS(with_transform_key(little, 2, kMaxFrame + 1), InvalidArgument);

    Document wide = little;
    for (int i = 0; i < 32; ++i) wide = add_instance(wide, VoxelModel({4096, 4096, 2048}), {}).doc;
    CHECK(survives_files(wide));
    CHECK_THROWS_AS(write_vox(add_instance(wide, VoxelModel({4096, 4096, 2048}), {}).doc), VoxFormatError);

    Document high = little;
    high.nodes[1 << 24] = high.nodes.at(3);
    std::get<TransformNode>(high.nodes.at(2)).child = 1 << 24;
    high.nodes.erase(3);
    CHECK(survives_files(high));
    CHECK(flatten(read_vox(write_vox(add_instance(high, VoxelModel({2, 2, 2}), {5, 6, 7}).doc)), 0) == flatten(add_instance(little, VoxelModel({2, 2, 2}), {5, 6, 7}).doc, 0));
}

TEST_CASE("tags are added, renamed, joined and removed") {
    Document d = add_instance(new_document({2, 2, 2}), VoxelModel({2, 2, 2}), {5, 0, 0}).doc;
    const std::vector<int> first{2}, both{2, 4};
    using Tags = std::vector<std::string>;
    d = with_tag(with_tag(d, both, " garden "), first, "lights");
    CHECK(tags_of(d, 2) == Tags{"garden", "lights"});
    CHECK(tags_of(d, 4) == Tags{"garden"});
    CHECK(tagged_nodes(d, "garden") == both);
    CHECK(same_content(with_tag(d, both, "garden"), d));
    CHECK(survives_files(d));
    CHECK(all_tags(with_renamed_tag(d, "garden", "yard")) == Tags{"lights", "yard"});
    CHECK(tags_of(with_renamed_tag(d, "garden", "lights"), 2) == Tags{"lights"});
    CHECK(same_content(with_renamed_tag(d, "garden", "garden"), d));
    CHECK(all_tags(without_tag(d, both, "garden")) == Tags{"lights"});
    CHECK(transform_node(without_tag(d, both, "garden"), 4).attributes.empty());
    CHECK_THROWS_AS(with_tag(d, both, "  "), InvalidArgument);
    CHECK_THROWS_AS(with_renamed_tag(d, "garden", ""), InvalidArgument);
}

TEST_CASE("an object only grows as far as it can") {
    const auto grown = [](Vec3i size, const Box& cells) {
        const Patch p = with_room({{}, VoxelModel(size)}, cells);
        return moved(p.voxels.box(), p.origin);
    };
    CHECK(grown({4, 4, 4}, {{-3, 1, 1}, {2, 9, 2}}) == Box{{-3, 0, 0}, {4, 9, 4}});
    CHECK(grown({kMaxModelSize - 2, 4, 4}, {{-5, 0, 0}, {kMaxModelSize, 1, 1}}) == Box{{-2, 0, 0}, {kMaxModelSize - 2, 4, 4}});
    CHECK(grown({4096, 4096, 2000}, {{0, -4, 0}, {4099, 1, 3000}}) == Box{{0, -4, 0}, {4099, 4096, 2044}});
}

TEST_CASE("blank tags in a file are ignored") {
    Added g = group_nodes(new_document({2, 2, 2}), std::array{2});
    std::get<TransformNode>(g.doc.nodes.at(g.node)).attributes["_vxl_tags"] = "  \n garden \n\n";
    const Document d = read_vox(write_vox(g.doc));
    using Tags = std::vector<std::string>;
    CHECK(tags_of(d, g.node) == Tags{"garden"});
    CHECK(tags_of(ungroup(d, g.node), 2) == Tags{"garden"});
    CHECK(all_tags(without_tag(d, std::array{g.node}, "garden")).empty());
}

TEST_CASE("filling closes exactly what cannot be reached from outside") {
    std::mt19937 rng(3);
    const Vec3i size{70, 40, 55}, one{1, 1, 1};
    const auto cell = [&] { return Vec3i{static_cast<int>(rng() % 70), static_cast<int>(rng() % 40), static_cast<int>(rng() % 55)}; };
    for (int round = 0; round < 12; ++round) {
        VoxelModel m(size);
        for (int i = 0; i < 4; ++i) {
            const Box box = box_between(cell(), cell()), inside{box.lo + one, box.hi - one};
            m = add(m, std::array{colored({box}, 4)});
            if (touches(inside, inside)) m = erase(m, std::array{colored({inside}, 1)});
        }
        for (int i = 0; i < round; ++i) m.set(cell(), 0);
        VoxelModel air(size + one * 2);
        std::vector<Vec3i> open{{}};
        while (!open.empty()) {
            const Vec3i from = open.back();
            open.pop_back();
            for (int a = 0; a < 6; ++a)
                if (const Vec3i p = from + unit_axis(a / 2) * (a % 2 ? 1 : -1); air.contains(p) && !air.at(p) && !m.get(p - one)) air.set(p, 1), open.push_back(p);
        }
        const VoxelModel full = filled(m);
        int wrong = 0;
        for_each_cell(size, [&](Vec3i p) { wrong += (full.at(p) == 0) != (air.at(p + one) != 0); });
        CHECK(wrong == 0);
    }
}

TEST_CASE("edges move by round distances") {
    const auto within = [](const VoxelModel& m, Vec3i p, int reach, const auto& counts) {
        for (int z = -reach; z <= reach; ++z)
            for (int y = -reach; y <= reach; ++y)
                for (int x = -reach; x <= reach; ++x)
                    if (const Vec3i d{x, y, z}; dot(d, d) <= reach * reach && counts(m.get(p + d), p + d)) return true;
        return false;
    };
    for (const int reach : {1, 2, 3, 5}) {
        CAPTURE(reach);
        const VoxelModel sparse = random_model({9, 7, 11}, 5, 2), dense = random_model({13, 12, 10}, 6, 97), marks = random_model({13, 12, 10}, 7, 30);
        const Patch grown = dilated(sparse, reach);
        const VoxelModel shrunk = eroded(dense, reach), thin = feathered(dense, reach);
        const VoxelModel chosen = [&] { VoxelModel m(dense.size()); for_each_voxel(marks, [&](Vec3i p, uint8_t) { if (dense.at(p)) m.set(p, 1); }); return m; }();
        const VoxelModel more = dilated_marks(dense, chosen, reach), fewer = eroded_marks(dense, chosen, reach);
        int wrong = 0;
        for_each_cell(grown.voxels.size(), [&](Vec3i p) { wrong += (grown.voxels.at(p) != 0) != within(sparse, p + grown.origin, reach, [](uint8_t c, Vec3i) { return c != 0; }); });
        for_each_voxel(sparse, [&](Vec3i p, uint8_t c) { wrong += grown.voxels.get(p - grown.origin) != c; });
        for_each_voxel(dense, [&](Vec3i p, uint8_t c) {
            const bool near_air = within(dense, p, reach, [](uint8_t n, Vec3i) { return n == 0; });
            wrong += shrunk.at(p) != (near_air ? 0 : c);
            wrong += thin.at(p) != c && !near_air;
            wrong += (more.at(p) != 0) != within(chosen, p, reach, [](uint8_t n, Vec3i) { return n != 0; });
            const bool near_rest = within(chosen, p, reach, [&](uint8_t n, Vec3i q) { return n == 0 && dense.get(q) != 0; });
            wrong += (fewer.at(p) != 0) != (chosen.at(p) != 0 && !near_rest);
        });
        CHECK(wrong == 0);
    }
    // The space grows only as far as it can, and only where it must.
    CHECK(dilated(solid({4, 4, 4}, 3), 2).voxels.size() == Vec3i{8, 8, 8});
    CHECK(dilated(solid({4, 4, 4}, 3), 2).origin == Vec3i{-2, -2, -2});
    CHECK(dilated(with_box(VoxelModel({9, 9, 9}), {4, 4, 4}, {4, 4, 4}, 3), 2).voxels.size() == Vec3i{9, 9, 9});
    CHECK(dilated(solid({kMaxModelSize, 1, 3}, 3), 2).voxels.size() == Vec3i{kMaxModelSize, 5, 7});
    VoxelModel widest({kMaxModelSize, kMaxModelSize, 128});
    widest.set({9, 9, 127}, 1);
    CHECK(dilated(widest, 2).voxels.size() == widest.size());
    // Everything selected has no edge.
    const VoxelModel block = solid({5, 5, 5}, 2), all = solid({5, 5, 5}, 1);
    CHECK(eroded_marks(block, all, 3) == all);
    CHECK(feathered_marks(block, all, 3) == all);
    CHECK_THROWS_AS(eroded(block, 0), InvalidArgument);
    CHECK_THROWS_AS(dilated(block, kMaxReach + 1), InvalidArgument);

    const VoxelModel large = solid({40, 40, 40}, 2), soft = feathered(large, 4);
    const auto kept = [&](int depth) { int n = 0; for (int x = 8; x < 32; ++x) for (int y = 8; y < 32; ++y) n += soft.at({x, y, depth}) != 0; return static_cast<double>(n) / (24.0 * 24.0); };
    for (int depth = 0; depth < 6; ++depth) CHECK(kept(depth) == doctest::Approx(std::min(1.0, 0.2 * (depth + 1))).epsilon(0.12));
}

TEST_CASE("objects combine like shapes") {
    // Three boxes along x, at 0 to 2, 2 to 4 and 4 to 5. The rows below start at -1.
    Document d = with_model(new_document({3, 2, 2}), 0, solid({3, 2, 2}, 1));
    d = with_transform(d, 2, 0, {{}, {1, 1, 1}});
    const Added second = add_instance(d, solid({3, 2, 2}, 2), {3, 1, 1});
    const Added third = add_instance(second.doc, solid({2, 2, 2}, 3), {5, 1, 1});
    d = with_name(third.doc, second.node, "middle");
    const std::vector<int> all{2, second.node, third.node}, pair{second.node, 2};
    const auto cells = [&](std::span<const int> nodes, Boolean how) {
        const Added r = combined_nodes(d, nodes, 0, how);
        const auto shown = flatten(r.doc, 0);
        const auto it = std::find_if(shown.begin(), shown.end(), [&](const Instance& i) { return i.node == r.node; });
        REQUIRE(it != shown.end());
        const VoxelModel& m = *r.doc.models[static_cast<size_t>(it->model)];
        std::string row;
        for (int x = -1; x < 8; ++x) {
            uint8_t found = 0;
            for_each_voxel(m, [&](Vec3i p, uint8_t c) { if (world_cell(*it, m.size(), p) == Vec3i{x, 0, 0}) found = c; });
            row += found ? static_cast<char>('0' + found) : '.';
        }
        return row;
    };
    CHECK(cells(all, Boolean::Union) == ".112233..");
    CHECK(cells(all, Boolean::Exclude) == ".11.2.3..");
    CHECK(cells(pair, Boolean::Subtract) == "....22...");
    CHECK(cells(std::vector{2, second.node}, Boolean::Subtract) == ".11......");
    CHECK(cells(pair, Boolean::Intersect) == "...2.....");
    CHECK(cells(std::vector{2, second.node}, Boolean::Intersect) == "...1.....");
    CHECK_THROWS_AS(combined_nodes(d, std::vector{2, third.node}, 0, Boolean::Intersect), SceneError);
    CHECK_THROWS_AS(combined_nodes(with_visibility(d, 2, false), all, 0, Boolean::Subtract), SceneError);

    const Added result = combined_nodes(d, pair, 0, Boolean::Subtract);
    CHECK(node_name(result.doc, result.node) == "middle");
    CHECK(flatten(result.doc, 0).size() == 2);
    // A group alone stands for what is in it.
    const Added group = group_nodes(d, all);
    CHECK(parts_of(group.doc, std::vector{group.node}) == all);
    CHECK(flatten(combined_nodes(group.doc, std::vector{group.node}, 0, Boolean::Exclude).doc, 0).size() == 1);
}

TEST_CASE("tags follow copies, groups and merges") {
    using Tags = std::vector<std::string>;
    Document d = new_document({2, 2, 2});
    d = with_model(d, 0, solid({2, 2, 2}, 1));
    d = add_instance(d, solid({2, 2, 2}, 2), {5, 0, 0}).doc;
    d = with_tag(with_tag(d, std::vector{2}, "garden"), std::vector{4}, "lights");
    const Added copy = duplicate_unique(d, 2, 0, {0, 5, 0});
    CHECK(tags_of(copy.doc, copy.node) == Tags{"garden"});
    Added group = group_nodes(d, std::vector{2, 4});
    CHECK(tags_of(group.doc, group.node).empty());
    group.doc = with_tag(group.doc, std::vector{group.node}, "yard");
    CHECK(tags_of(ungroup(group.doc, group.node), 2) == Tags{"garden", "yard"});
    const Added merged = combined_nodes(group.doc, std::vector{group.node}, 0, Boolean::Union);
    CHECK(tags_of(merged.doc, merged.node) == Tags{"garden", "lights", "yard"});
    const Added inner = combined_nodes(group.doc, std::vector{2, 4}, 0, Boolean::Union);
    CHECK(tags_of(inner.doc, inner.node) == Tags{"garden", "lights"});
}

namespace {

// The scene as a program with layers would write it. Nodes must have no attributes.
std::vector<std::byte> on_layers(const Document& doc, const std::map<int, int>& by_node, const std::map<int, Dict>& layers) {
    std::vector<std::byte> file = write_vox(doc);
    const auto get = [&](size_t at) { int32_t v; std::memcpy(&v, &file[at], 4); return v; };
    const auto put = [&](size_t at, int32_t v) { std::memcpy(&file[at], &v, 4); };
    for (size_t at = 20; at < file.size(); at += 12 + static_cast<size_t>(get(at + 4) + get(at + 8))) {
        if (std::memcmp(&file[at], "nTRN", 4) != 0) continue;
        if (const auto it = by_node.find(get(at + 12)); it != by_node.end()) put(at + 28, it->second);
    }
    const auto number = [&](size_t v) { file.resize(file.size() + 4), put(file.size() - 4, static_cast<int32_t>(v)); };
    const auto text = [&](const std::string& s) { for (const char c : s) file.push_back(static_cast<std::byte>(c)); };
    for (const auto& [id, attributes] : layers) {
        text("LAYR");
        const size_t start = file.size();
        number(0), number(0), number(static_cast<size_t>(id)), number(attributes.size());
        for (const auto& [key, value] : attributes) number(key.size()), text(key), number(value.size()), text(value);
        number(0);
        put(start, static_cast<int32_t>(file.size() - start - 8));
    }
    put(16, static_cast<int32_t>(file.size() - 20));
    return file;
}

}  // namespace

TEST_CASE("layers in a file become tags and hidden objects") {
    using Tags = std::vector<std::string>;
    const Document d = add_instance(new_document({2, 2, 2}), VoxelModel({2, 2, 2}), {5, 0, 0}).doc;
    const std::map<int, Dict> layers{{0, {}}, {1, {{"_name", "gar\nden"}, {"_hidden", "1"}}}, {2, {{"_name", "unused"}}}};

    const Document two = read_vox(on_layers(d, {{4, 1}}, layers));
    CHECK(tags_of(two, 2) == Tags{"Layer 0"});
    CHECK(tags_of(two, 4) == Tags{"gar den"});
    CHECK(all_tags(two).size() == 2);
    CHECK(flatten(two, 0)[0].visible);
    CHECK_FALSE(flatten(two, 0)[1].visible);
    CHECK(flatten(with_visibility(two, 4, true), 0)[1].visible);
    CHECK(survives_files(two));

    const Document one = read_vox(on_layers(d, {{2, 1}, {4, 1}}, layers));
    CHECK(all_tags(one).empty());
    CHECK_FALSE(flatten(one, 0)[0].visible);
    CHECK_FALSE(flatten(one, 0)[1].visible);
    // Neither a node nothing reaches nor a layer that is not described counts.
    Document stray = d;
    stray.nodes[40] = TransformNode{{}, 41, {TransformKey{}}};
    stray.nodes[41] = GroupNode{};
    CHECK(same_content(read_vox(on_layers(stray, {{40, 1}}, layers)), d));
    CHECK(same_content(read_vox(on_layers(d, {{4, 9}}, layers)), d));
}

TEST_CASE("the reader puts keys in order") {
    Document d = with_transform(with_transform_key(new_document({3, 3, 3}), 2, 4), 2, 4, {{}, {9, 0, 0}});
    Document mixed = d;
    std::reverse(std::get<TransformNode>(mixed.nodes.at(2)).keys.begin(), std::get<TransformNode>(mixed.nodes.at(2)).keys.end());
    CHECK(same_content(read_vox(write_vox(mixed)), d));
}

TEST_CASE("animation keys hold until the next key") {
    Document d = with_transform_key(new_document({4, 4, 4}), 2, 10);
    d = with_transform(d, 2, 12, {{}, {7, 0, 0}});
    CHECK(flatten(d, 9)[0].transform.translation == Vec3i{0, 0, 2});
    CHECK(flatten(d, 10)[0].transform.translation == Vec3i{7, 0, 0});
    d = with_model_key(d, 2, 3);
    CHECK(flatten(d, 2)[0].model == 0);
    CHECK(flatten(d, 3)[0].model == 1);
    CHECK(last_frame(d) == 10);
    CHECK(last_frame(without_transform_key(d, 2, 10)) == 3);
}

TEST_CASE("baked scene matches every instance under every rotation") {
    const VoxelModel m = random_model({5, 4, 7}, 11, 30);
    for (const Rotation& r : all_rotations()) {
        Document d = with_model(new_document(m.size()), 0, m);
        d = with_transform(d, 2, 0, {r, {-13, 4, 9}});
        const BrickMap map = brickmap_of_instances(d, flatten(d, 0));
        const Instance i = flatten(d, 0)[0];
        std::set<std::array<int, 3>> cells;
        for_each_voxel(m, [&](Vec3i p, uint8_t c) {
            const Vec3i w = world_cell(i, m.size(), p) - map.origin;
            cells.insert({w.x, w.y, w.z});
            CHECK(texel_at(map, w).color == c);
        });
        CHECK(static_cast<int>(cells.size()) == count(m));
        const Vec3i probe = world_cell(i, m.size(), {1, 1, 1});
        const Vec3f center = to_float(probe) + Vec3f{0.5f, 0.5f, 0.5f};
        if (m.at({1, 1, 1}) != 0) CHECK(pick_instance(d, flatten(d, 0), {center - Vec3f{0.0f, 0.0f, 20.0f}, {0.0f, 0.0f, 1.0f}}).has_value());
    }
}

TEST_CASE("wide scenes keep their shape, until they have too many bricks") {
    const VoxelModel one = solid({1, 1, 1}, 5);
    const Document close = with_model(new_document({1, 1, 1}), 0, one);
    const auto baked = [](const Document& d) { return brickmap_of_instances(d, flatten(d, 0)); };
    // Wider than a texture can be, but files hold it.
    CHECK(baked(add_instance(close, one, {99999, 0, 0}).doc).bricks == Vec3i{12500, 1, 1});
    CHECK_THROWS_AS(baked(add_instance(close, one, {99999, 99999, 0}).doc), InvalidArgument);
    // In 64 bits, the number of bricks between these starts over and looks small.
    const Vec3i bricks{3256315, 3369209, 1681378};
    Document distant = close;
    for (const Vec3i b : {Vec3i{}, Vec3i{2542169, 3, 0}, bricks - Vec3i{1, 1, 1}}) distant = add_instance(distant, one, (b - bricks / 2) * kBrickSize).doc;
    CHECK_THROWS_AS(baked(read_vox(write_vox(distant))), InvalidArgument);
}

TEST_CASE("brick distances are exact") {
    for (const auto& [size, first, second] : {std::tuple{Vec3i{128, 96, 64}, Vec3i{3, 90, 60}, Vec3i{120, 10, 5}}, {Vec3i{2000, 3, 40}, Vec3i{900, 1, 39}, Vec3i{990, 2, 0}}, {Vec3i{5, 300, 700}, Vec3i{4, 299, 0}, Vec3i{0, 0, 90}}}) {
        VoxelModel m(size);
        m.set(first, 1);
        m.set(second, 2);
        const BrickMap map = brickmap_of_model(m);
        CHECK(map.atlas.size() == 2);
        size_t i = 0;
        int wrong = 0;
        for_each_cell(map.bricks, [&](Vec3i b) {
            const uint32_t e = map.index[i++];
            const auto distance = [&](Vec3i cell) {
                const Vec3i away = b - cell / kBrickSize;
                return std::max({std::abs(away.x), std::abs(away.y), std::abs(away.z)});
            };
            const int expected = std::min({distance(first), distance(second), 64});
            wrong += expected == 0 ? (e & kBrickOccupied) == 0 : e != static_cast<uint32_t>(expected);
        });
        CHECK(wrong == 0);
    }
}

TEST_CASE("greedy mesh covers exactly the exposed faces and faces outward") {
    const VoxelModel m = random_model({6, 5, 7}, 21, 45);
    int64_t exposed = 0, area = 0;
    for_each_voxel(m, [&](Vec3i p, uint8_t) {
        for (int a = 0; a < 3; ++a) exposed += (m.get(p + unit_axis(a)) == 0) + (m.get(p - unit_axis(a)) == 0);
    });
    for (const Quad& q : greedy_mesh(m)) {
        const Vec3i n = cross(q.corners[1] - q.corners[0], q.corners[2] - q.corners[1]);
        area += std::abs(n.x) + std::abs(n.y) + std::abs(n.z);
        CHECK(dot(n, q.normal) > 0);
    }
    CHECK(area == exposed);
    CHECK(greedy_mesh(solid({9, 9, 9}, 4)).size() == 6);
    Document d = with_model(new_document(m.size()), 0, m);
    d = with_transform(d, 2, 0, {reflection(0), {}});
    for (const Quad& q : scene_mesh(d, 0)) CHECK(dot(cross(q.corners[1] - q.corners[0], q.corners[2] - q.corners[1]), q.normal) > 0);
}

TEST_CASE("every ready-made material survives a file") {
    for (const ReadyMaterial& ready : kReadyMaterials) {
        CAPTURE(ready.name);
        // On top of any other material's keys.
        for (const ReadyMaterial& before : kReadyMaterials) {
            const Material m = material_from(with_material(with_material({}, before.material), ready.material));
            CHECK(m.kind == ready.material.kind);
            CHECK(m.roughness == doctest::Approx(ready.material.roughness));
            CHECK(m.refraction == doctest::Approx(ready.material.refraction));
            CHECK(m.density == doctest::Approx(ready.material.density));
            CHECK(radiance_of(m) == doctest::Approx(radiance_of(ready.material)));
        }
    }
    CHECK(material_from({{"_type", "_blend"}, {"_rough", "0.31"}, {"_ior", "0.8"}}).kind == MaterialKind::Plastic);
}

TEST_CASE("materials and render settings keep unknown keys") {
    const Dict d{{"_type", "_emit"}, {"_weight", "0.5"}, {"_flux", "2"}, {"_other", "x"}};
    const Material m = material_from(d);
    CHECK(m.kind == MaterialKind::Emissive);
    CHECK(m.emission == doctest::Approx(0.5f));
    CHECK(with_material(d, m).at("_other") == "x");
    CHECK(material_from(with_material(d, m)).power == doctest::Approx(2.0f));
    CHECK_THROWS_AS(material_from({{"_rough", "abc"}}), VoxFormatError);

    RenderSettings s;
    s.sun_elevation = 12.5f;
    s.sky = SkyKind::Atmosphere;
    s.ground = false;
    s.aperture = 0.25f;
    const auto objects = with_render_settings({{{"_type", "_unknown"}, {"_d", "0.3"}}, {{"_type", "_fog_uni"}, {"_other", "x"}}}, s);
    CHECK(objects[0].at("_d") == "0.3");
    CHECK(objects[1].at("_other") == "x");
    const RenderSettings r = render_settings_from(objects);
    CHECK(r.sun_elevation == doctest::Approx(12.5f));
    CHECK(r.sky == SkyKind::Atmosphere);
    CHECK_FALSE(r.ground);
    CHECK(r.aperture == doctest::Approx(0.25f));
}

TEST_CASE("every render setting survives a round trip") {
    RenderSettings s;
    s.fog = 0.25f;
    s.fog_color = {0.2f, 0.4f, 0.6f};
    s.fog_forward = -0.5f;
    s.fog_height = 2.0f;
    s.scatter_bounces = 9;
    s.sun_disk = true;
    s.rayleigh = 0.75f;
    s.mie_forward = 0.5f;
    s.ozone = 0.125f;
    s.blades = 6;
    s.blade_rotation = 0.25f;
    s.vignette = 0.5f;
    s.bloom_mix = 0.25f;
    s.bloom_size = 0.75f;
    s.bloom_stretch = 0.5f;
    s.bloom_threshold = 2.0f;
    s.backdrop = Backdrop::Transparent;
    s.backdrop_color = {1.0f, 0.0f, 0.2f};
    s.show_grid = true;
    s.grid_spacing = 4.0f;
    s.show_edges = true;
    s.edge_width = 0.125f;
    s.sky_image = "skies/dusk.hdr";
    const RenderSettings r = render_settings_from(with_render_settings({}, s));
    CHECK(with_render_settings({}, r) == with_render_settings({}, s));
    CHECK(r.fog_color.y == doctest::Approx(0.4f).epsilon(0.01));
    CHECK(r.backdrop == Backdrop::Transparent);
    for (const Backdrop b : {Backdrop::Sky, Backdrop::Color, Backdrop::Transparent, Backdrop::Ground}) CHECK(render_settings_from(with_render_settings(with_render_settings({}, s), {.backdrop = b})).backdrop == b);
    CHECK(r.scatter_bounces == 9);
    CHECK(r.blades == 6);
    CHECK(r.show_edges);
    CHECK(r.sky_image == s.sky_image);
}

TEST_CASE("a scene finds its sky image from its own folder") {
    namespace fs = std::filesystem;
    const fs::path top = fs::canonical(fs::temp_directory_path()) / "voxeler_sky_test";
    fs::remove_all(top);
    for (const char* folder : {"project/scenes", "project/skies", "elsewhere"}) fs::create_directories(top / folder);
    for (const char* file : {"project/skies/dusk.hdr", "project/scenes/near.hdr", "elsewhere/other.hdr", "elsewhere/secret.txt"}) write_text(top / file, "x");
    const fs::path scene = top / "project/scenes/house.vxlr";
    const auto with = [](const std::string& image) {
        RenderSettings s;
        s.sky_image = image;
        Document d = new_document({2, 2, 2});
        d.render_objects = with_render_settings({}, s);
        return d;
    };
    const auto name_in = [](const Document& d) { return render_settings_from(d.render_objects).sky_image; };
    const auto found = [&](const std::string& image) { return sky_file(render_settings_from(with_sky_found(with(image), scene).render_objects)); };

    CHECK(name_in(with_sky_beside(with(to_utf8(top / "project/skies/dusk.hdr")), scene)) == "../skies/dusk.hdr");
    CHECK(name_in(with_sky_beside(with(to_utf8(top / "project/scenes/near.hdr")), scene)) == "near.hdr");
    CHECK(found("../skies/dusk.hdr") == top / "project/skies/dusk.hdr");
    CHECK(found("..\\skies\\dusk.hdr") == top / "project/skies/dusk.hdr");
    CHECK(found("near.hdr") == top / "project/scenes/near.hdr");

    // Whole paths are not followed, other files not read, and what is missing keeps its name.
    CHECK_FALSE(found(to_utf8(top / "elsewhere/other.hdr")));
    CHECK_FALSE(found("//server/share/other.hdr"));
    CHECK_FALSE(found("../../elsewhere/secret.txt"));
    CHECK_FALSE(found("../skies"));
    CHECK_FALSE(found(""));
    CHECK(found(to_utf8(top / "elsewhere/near.hdr")) == top / "project/scenes/near.hdr");
#ifndef _WIN32
    fs::create_symlink(top / "elsewhere/secret.txt", top / "project/scenes/link.hdr");
    CHECK_FALSE(found("link.hdr"));
#endif
    const Document missing = with_sky_found(with("../skies/dawn.hdr"), scene);
    CHECK(name_in(missing) == "../skies/dawn.hdr");
    CHECK(name_in(with_sky_beside(missing, scene)) == "../skies/dawn.hdr");
    fs::remove_all(top);
}

TEST_CASE("a look changes the light and nothing else") {
    RenderSettings s;
    s.field_of_view = 30.0f;
    s.aperture = 2.0f;
    s.bounces = 9;
    s.backdrop = Backdrop::Transparent;
    s.show_edges = true;
    s.fog = 0.5f;
    for (const Look look : {Look::Studio, Look::Daylight, Look::Sunset, Look::Night}) {
        const RenderSettings lit = with_look(s, look);
        CHECK(lit != s);
        CHECK(with_look(lit, look) == lit);
        CHECK(with_look(with_look(s, Look::Sunset), look) == lit);
        CHECK(lit.fog == 0.0f);
        CHECK(lit.field_of_view == 30.0f);
        CHECK(lit.gamma == s.gamma);
        CHECK(lit.aperture == 2.0f);
        CHECK(lit.bounces == 9);
        CHECK(lit.backdrop == Backdrop::Transparent);
        CHECK(lit.show_edges);
        // The panel shows the chosen look, also after the file is opened again.
        const RenderSettings loaded = render_settings_from(with_render_settings({}, lit));
        CHECK(with_look(loaded, look) == loaded);
    }
}

TEST_CASE("each look has the backdrop that suits it, unless another was chosen") {
    for (const auto& [look, backdrop] : {std::pair{Look::Studio, Backdrop::Ground}, std::pair{Look::Daylight, Backdrop::Sky}, std::pair{Look::Sunset, Backdrop::Sky}, std::pair{Look::Night, Backdrop::Ground}}) {
        for (const Backdrop before : {Backdrop::Sky, Backdrop::Ground}) CHECK(with_look({.backdrop = before}, look).backdrop == backdrop);
        for (const Backdrop chosen : {Backdrop::Color, Backdrop::Transparent}) CHECK(with_look({.backdrop = chosen}, look).backdrop == chosen);
    }
}

TEST_CASE("only files without render settings get the usual ones") {
    CHECK(render_settings_from({}) == usual_settings());
    CHECK(usual_settings() == with_look({}, Look::Studio));
    CHECK(render_settings_from({{{"_type", "_inf"}}}) == RenderSettings{});
}

TEST_CASE("flat stamps") {
    FlatStamp s = starter_stamp();
    CHECK(count(stamp_model(s, 3)) == 20);
    s.cells[FlatStamp::index(0, 0)] = 1;
    const VoxelModel m = stamp_model(s, 3);
    CHECK(m.size() == Vec3i{8, 8, 1});
    CHECK(m.at({0, 7, 0}) == 3);
    CHECK(count(stamp_model(inverted(s), 3)) == 64 - 21);
    CHECK(turned_clockwise(s).cells[FlatStamp::index(7, 0)] == 1);
    CHECK(turned_clockwise(turned_clockwise(turned_clockwise(turned_clockwise(s)))) == s);
    // Cells outside the size are kept for later.
    s.size = 2;
    CHECK(count(stamp_model(inverted(s), 3)) == 3);
    s.size = 8;
    CHECK(stamp_model(s, 3) == m);
    s.size = 0;
    CHECK_THROWS_AS(stamp_model(s, 3), InvalidArgument);
}

TEST_CASE("drawings lie on faces without mirroring") {
    for (int axis = 0; axis < 3; ++axis)
        for (const int sign : {-1, 1}) {
            const Vec3i n = unit_axis(axis) * sign;
            const Rotation r = turn_onto_face(n);
            CHECK(r * Vec3i{0, 0, 1} == n);
            CHECK(cross(r * Vec3i{1, 0, 0}, r * Vec3i{0, 1, 0}) == n);
            if (axis != 2) CHECK(r * Vec3i{0, 1, 0} == Vec3i{0, 0, 1});
        }
    CHECK_THROWS_AS(turn_onto_face({1, 1, 0}), InvalidArgument);
}

TEST_CASE("checksums are those of the standard") {
    const auto sum = [](std::string_view text, size_t step) {
        Sha256 out;
        for (size_t i = 0; i < text.size(); i += step) out.add(std::as_bytes(std::span(text.substr(i, step))));
        return out.finish();
    };
    CHECK(sum("", 1) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(sum("abc", 3) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(sum("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 5) == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    CHECK(sum(std::string(1000000, 'a'), 977) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    const std::filesystem::path file = std::filesystem::temp_directory_path() / "voxeler_sum_test";
    write_text(file, "abc");
    StopFlag stop = false;
    CHECK(sha256_of(file, stop) == sum("abc", 1));
    stop = true;
    CHECK_THROWS_AS(sha256_of(file, stop), Stopped);
    std::filesystem::remove(file);
    stop = false;
    CHECK_THROWS_AS(sha256_of(file, stop), FileError);
}
