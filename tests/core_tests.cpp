#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <random>
#include <set>

#include "core/brickmap.hpp"
#include "core/edit_ops.hpp"
#include "core/history.hpp"
#include "core/material.hpp"
#include "core/mesh.hpp"
#include "core/render_settings.hpp"
#include "core/scene.hpp"
#include "core/stamp.hpp"
#include "core/vox_io.hpp"

using namespace vxl;

namespace {

VoxelModel random_model(Vec3i size, unsigned seed, int percent) {
    std::mt19937 rng(seed);
    VoxelModel m(size);
    for (uint8_t& c : m.cells())
        if (static_cast<int>(rng() % 100) < percent) c = static_cast<uint8_t>(1 + rng() % 255);
    return m;
}

int count(const VoxelModel& m) {
    int n = 0;
    for_each_voxel(m, [&](Vec3i, uint8_t) { ++n; });
    return n;
}

std::vector<Rotation> all_rotations() {
    std::vector<Rotation> out;
    for (int bits = 0; bits < 128; ++bits) {
        const int a = bits & 3, b = (bits >> 2) & 3;
        if (a != 3 && b != 3 && a != b) out.push_back(decode_rotation(static_cast<uint8_t>(bits)));
    }
    return out;
}

}  // namespace

TEST_CASE("model rejects bad sizes") {
    CHECK_THROWS_AS(VoxelModel({0, 1, 1}), InvalidArgument);
    CHECK_THROWS_AS(VoxelModel({1, 257, 1}), InvalidArgument);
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

TEST_CASE("vox round trip keeps everything") {
    Document d = new_document({7, 5, 9});
    d = with_model(d, 0, random_model({7, 5, 9}, 1, 40));
    d = add_instance(d, random_model({3, 3, 3}, 2, 90), {20, -4, 6}).doc;
    d = with_transform_key(d, 4, 10);
    d = with_transform(d, 4, 10, {quarter_turn(2), {1, 2, 3}});
    d = with_model_key(d, 2, 5);
    d = with_name(d, 4, "tower");
    d.materials[12] = with_material(d.materials[12], {MaterialKind::Glass, 0.2f, 1.0f, 0.7f, 1.5f, 0.1f, 1.0f, 0.0f});
    d.render_objects = with_render_settings({}, {});
    d.extra_chunks.push_back({"ABCD", std::vector<std::byte>(5, std::byte{3}), {}});
    CHECK(same_content(d, read_vox(write_vox(d))));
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
    CHECK(box_cells({3, 3, 3}, {1, 2, 3}).size() == 6);
    const Cells line = line_cells({0, 0, 0}, {-9, 4, 2});
    CHECK(line.size() == 10);
    CHECK(line.back() == Vec3i{-9, 4, 2});
    CHECK(cube_cells({5, 5, 5}, 3).size() == 27);
    CHECK(ball_cells({5, 5, 5}, 1).size() == 1);
    CHECK(ball_cells({5, 5, 5}, 3).size() == 19);
    CHECK_THROWS_AS(cube_cells({}, 0), InvalidArgument);
}

TEST_CASE("attach, erase and paint only touch the cells they should") {
    VoxelModel m({4, 4, 4});
    m.set({1, 1, 1}, 5);
    const Cells cells = box_cells({0, 0, 0}, {9, 0, 0});
    const Cells both = box_cells({0, 1, 1}, {1, 1, 1});
    CHECK(count(attach(m, cells, 3)) == 5);
    CHECK(attach(m, both, 3).at({1, 1, 1}) == 5);
    CHECK(paint(m, both, 3).at({1, 1, 1}) == 3);
    CHECK(count(paint(m, both, 3)) == 1);
    CHECK(count(erase(m, both)) == 0);
    CHECK(m.at({1, 1, 1}) == 5);
}

TEST_CASE("face, region and mirror") {
    VoxelModel m({6, 6, 6});
    m = attach(m, box_cells({0, 0, 0}, {5, 5, 0}), 1);
    m = attach(m, box_cells({2, 0, 1}, {2, 5, 1}), 2);
    CHECK(face_cells(m, {0, 0, 0}, {0, 0, 1}).size() == 12);
    CHECK(face_cells(m, {0, 0, 0}, {0, 0, -1}).size() == 36);
    CHECK(region_cells(m, {2, 3, 1}).size() == 6);
    CHECK(region_cells(m, {4, 4, 4}).empty());
    const Cells mirrored = mirror_cells(Cells{{0, 1, 2}}, m.size(), {true, true, false});
    CHECK(mirrored == Cells{{0, 1, 2}, {5, 1, 2}, {0, 4, 2}, {5, 4, 2}});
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
    CHECK(count(hollowed(attach(VoxelModel({4, 4, 4}), box_cells({}, {3, 3, 3}), 1))) == 56);
    CHECK(count(upscaled(m, 2)) == count(m) * 8);
    CHECK(fitted(resized(one, {9, 9, 9}, {3, 3, 3})).size() == Vec3i{1, 1, 1});
}

TEST_CASE("moving a selection") {
    VoxelModel m({6, 6, 6});
    m.set({1, 1, 1}, 4);
    m.set({2, 1, 1}, 5);
    const VoxelModel moved = moved_cells(m, Cells{{1, 1, 1}, {2, 1, 1}}, {1, 0, 0});
    CHECK(moved.at({1, 1, 1}) == 0);
    CHECK(moved.at({2, 1, 1}) == 4);
    CHECK(moved.at({3, 1, 1}) == 5);
    CHECK(count(moved_cells(m, Cells{{2, 1, 1}}, {9, 0, 0})) == 1);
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

TEST_CASE("far wall gives the floor when looking down") {
    const auto hit = raycast_far_wall({8, 8, 8}, {{4.5f, 4.5f, 20.0f}, {0.0f, 0.0f, -1.0f}});
    REQUIRE(hit);
    CHECK(hit->cell == Vec3i{4, 4, 0});
    CHECK(hit->normal == Vec3i{0, 0, 1});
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
    d = with_model(d, 0, attach(VoxelModel({4, 4, 4}), box_cells({}, {3, 3, 3}), 1));
    const Added linked = duplicate_linked(d, 2, {10, 0, 0});
    CHECK(linked.doc.models.size() == 1);
    const Added unique = duplicate_unique(d, 2, {10, 0, 0});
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
    CHECK(same_content(empty, read_vox(write_vox(empty))));

    CHECK_FALSE(flatten(with_layer_visibility(d, 0, false), 0)[0].visible);
    CHECK_FALSE(flatten(with_visibility(d, 2, false), 0)[0].visible);
    CHECK_THROWS_AS(with_layer(d, 2, 99), SceneError);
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
        const BrickMap map = brickmap_of_scene(d, 0);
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
        if (m.at({1, 1, 1}) != 0) CHECK(pick_instance(d, flatten(d, 0), {center, {0.0f, 0.0f, 1.0f}}).has_value());
    }
}

TEST_CASE("brick distances are exact") {
    VoxelModel m({128, 96, 64});
    m.set({3, 90, 60}, 1);
    m.set({120, 10, 5}, 2);
    const BrickMap map = brickmap_of_model(m, {});
    CHECK(map.brick_count == 2);
    size_t i = 0;
    for_each_cell(map.bricks, [&](Vec3i b) {
        const uint32_t e = map.index[i++];
        const auto distance = [&](Vec3i q) { return std::max({std::abs(b.x - q.x), std::abs(b.y - q.y), std::abs(b.z - q.z)}); };
        const int expected = std::min(distance({0, 11, 7}), distance({15, 1, 0}));
        if (expected == 0) CHECK((e & kBrickOccupied) != 0);
        else CHECK(e == static_cast<uint32_t>(expected));
    });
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
    CHECK(greedy_mesh(attach(VoxelModel({9, 9, 9}), box_cells({}, {8, 8, 8}), 4)).size() == 6);
    Document d = with_model(new_document(m.size()), 0, m);
    d = with_transform(d, 2, 0, {reflection(0), {}});
    for (const Quad& q : scene_mesh(d, 0)) CHECK(dot(cross(q.corners[1] - q.corners[0], q.corners[2] - q.corners[1]), q.normal) > 0);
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
    const RenderSettings r = render_settings_from(with_render_settings({}, s));
    CHECK(with_render_settings({}, r) == with_render_settings({}, s));
    CHECK(r.fog_color.y == doctest::Approx(0.4f).epsilon(0.01));
    CHECK(r.backdrop == Backdrop::Transparent);
    CHECK(r.scatter_bounces == 9);
    CHECK(r.blades == 6);
    CHECK(r.show_edges);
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
