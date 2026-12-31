#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <bit>
#include <chrono>
#include <cstring>
#include <map>
#include <random>
#include <set>

#include "core/errors.hpp"
#include "core/game_export.hpp"
#include "core/gltf.hpp"
#include "core/material.hpp"
#include "core/preview.hpp"
#include "fixtures.hpp"

using namespace vxl;

namespace {

std::array<bool, 256> every_color() {
    std::array<bool, 256> out{};
    std::fill(out.begin() + 1, out.end(), true);
    return out;
}

const StopFlag kNever{false};

TriangleMesh around(const VoxelModel& m) { return surface_of(brickmap_of_model(m), every_color()); }

// Every edge must run as often one way as the other.
bool is_closed(const TriangleMesh& mesh) {
    std::map<std::pair<uint32_t, uint32_t>, int> edges;
    for (const auto& t : mesh.triangles)
        for (size_t i = 0; i < 3; ++i) {
            const uint32_t a = t[i], b = t[(i + 1) % 3];
            edges[{std::min(a, b), std::max(a, b)}] += a < b ? 1 : -1;
        }
    return std::all_of(edges.begin(), edges.end(), [](const auto& e) { return e.second == 0; });
}

double volume_of(const TriangleMesh& mesh) {
    double sum = 0.0;
    for (const auto& [a, b, c] : mesh.triangles) sum += static_cast<double>(dot(mesh.points[a], cross(mesh.points[b], mesh.points[c]))) / 6.0;
    return sum;
}

VoxelModel ball(int size) {
    VoxelModel m({size, size, size});
    const float r = static_cast<float>(size) * 0.5f;
    for_each_cell(m.size(), [&](Vec3i p) {
        const Vec3f d = to_float(p) + Vec3f{0.5f, 0.5f, 0.5f} - Vec3f{r, r, r};
        if (length(d) < r) m.set(p, static_cast<uint8_t>(1 + (p.x / 3 + p.z / 2) % 7));
    });
    return m;
}

VoxelModel noise(int size, double filled, unsigned seed) {
    VoxelModel m({size, size, size});
    std::minstd_rand random(seed);
    std::uniform_real_distribution<double> any(0.0, 1.0);
    for_each_cell(m.size(), [&](Vec3i p) {
        if (any(random) < filled) m.set(p, static_cast<uint8_t>(1 + random() % 255));
    });
    return m;
}

int voxels(const VoxelModel& m) {
    int n = 0;
    for_each_voxel(m, [&](Vec3i, uint8_t) { ++n; });
    return n;
}

Document showing(VoxelModel m) { return with_model(new_document(m.size()), 0, std::move(m)); }

}  // namespace

TEST_CASE("the exact shape needs no more triangles than its corners") {
    const VoxelModel cube = with_box(VoxelModel{{20, 20, 20}}, {2, 2, 2}, {17, 15, 9}, 3);
    Reducer reducer(around(cube), kNever);
    CHECK(reducer.triangles() > 12);
    reducer.flatten();
    CHECK(reducer.triangles() == 12);
    CHECK(reducer.mesh().points.size() == 8);

    for (const double filled : {0.05, 0.3, 0.6}) {
        const VoxelModel m = noise(12, filled, 5);
        CAPTURE(filled);
        const TriangleMesh rough = around(m);
        CHECK(is_closed(rough));
        CHECK(volume_of(rough) == doctest::Approx(voxels(m)));
        Reducer exact(rough, kNever);
        exact.flatten();
        const TriangleMesh mesh = exact.mesh();
        CHECK(mesh.triangles.size() < rough.triangles.size());
        CHECK(is_closed(mesh));
        CHECK(volume_of(mesh) == doctest::Approx(voxels(m)));
        for (const Vec3f p : mesh.points) CHECK(p == to_float(floor_to_int(p)));
    }
}

TEST_CASE("reducing keeps the body closed and close to its shape") {
    const VoxelModel m = ball(40);
    Reducer reducer(around(m), kNever);
    reducer.flatten();
    const size_t exact = reducer.triangles();
    CHECK(reducer.error() == 0.0);
    for (const size_t share : {2u, 8u, 32u}) {
        CAPTURE(share);
        const double before = reducer.error();
        reducer.reduce_to(exact / share);
        CHECK(reducer.error() > before);
        CHECK(reducer.error() < 2.0);
        const TriangleMesh mesh = reducer.mesh();
        CHECK(mesh.triangles.size() <= exact / share);
        CHECK(mesh.triangles.size() + 8 > exact / share);
        CHECK(is_closed(mesh));
        CHECK(volume_of(mesh) == doctest::Approx(voxels(m)).epsilon(0.03));
        for (const Vec3f p : mesh.points) CHECK(length(p - Vec3f{20.0f, 20.0f, 20.0f}) == doctest::Approx(20.0).epsilon(0.08));
    }
    // Never to nothing.
    reducer.reduce_to(0);
    CHECK(reducer.triangles() >= 4);
    CHECK(is_closed(reducer.mesh()));
}

TEST_CASE("every voxel side finds its color in the texture") {
    for (const int texels : {1, 2, 4}) {
        CAPTURE(texels);
        const VoxelModel m = noise(10, 0.4, 9);
        const BrickMap map = brickmap_of_model(m);
        Reducer reducer(surface_of(map, every_color()), kNever);
        reducer.flatten();
        const std::array sources{TextureSource{reducer.mesh(), &map, every_color()}};
        const Unwrapped flat = unwrap(sources, texels, kNever);
        const TexturedMesh& mesh = flat.meshes[0];
        std::map<std::pair<int, int>, size_t> owner;
        int checked = 0;
        for (size_t i = 0; i < mesh.indices.size(); i += 3) {
            const auto [a, b, c] = std::array{mesh.indices[i], mesh.indices[i + 1], mesh.indices[i + 2]};
            for (const auto& [u, v] : {std::pair{0.31f, 0.33f}, {0.6f, 0.21f}, {0.17f, 0.64f}, {0.05f, 0.05f}, {0.9f, 0.04f}}) {
                const float w = 1.0f - u - v;
                const Vec3f p = mesh.points[a] * u + mesh.points[b] * v + mesh.points[c] * w;
                const Vec3f inside = p - mesh.normals[a] * 0.5f;
                // Skips what lies between two voxels.
                const Vec3f off = inside - to_float(floor_to_int(inside));
                if (std::min({off.x, off.y, off.z}) < 0.02f || std::max({off.x, off.y, off.z}) > 0.98f) continue;
                const int x = static_cast<int>((mesh.uvs[a].x * u + mesh.uvs[b].x * v + mesh.uvs[c].x * w) * static_cast<float>(flat.width));
                const int y = static_cast<int>((mesh.uvs[a].y * u + mesh.uvs[b].y * v + mesh.uvs[c].y * w) * static_cast<float>(flat.height));
                CHECK(flat.colors[static_cast<size_t>(y) * static_cast<size_t>(flat.width) + static_cast<size_t>(x)] == m.at(floor_to_int(inside)));
                ++checked;
            }
        }
        CHECK(checked > 1000);
    }
}

void check_no_overlap(const Unwrapped& flat) {
    const TexturedMesh& mesh = flat.meshes[0];
    std::set<std::pair<int, int>> taken;
    for (size_t i = 0; i < mesh.indices.size(); i += 3) {
        std::array<std::array<double, 2>, 3> t;
        for (size_t k = 0; k < 3; ++k) t[k] = {static_cast<double>(mesh.uvs[mesh.indices[i + k]].x) * flat.width, static_cast<double>(mesh.uvs[mesh.indices[i + k]].y) * flat.height};
        const auto side = [](const auto& a, const auto& b, double x, double y) { return (b[0] - a[0]) * (y - a[1]) - (b[1] - a[1]) * (x - a[0]); };
        // Rows go down in the image, so corners turn the other way. Mirrored pieces would fail here.
        const double whole = side(t[0], t[1], t[2][0], t[2][1]);
        CHECK(whole < 0.0);
        for (int y = static_cast<int>(std::min({t[0][1], t[1][1], t[2][1]})); y <= static_cast<int>(std::max({t[0][1], t[1][1], t[2][1]})); ++y)
            for (int x = static_cast<int>(std::min({t[0][0], t[1][0], t[2][0]})); x <= static_cast<int>(std::max({t[0][0], t[1][0], t[2][0]})); ++x) {
                const double px = x + 0.5, py = y + 0.5, edge = -1e-3;
                if (side(t[0], t[1], px, py) < edge && side(t[1], t[2], px, py) < edge && side(t[2], t[0], px, py) < edge) CHECK(taken.insert({x, y}).second);
            }
    }
    CHECK(taken.size() > 500);
}

TEST_CASE("pieces of the texture do not overlap") {
    const BrickMap map = brickmap_of_model(ball(24)), one = brickmap_of_model(solid({1, 1, 1}, 1));
    Reducer reducer(surface_of(map, every_color()), kNever);
    reducer.flatten();
    reducer.reduce_to(reducer.triangles() / 3);
    const std::array sources{TextureSource{reducer.mesh(), &map, every_color()}};
    check_no_overlap(unwrap(sources, 3, kNever));

    // Most of this box has no voxel near it that could give it a color.
    const std::array distant{TextureSource{around(solid({14, 14, 14}, 1)), &one, every_color()}};
    check_no_overlap(unwrap(distant, 1, kNever));
}

TEST_CASE("objects distant from the middle of the world keep their shape") {
    const VoxelModel m = noise(6, 0.6, 4);
    const auto scene_of = [&](std::vector<Vec3i> places) {
        Document doc = remove_nodes(new_document({1, 1, 1}), std::vector<int>{2});
        for (const Vec3i at : places) doc = add_instance(doc, m, at).doc;
        return doc;
    };
    const Document close = scene_of({{3, 3, 0}}), distant = scene_of({{16777216, -16777213, 0}});
    for (const bool separate : {false, true}) {
        const GameModel a = game_model(close, 0, {.separate = separate}, kNever), b = game_model(distant, 0, {.separate = separate}, kNever);
        CHECK(a.objects[0].levels[0].solid.points == b.objects[0].levels[0].solid.points);
        CHECK(a.colors == b.colors);
    }
    CHECK_THROWS_AS(game_model(scene_of({{-8500000, 0, 0}, {8500000, 0, 0}}), 0, {}, kNever), InvalidArgument);
    CHECK(game_model(scene_of({{-8500000, 0, 0}, {8500000, 0, 0}}), 0, {.separate = true}, kNever).objects.size() == 2);
}

TEST_CASE("work that nobody waits for stops") {
    const StopFlag stop{true};
    const VoxelModel m = ball(12);
    const BrickMap map = brickmap_of_model(m);
    const TriangleMesh rough = around(m);
    Reducer reducer(rough, stop);
    reducer.flatten();
    reducer.reduce_to(10);
    CHECK(reducer.triangles() == rough.triangles.size());
    const std::array sources{TextureSource{rough, &map, every_color()}};
    CHECK_THROWS_AS(unwrap(sources, 1, stop), Stopped);
    CHECK_THROWS_AS(game_model(showing(m), 0, {}, stop), Stopped);
}

TEST_CASE("a texture that gets too large is refused before it is painted") {
    const BrickMap map = brickmap_of_model(solid({1, 1, 1}, 1));
    const auto square = [&](float side) {
        const TriangleMesh mesh{{{0, 0, 0}, {side, 0, 0}, {side, side, 0}, {0, side, 0}}, {{0, 1, 2}, {0, 2, 3}}};
        return TextureSource{mesh, &map, every_color()};
    };
    const auto start = std::chrono::steady_clock::now();
    const std::array too_wide{square(8200.0f)};
    CHECK_THROWS_AS(unwrap(too_wide, 1, kNever), InvalidArgument);
    const std::vector<TextureSource> too_many(10, square(3000.0f));
    CHECK_THROWS_AS(unwrap(too_many, 1, kNever), InvalidArgument);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(20));
}

TEST_CASE("game models: objects, copies, pivots, glass and glow") {
    VoxelModel m = with_box(VoxelModel{{8, 8, 8}}, {0, 0, 0}, {7, 7, 1}, 1);
    m = with_box(m, {2, 2, 2}, {5, 5, 5}, 2);
    m = with_box(m, {0, 0, 2}, {0, 0, 4}, 3);
    Document doc = showing(m);
    auto materials = std::make_shared<Materials>(*doc.materials);
    (*materials)[2] = with_material({}, {.kind = MaterialKind::Glass, .transparency = 1.0f});
    (*materials)[3] = with_material({}, {.kind = MaterialKind::Emissive, .emission = 0.5f});
    doc.materials = materials;
    doc = duplicate_linked(doc, flatten(doc, 0)[0].node, 0, {30, 0, 0}).doc;

    const GameModel whole = game_model(doc, 0, {}, kNever);
    REQUIRE(whole.objects.size() == 1);
    CHECK(whole.objects[0].places.size() == 1);
    CHECK_FALSE(whole.objects[0].levels[0].clear.indices.empty());

    const GameModel apart = game_model(doc, 0, {.levels = 3, .separate = true}, kNever);
    REQUIRE(apart.objects.size() == 1);
    REQUIRE(apart.objects[0].places.size() == 2);
    CHECK(apart.objects[0].places[0].name == "Object 1");
    CHECK(apart.objects[0].places[1].stands[0].at - apart.objects[0].places[0].stands[0].at == Vec3f{30.0f, 0.0f, 0.0f});
    CHECK(triangles_of(apart, 0) == triangles_of(whole, 0));
    CHECK(triangles_of(apart, 2) < triangles_of(apart, 0));
    CHECK(plain_triangles_of(apart) == plain_triangles_of(whole));
    float low = 1e9f;
    for (const Vec3f p : apart.objects[0].levels[0].solid.points) low = std::min(low, p.z);
    CHECK(low == 0.0f);

    // The scene shows the same, whatever the points are counted from.
    const auto lowest = [](const GameModel& model) {
        Vec3f lowest_point{1e9f, 1e9f, 1e9f};
        for (const GameObject::Place& place : model.objects[0].places)
            for (const Vec3f p : model.objects[0].levels[0].solid.points) lowest_point = min(lowest_point, p + place.stands[0].at);
        return lowest_point;
    };
    const GameModel centered = with_pivot(apart, Pivot::Center), as_in_scene = with_pivot(apart, Pivot::Scene);
    CHECK(centered.objects[0].places[0].stands[0].at - apart.objects[0].places[0].stands[0].at == Vec3f{0.0f, 0.0f, 3.0f});
    CHECK(as_in_scene.objects[0].places[0].stands[0].at == to_float(flatten(doc, 0)[0].transform.translation));
    CHECK(lowest(centered) == lowest(apart));
    CHECK(lowest(as_in_scene) == lowest(apart));
    CHECK(lowest(with_pivot(whole, Pivot::Scene)) == lowest(apart));
    CHECK(lowest(with_pivot(whole, Pivot::Center)).z == -3.0f);

    const GameTextures t = textures_of(whole, doc.palette, *doc.materials);
    CHECK(std::any_of(t.color.pixels.begin(), t.color.pixels.end(), [](Rgba c) { return c.a < 100; }));
    CHECK(t.glow.pixels.size() == t.color.pixels.size());
    CHECK(t.glow_strength == doctest::Approx(radiance_of(material_from((*materials)[3]))));

    const std::vector<std::byte> png(5, std::byte{7});
    const std::vector<std::byte> glb = game_glb(apart, {png, png, png}, 1.0f, 0.1f);
    uint32_t total = 0, json = 0;
    std::memcpy(&total, glb.data() + 8, 4);
    std::memcpy(&json, glb.data() + 12, 4);
    CHECK(total == glb.size());
    const std::string text(reinterpret_cast<const char*>(glb.data()) + 20, json);
    for (const char* wanted : {"\"Object 1_LOD2\"", "\"alphaMode\":\"BLEND\"", "\"TEXCOORD_0\"", "\"image/png\"", "KHR_materials_emissive_strength"}) CHECK(text.find(wanted) != std::string::npos);

    const ObjFiles obj = game_obj(whole, "a.mtl", "a.png", "g.png", 0.1f);
    CHECK(obj.model.find("usemtl glass") != std::string::npos);
    CHECK(obj.material.find("map_Ke g.png") != std::string::npos);

    const Image shown = preview_of(apart, t.color, {.level = 2, .wires = true}, 64, 48);
    CHECK(std::any_of(shown.pixels.begin(), shown.pixels.end(), [](Rgba c) { return c.a == 255; }));
    CHECK(shown.at(0, 0).a == 0);

    CHECK_THROWS_AS(game_model(new_document({4, 4, 4}), 0, {}, kNever), InvalidArgument);
    CHECK_THROWS_AS(game_model(doc, 0, {.levels = 0}, kNever), InvalidArgument);
}

// A walker that changes its shape at frames 2 and 5 and goes back at 6, jumps and turns, a copy of it that stands still, and a block.
Document walking_scene() {
    Document doc = showing(with_box(VoxelModel{{8, 8, 8}}, {1, 0, 0}, {4, 5, 6}, 1));
    const int walker = flatten(doc, 0)[0].node;
    doc = duplicate_linked(doc, walker, 0, {0, 40, 0}).doc;
    doc = add_instance(doc, with_box(VoxelModel{{3, 3, 3}}, {0, 0, 0}, {2, 2, 2}, 2), {-20, 0, 0}).doc;
    const auto shape = [&](int frame, Vec3i high) {
        doc = with_model_key(doc, walker, frame);
        doc = with_model(doc, flatten(doc, frame)[0].model, with_box(VoxelModel{{8, 8, 8}}, {0, 0, 0}, high, 3));
    };
    shape(2, {7, 1, 2});
    shape(5, {2, 7, 7});
    doc = with_model_key(doc, walker, 6);
    auto& keys = std::get<ShapeNode>(doc.nodes.at(transform_node(doc, walker).child)).keys;
    keys.back().model = keys.front().model;
    Transform there = flatten(doc, 0)[0].transform;
    doc = with_transform_key(doc, walker, 0);
    there.translation = there.translation + Vec3i{5, 0, 9};
    doc = with_transform(with_transform_key(doc, walker, 3), walker, 3, there);
    there.rotation.rows = {Vec3i{0, -1, 0}, Vec3i{1, 0, 0}, Vec3i{0, 0, 1}};
    return with_frame_rate(with_transform(with_transform_key(doc, walker, 6), walker, 6, there), 4);
}

std::vector<std::array<float, 3>> shown_points(const GameModel& model, int frame) {
    std::vector<std::array<float, 3>> out;
    for (const GameObject& object : model.objects)
        for (const GameObject::Place& place : object.places)
            if (const GameObject::Stand& stand = place.stand(frame); stand.shown)
                for (const TexturedMesh* mesh : {&object.levels[0].solid, &object.levels[0].clear})
                    for (const Vec3f p : mesh->points) out.push_back({p.x + stand.at.x, p.y + stand.at.y, p.z + stand.at.z});
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

TEST_CASE("an animation shows at every frame what the scene shows") {
    const Document doc = walking_scene();
    REQUIRE(last_frame(doc) == 6);
    for (const bool separate : {false, true})
        for (const Pivot pivot : {Pivot::Feet, Pivot::Center, Pivot::Scene}) {
            const GameModel all = with_pivot(game_model(doc, 3, {.separate = separate, .animated = true}, kNever), pivot);
            CHECK(all.frames == 7);
            CHECK(all.rate == 4);
            // One mesh for the scene has its own origin, which must be the same for all frames.
            const GameModel first = with_pivot(game_model(doc, 0, {.separate = separate}, kNever), pivot);
            const Vec3f moved = separate ? Vec3f{} : first.objects[0].scene_pivot;
            for (int frame = 0; frame < all.frames; ++frame) {
                const GameModel still = with_pivot(game_model(doc, frame, {.separate = separate}, kNever), Pivot::Scene);
                std::vector<std::array<float, 3>> wanted = shown_points(still, 0);
                for (auto& p : wanted) p = {p[0] + moved.x, p[1] + moved.y, p[2] + moved.z};
                CHECK(shown_points(all, frame) == wanted);
                CHECK(triangles_of(all, 0, frame) == triangles_of(still, 0));
                CHECK(plain_triangles_of(all, frame) == plain_triangles_of(still));
            }
        }
}

TEST_CASE("an animation has one mesh for each look, and only what changes is animated") {
    const Document doc = walking_scene();
    const GameModel all = game_model(doc, 0, {.separate = true, .animated = true}, kNever);
    // The walker as at first, which its copy shares, its two other shapes, the first one turned, and the block.
    CHECK(all.objects.size() == 5);
    size_t still = 0;
    for (const GameObject& object : all.objects)
        for (const GameObject::Place& place : object.places) still += place.stands.size() == 1 ? 1 : 0;
    CHECK(still == 2);

    const std::vector<std::byte> png(5, std::byte{7}), glb = game_glb(all, {png, png, {}}, 1.0f, 0.1f);
    const std::string text(reinterpret_cast<const char*>(glb.data()), glb.size());
    for (const char* wanted : {"\"Object 1\"", "\"Object 1_frame0\"", "\"Object 1_frame2\"", "\"Object 1_frame5\"", "\"Object 1_frame6\"", "\"interpolation\":\"STEP\"", "\"path\":\"translation\"", "\"max\":[1.75]"}) CHECK(text.find(wanted) != std::string::npos);
    CHECK(text.find("Object 2_frame") == std::string::npos);
    CHECK_THROWS_AS(game_obj(all, "a.mtl", "a.png", "", 0.1f), InvalidArgument);

    // A scene without keys is the same with and without.
    const Document plain = showing(with_box(VoxelModel{{8, 8, 8}}, {0, 0, 0}, {3, 3, 3}, 1));
    CHECK(game_glb(game_model(plain, 0, {.animated = true}, kNever), {png, png, {}}, 1.0f, 0.1f) == game_glb(game_model(plain, 0, {}, kNever), {png, png, {}}, 1.0f, 0.1f));
}

TEST_CASE("an animation does without what is empty at first") {
    Document doc = showing(VoxelModel{{8, 8, 8}});
    const int node = flatten(doc, 0)[0].node;
    doc = with_model_key(doc, node, 3);
    doc = with_model(doc, flatten(doc, 3)[0].model, with_box(VoxelModel{{8, 8, 8}}, {2, 2, 2}, {5, 5, 5}, 3));
    for (const bool separate : {false, true}) {
        const GameModel all = game_model(doc, 0, {.separate = separate, .animated = true}, kNever);
        REQUIRE(all.objects.size() == 1);
        CHECK(triangles_of(all, 0, 2) == 0);
        CHECK(triangles_of(all, 0, 3) == 12);
        if (!separate) CHECK(all.objects[0].places[0].stand(3).at == Vec3f{});
    }
}

TEST_CASE("numbers in files are exact") {
    CHECK(number_text(0.1f) == "0.1");
    CHECK(number_text(1024.0f) == "1024");
    CHECK(number_text(-2.5f) == "-2.5");
    std::mt19937 random(1);
    for (int i = 0; i < 10000; ++i) {
        const float v = std::bit_cast<float>(static_cast<uint32_t>(random()));
        if (std::isfinite(v)) CHECK(std::strtof(number_text(v).c_str(), nullptr) == v);
    }

    // glTF wants the bounds of the points to be those of the points, to the last bit.
    const std::array points{Vec3f{-1.7213357f, 0.1f, 3.4448243f}, Vec3f{1.0f / 3.0f, 2.0f / 3.0f, 1e-7f}};
    GlbWriter glb;
    glb.add_primitive(points, points, {}, std::array<uint32_t, 3>{0, 1, 0}, 0);
    const std::vector<std::byte> file = glb.file("\"scene\":0", {});
    const std::string text(reinterpret_cast<const char*>(file.data()), file.size());
    for (const char* bounds : {"\"min\":", "\"max\":"}) {
        const char* at = text.c_str() + text.find(bounds) + 7;
        for (int axis = 0; axis < 3; ++axis) {
            const float written = std::strtof(at, const_cast<char**>(&at));
            ++at;
            CHECK(written == (bounds[2] == 'i' ? std::min(points[0][axis], points[1][axis]) : std::max(points[0][axis], points[1][axis])));
        }
    }
}

TEST_CASE("no light of a damaged file is brighter than a file can say") {
    for (const Dict& d : {Dict{{"_type", "_emit"}, {"_emit", "1"}, {"_flux", "100"}}, Dict{{"_type", "_emit"}, {"_emit", "1e38"}, {"_flux", "4"}}}) CHECK(std::isfinite(radiance_of(material_from(d))));
    CHECK(radiance_of(material_from({{"_type", "_emit"}, {"_emit", "0.5"}, {"_flux", "4"}})) == 128.0f);
}

TEST_CASE("no name breaks the file") {
    CHECK(json_text("a \"b\" \\ \n") == "\"a \\\"b\\\" \\\\ \\u000a\"");
    CHECK(json_text("M\xc3\xbcller \xe6\xa3\xae \xf0\x9f\x8c\xb2") == "\"M\xc3\xbcller \xe6\xa3\xae \xf0\x9f\x8c\xb2\"");
    // From a program that does not write UTF-8, cut off, longer than needed, and half of a pair.
    CHECK(json_text("M\xfcller") == "\"M\\ufffdller\"");
    CHECK(json_text("a\xe6\xa3") == "\"a\\ufffd\\ufffd\"");
    CHECK(json_text("\xc0\xaf") == "\"\\ufffd\\ufffd\"");
    CHECK(json_text("\xed\xa0\x80") == "\"\\ufffd\\ufffd\\ufffd\"");
}

TEST_CASE("a model larger than a file can say is refused") {
    const std::byte first{};
    GlbWriter glb;
    // Only the size counts here, nothing is read.
    CHECK_THROWS_AS(glb.add_picture(std::span(&first, size_t{1} << 32)), InvalidArgument);
}
