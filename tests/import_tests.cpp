#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <chrono>
#include <cstring>
#include <filesystem>
#include <functional>
#include <random>

#include "core/edit_ops.hpp"
#include "core/errors.hpp"
#include "core/export.hpp"
#include "core/import.hpp"
#include "core/mesh.hpp"
#include "core/scene.hpp"
#include "core/script.hpp"
#include "core/vox_io.hpp"
#include "core/voxelize.hpp"
#include "fixtures.hpp"

using namespace vxl;

namespace {

VoxelModel run(const std::string& source, const VoxelModel& model, const VoxelModel* marks = nullptr) {
    const Script s = compile_script(source);
    ScriptInputs inputs;
    inputs.color = 9;
    inputs.frame = 2;
    for (const ScriptArgument& a : s.arguments) inputs.arguments.push_back(a.value);
    return run_script(s, model, marks, inputs);
}

float evaluate(const std::string& source) { return static_cast<float>(run(source, VoxelModel({1, 1, 1})).at({0, 0, 0})); }

template <typename T>
void put(std::vector<std::byte>& out, T v) {
    const auto* p = reinterpret_cast<const std::byte*>(&v);
    out.insert(out.end(), p, p + sizeof v);
}

std::vector<std::byte> qubicle_file(bool compressed) {
    std::vector<std::byte> out;
    for (const uint32_t v : {257u, 0u, 1u, compressed ? 1u : 0u, 0u, 1u}) put(out, v);
    put(out, uint8_t{1});
    put(out, 'm');
    for (const int32_t v : {2, 2, 2, 10, 0, -3}) put(out, v);
    const uint32_t red = 0xff0000ffu, green = 0xff00ff00u;
    if (compressed) {
        for (const uint32_t v : {2u, 3u, red, 0u, 6u, green, 6u}) put(out, v);
    } else {
        for (const uint32_t v : {red, red, red, 0u, green, 0u, 0u, 0u}) put(out, v);
    }
    return out;
}

std::span<const std::byte> bytes_of(const std::string& s) { return std::as_bytes(std::span(s)); }

}  // namespace

TEST_CASE("script arithmetic, precedence and functions") {
    CHECK(evaluate("1 + 2 * 3") == 7.0f);
    CHECK(evaluate("(1 + 2) * 3") == 9.0f);
    CHECK(evaluate("10 - 3 - 2") == 5.0f);
    CHECK(evaluate("-3 + 5") == 2.0f);
    CHECK(evaluate("17 % 5 + mod(0 - 1, 4)") == 5.0f);
    CHECK(evaluate("2 < 3 && !(4 <= 3) ? 11 : 22") == 11.0f);
    CHECK(evaluate("0 ? 1 : 0 ? 2 : 3") == 3.0f);
    CHECK(evaluate("max(min(8, 5), 3) + clamp(9, 0, 4)") == 9.0f);
    CHECK(evaluate("round(mix(10, 20, 0.5)) + smooth(0, 1, 2)") == 16.0f);
    CHECK(evaluate("length(3, 4) + pow(2, 5)") == 37.0f);
    CHECK(evaluate("round(atan(1) / pi * 100)") == 25.0f);
    CHECK(evaluate("a = 4; a = a * 2; b = a + 1\nb") == 9.0f);
    CHECK(evaluate("5 +\n 6") == 11.0f);
    CHECK(evaluate("1\n ? 7\n : 8") == 7.0f);
    CHECK(evaluate("color + frame") == 11.0f);
    CHECK(evaluate("1 / 0") == 0.0f);
    CHECK(evaluate("999") == 255.0f);
    CHECK(evaluate("0 - 5") == 0.0f);
}

TEST_CASE("scripts read positions, the old model and their arguments") {
    VoxelModel m({6, 5, 4});
    m.set({2, 3, 1}, 77);
    const VoxelModel at = run("x + y * 10 + z * 50", m);
    CHECK(at.at({5, 4, 3}) == 195);
    CHECK(run("sx * 100 + sy * 10 + sz - 500", m).at({0, 0, 0}) == 154);
    const VoxelModel moved = run("voxel(x - 1, y, z)", m);
    CHECK(moved.at({3, 3, 1}) == 77);
    CHECK(count(moved) == 1);
    VoxelModel mask(m.size());
    mask.set({0, 0, 0}, 1);
    const VoxelModel masked = run("5", m, &mask);
    CHECK(count(masked) == 2);
    CHECK(masked.at({0, 0, 0}) == 5);
    CHECK(masked.at({2, 3, 1}) == 77);
    const Script s = compile_script("arg size = 3 [1 .. 8]\narg soft = -0.5 [-1.0 .. 1.0]\nsize + soft");
    REQUIRE(s.arguments.size() == 2);
    CHECK(s.arguments[0].whole);
    CHECK_FALSE(s.arguments[1].whole);
    CHECK(s.arguments[1].low == -1.0f);
}

TEST_CASE("the list of script functions names each once") {
    CHECK(script_functions().starts_with("abs atan ceil "));
    CHECK(std::count(script_functions().begin(), script_functions().end(), ' ') == 26);
}

TEST_CASE("script errors name the line") {
    const auto message = [](const std::string& source) -> std::string {
        try {
            compile_script(source);
        } catch (const ScriptError& e) {
            return e.what();
        }
        return "no error";
    };
    CHECK(message("") == "line 1: the script has no result");
    CHECK(message("a = 1\n\nb + 1") == "line 3: unknown name 'b'");
    CHECK(message("min(1)") == "line 1: 'min' takes 2 values, got 1");
    CHECK(message("1 $ 2") == "line 1: unexpected character '$'");
    CHECK(message("x = 3\nx") == "line 1: 'x' is already taken");
    CHECK(message("1\n2") == "line 2: the result must be the last line");
    CHECK(message("(1 + 2") == "line 1: expected ')' but found 'end of script'");
    CHECK(message("arg a = 9 [1 .. 5]\na") == "line 1: 'a' must lie inside its range");
    CHECK(message(std::string(5000, '(')).find("nested too deeply") != std::string::npos);
    CHECK(message(std::string(5000, '-') + "1").find("nested too deeply") != std::string::npos);
}

TEST_CASE("every library script runs and does something") {
    VoxelModel ground({24, 24, 24});
    for_each_cell({24, 24, 24}, [&](Vec3i p) {
        if (p.z < 8 && p.x > 3) ground.set(p, 40);
    });
    for (const NamedScript& s : script_library()) {
        CAPTURE(s.name);
        const VoxelModel out = run(s.source, ground);
        CHECK_FALSE(out == ground);
        CHECK(count(out) > 0);
    }
}

TEST_CASE("a script that would take minutes is refused") {
    std::string slow;
    for (int i = 0; i < 100; ++i) slow += "a" + std::to_string(i) + " = fbm(x / 7, y / 9, z)\n";
    slow += "a1 + a99 > 0 ? 5 : 0";
    CHECK_THROWS_WITH_AS(run(slow, VoxelModel({1024, 1024, 256})), "the script is too slow to run on all of the object. Select a part", InvalidArgument);
    CHECK(count(run(slow, VoxelModel({300, 5, 3}))) > 0);
}

TEST_CASE("a script over a full-size model stays interactive") {
    const VoxelModel m({256, 256, 256});
    const auto start = std::chrono::steady_clock::now();
    run(script_library()[0].source, m);
    MESSAGE("Hills at 256^3: ", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(), " ms");
}

TEST_CASE("quantizing keeps few colors exactly and approximates many") {
    std::vector<Rgba> few;
    for (int i = 0; i < 255; ++i) few.push_back({static_cast<uint8_t>(i), static_cast<uint8_t>(255 - i), 7, 255});
    const Quantized exact = quantize(few, vox_fallback_palette());
    for (size_t i = 0; i < few.size(); ++i) CHECK(exact.palette[exact.indices[i]] == few[i]);

    std::vector<Rgba> many;
    std::mt19937 rng(3);
    for (int i = 0; i < 20000; ++i) many.push_back({static_cast<uint8_t>(rng()), static_cast<uint8_t>(rng()), static_cast<uint8_t>(rng()), 255});
    const Quantized q = quantize(many, vox_fallback_palette());
    double error = 0.0;
    for (size_t i = 0; i < many.size(); ++i) {
        REQUIRE(q.indices[i] > 0);
        const Rgba a = many[i], b = q.palette[q.indices[i]];
        error += std::abs(a.r - b.r) + std::abs(a.g - b.g) + std::abs(a.b - b.b);
    }
    CHECK(error / static_cast<double>(many.size()) / 3.0 < 13.0);
}

TEST_CASE("palette files") {
    const Palette start = starter_palette();
    CHECK(palette_from_text(starter_palette(), gpl_text(start)) == start);
    const Palette hex = palette_from_text(start, "ff8000\r\n#102030\n; note\n\nFF00FF00\n");
    CHECK(hex[1] == Rgba{255, 128, 0, 255});
    CHECK(hex[2] == Rgba{16, 32, 48, 255});
    CHECK(hex[3] == Rgba{0, 255, 0, 255});
    CHECK(hex[4] == start[4]);
    CHECK(palette_from_text(start, "JASC-PAL\n0100\n2\n1 2 3\n4 5 6\n")[2] == Rgba{4, 5, 6, 255});
    CHECK_THROWS_AS(palette_from_text(start, "hello"), ImportError);
    CHECK_THROWS_AS(palette_from_text(start, "GIMP Palette\n300 0 0"), ImportError);
    CHECK(palette_from_pixels(Palette{}, palette_image(start).pixels) == [&] { Palette p = start; p[0] = {}; return p; }());
    const Palette ramp = with_ramp([] { Palette p{}; p[10] = {0, 0, 0, 255}; p[14] = {200, 100, 40, 255}; return p; }(), 14, 10);
    CHECK(ramp[12] == Rgba{100, 50, 20, 255});
}

TEST_CASE("swapping colors leaves the scene looking the same") {
    VoxelModel m({3, 1, 1});
    m.set({0, 0, 0}, 4);
    m.set({1, 0, 0}, 9);
    const Document doc = with_model(new_document({3, 1, 1}), 0, m);
    const Document out = with_swapped_colors(doc, 4, 9);
    for_each_voxel(m, [&](Vec3i p, uint8_t c) { CHECK(out.palette[out.models[0]->at(p)] == doc.palette[c]); });
    CHECK(out.models[0]->at({0, 0, 0}) == 9);
}

TEST_CASE("Qubicle files, plain and compressed, are turned z-up") {
    for (const bool compressed : {false, true}) {
        const auto v = read_qubicle(qubicle_file(compressed));
        REQUIRE(v.size() == 4);
        CHECK(v[0].cell == Vec3i{10, 3, 0});
        CHECK(v[1].cell == Vec3i{11, 3, 0});
        CHECK(v[2].cell == Vec3i{10, 3, 1});
        CHECK(v[3].cell == Vec3i{10, 2, 0});
        CHECK(v[0].color == Rgba{255, 0, 0, 255});
        CHECK(v[3].color == Rgba{0, 255, 0, 255});
    }
}

TEST_CASE("point clouds") {
    const auto xyz = read_xyz("# scan\n1 2 3 255 0 0\n-4.5,2,3,0,255,0\n\n", 0, false);
    REQUIRE(xyz.size() == 2);
    CHECK(xyz[0].cell == Vec3i{6, 0, 0});
    CHECK(xyz[1].cell == Vec3i{0, 0, 0});
    CHECK(xyz[1].color == Rgba{0, 255, 0, 255});
    const auto scaled_cloud = read_xyz("0 0 0\n0.001 0.0005 0\n", 100, false);
    CHECK(scaled_cloud[1].cell == Vec3i{99, 49, 0});
    CHECK_THROWS_AS(read_xyz("1 2", 0, false), ImportError);
    CHECK_THROWS_AS(read_xyz("0 0 0\n1e9 0 0", 0, false), ImportError);
    CHECK_THROWS_AS(read_xyz("nan nan nan", 0, false), ImportError);
    CHECK_THROWS_AS(read_xyz("1e308 0 0\n-1e308 0 0\n", 128, false), ImportError);
    CHECK_THROWS_AS(read_xyz("0 0 0\n5e-324 0 0\n", 128, false), ImportError);

    const std::string head = "element vertex 2\nproperty float x\nproperty float y\nproperty float z\nproperty uchar red\nproperty uchar green\nproperty uchar blue\nelement face 0\nproperty list uchar int vertex_indices\nend_header\n";
    const auto ascii = read_ply(bytes_of("ply\nformat ascii 1.0\ncomment hi\n" + head + "0 0 0 1 2 3\n5 1 2 9 8 7\n"), 0, false);
    std::vector<std::byte> binary;
    const std::string binary_head = "ply\nformat binary_little_endian 1.0\n" + head;
    for (const char c : binary_head) put(binary, c);
    for (const float v : {0.0f, 0.0f, 0.0f}) put(binary, v);
    for (const uint8_t v : std::array<uint8_t, 3>{1, 2, 3}) put(binary, v);
    for (const float v : {5.0f, 1.0f, 2.0f}) put(binary, v);
    for (const uint8_t v : std::array<uint8_t, 3>{9, 8, 7}) put(binary, v);
    const auto packed = read_ply(binary, 0, false);
    REQUIRE(ascii.size() == 2);
    REQUIRE(packed.size() == 2);
    for (size_t i = 0; i < 2; ++i) {
        CHECK(ascii[i].cell == packed[i].cell);
        CHECK(ascii[i].color == packed[i].color);
    }
    CHECK(ascii[1].cell == Vec3i{5, 1, 2});
}

TEST_CASE("our own PLY export can be imported") {
    VoxelModel m({4, 5, 6});
    for_each_cell(m.size(), [&](Vec3i p) { m.set(p, 3); });
    const Document doc = with_model(new_document(m.size()), 0, m);
    const auto corners = read_ply(bytes_of(ply_text(scene_mesh(doc, 0), doc.palette)), 0, true);
    CHECK(corners.size() == 24);
    // The far corners lie at the end of the last voxel.
    CHECK(document_from_voxels(corners).models[0]->size() == m.size() + Vec3i{1, 1, 1});
}

TEST_CASE("height map columns leave no visible gaps") {
    Image heights{3, 1, {{0, 0, 0, 255}, {255, 255, 255, 255}, {128, 128, 128, 255}}};
    const auto v = voxels_from_heights(heights, 11);
    std::map<int, int> top, bottom;
    for (const ColoredVoxel& c : v) {
        top[c.cell.x] = std::max(top.contains(c.cell.x) ? top[c.cell.x] : -1, c.cell.z);
        bottom[c.cell.x] = std::min(bottom.contains(c.cell.x) ? bottom[c.cell.x] : 99, c.cell.z);
    }
    CHECK(top[0] == 0);
    CHECK(top[1] == 10);
    CHECK(top[2] == 5);
    CHECK(bottom[1] == 0);
}

TEST_CASE("large imports are one object and keep every voxel in place") {
    std::vector<ColoredVoxel> v;
    for (int i = 0; i < 700; i += 7) v.push_back({{i - 300, i / 2, i / 3}, {static_cast<uint8_t>(i % 200), 9, 9, 255}});
    const Document doc = document_from_voxels(v);
    CHECK(doc.models.size() == 1);
    std::map<std::array<int, 3>, Rgba> seen;
    for (const Instance& i : flatten(doc, 0)) {
        const VoxelModel& m = *doc.models[static_cast<size_t>(i.model)];
        for_each_voxel(m, [&](Vec3i p, uint8_t c) {
            const Vec3i w = world_cell(i, m.size(), p);
            seen[{w.x, w.y, w.z}] = doc.palette[c];
        });
    }
    REQUIRE(seen.size() == v.size());
    const Vec3i shift = Vec3i{-(694 / 2), -(347 / 2 + 0), 0} + Vec3i{300, 0, 0};
    int found = 0;
    for (const ColoredVoxel& c : v)
        for (int dx = -1; dx <= 1; ++dx)
            for (int dy = -1; dy <= 1; ++dy) {
                const Vec3i w = c.cell + shift + Vec3i{dx, dy, 0};
                if (const auto it = seen.find({w.x, w.y, w.z}); it != seen.end() && it->second == c.color) ++found;
            }
    CHECK(found == static_cast<int>(v.size()));
    CHECK(same_content(doc, read_vox(write_vox(doc))));
}

TEST_CASE("a sparse import that needs too much memory is refused") {
    std::vector<ColoredVoxel> v;
    for (int x = 0; x < 16; ++x)
        for (int y = 0; y < 16; ++y) v.push_back({{x * kMaxModelSize, y * kMaxModelSize, (x + y) % 2 * (kMaxModelSize - 1)}, {255, 0, 0, 255}});
    CHECK_THROWS_AS(document_from_voxels(v), ImportError);
}

TEST_CASE("adding a scene keeps both looks") {
    VoxelModel m({2, 1, 1});
    m.set({0, 0, 0}, 5);
    m.set({1, 0, 0}, 6);
    Document a = with_model(new_document({2, 1, 1}), 0, m), b = a;
    b.palette[5] = {1, 2, 3, 255};
    Materials materials{};
    materials[6] = {{"_type", "_metal"}};
    b.materials = std::make_shared<Materials>(materials);
    const Document both = with_scene(a, b, "other");
    REQUIRE(both.models.size() == 2);
    CHECK(both.models[0]->at({0, 0, 0}) == 5);
    CHECK(both.palette[both.models[1]->at({0, 0, 0})] == Rgba{1, 2, 3, 255});
    CHECK(both.models[1]->at({1, 0, 0}) != 6);
    CHECK((*both.materials)[both.models[1]->at({1, 0, 0})].at("_type") == "_metal");
    CHECK(both.palette[5] == a.palette[5]);
    CHECK(flatten(both, 0).size() == 2);
    CHECK(same_content(both, read_vox(write_vox(both))));
}

TEST_CASE("an added scene shows what it showed on its own") {
    VoxelModel m({2, 2, 2});
    m.set({1, 1, 1}, 5);
    const Document base = with_model(new_document({2, 2, 2}), 0, m);
    Document other = add_instance(base, m, {9, 0, 0}).doc;
    other = with_visibility(other, 2, false);
    const std::vector<Instance> added = flatten(with_scene(base, other, "other"), 0);
    REQUIRE(added.size() == 3);
    CHECK(added[0].visible);
    CHECK_FALSE(added[1].visible);
    CHECK(added[2].visible);
}

TEST_CASE("scale and repeat") {
    VoxelModel m({2, 1, 1});
    m.set({1, 0, 0}, 3);
    const VoxelModel big = scaled(m, {4, 2, 2});
    CHECK(count(big) == 8);
    CHECK(big.at({2, 1, 1}) == 3);
    CHECK(scaled(big, {2, 1, 1}) == m);
    const VoxelModel row = repeated(m, {3, 2, 1});
    CHECK(row.size() == Vec3i{6, 2, 1});
    CHECK(count(row) == 6);
    CHECK(row.at({5, 1, 0}) == 3);
    CHECK_THROWS_AS(repeated(m, {kMaxModelSize, 1, 1}), InvalidArgument);
}

TEST_CASE("align, ground and merge") {
    VoxelModel m({4, 4, 4});
    for_each_cell({4, 4, 4}, [&](Vec3i p) { m.set(p, 2); });
    Document doc = with_model(new_document({4, 4, 4}), 0, m);
    const Added second = add_instance(doc, m, {20, 7, 30});
    doc = second.doc;
    const std::vector<int> nodes{2, second.node};
    CHECK(node_bounds(aligned_nodes(doc, nodes, 0, 0, Edge::Low), second.node, 0)->lo.x == -2);
    CHECK(node_bounds(aligned_nodes(doc, nodes, 0, 0, Edge::High), 2, 0)->hi.x == 22);
    const Document centered = aligned_nodes(doc, nodes, 0, 1, Edge::Center);
    CHECK(node_bounds(centered, 2, 0)->lo.y == node_bounds(centered, second.node, 0)->lo.y);
    CHECK(node_bounds(grounded_nodes(doc, nodes, 0), second.node, 0)->lo.z == 0);
    const Added merged = combined_nodes(doc, nodes, 0, Boolean::Union);
    CHECK(flatten(merged.doc, 0).size() == 1);
    CHECK(count(*merged.doc.models.back()) == 128);
    CHECK(node_bounds(merged.doc, merged.node, 0)->lo == Vec3i{-2, -2, 0});
    CHECK(node_bounds(merged.doc, merged.node, 0)->hi == Vec3i{22, 9, 32});
}

TEST_CASE("merged faces cover every open side once") {
    VoxelModel m({35, 20, 33});
    std::mt19937 rng(8);
    for_each_cell(m.size(), [&](Vec3i p) {
        if (rng() % 3) m.set(p, static_cast<uint8_t>(1 + (p.x / 5 + p.z / 9) % 3));
    });
    int open = 0;
    for_each_voxel(m, [&](Vec3i p, uint8_t) {
        for (int axis = 0; axis < 3; ++axis) open += (m.get(p + unit_axis(axis)) == 0) + (m.get(p - unit_axis(axis)) == 0);
    });
    int covered = 0;
    for (const Quad& q : greedy_mesh(m)) {
        const Vec3i across = q.corners[1] - q.corners[0], along = q.corners[3] - q.corners[0];
        const int area = dot(cross(across, along), q.normal);
        CHECK(area > 0);
        covered += area;
        const Vec3i cell = min(q.corners[0], q.corners[2]) - max(q.normal, Vec3i{});
        CHECK(m.get(cell) == q.color);
        CHECK(m.get(cell + q.normal) == 0);
    }
    CHECK(covered == open);
}

TEST_CASE("GLB structure") {
    VoxelModel m({3, 3, 3});
    m.set({0, 0, 0}, 1);
    m.set({2, 2, 2}, 2);
    const std::vector<std::byte> glb = glb_bytes(greedy_mesh(m), starter_palette(), {});
    uint32_t total = 0, json = 0;
    std::memcpy(&total, glb.data() + 8, 4);
    std::memcpy(&json, glb.data() + 12, 4);
    CHECK(total == glb.size());
    CHECK(json % 4 == 0);
    uint32_t data = 0;
    std::memcpy(&data, glb.data() + 20 + json, 4);
    CHECK(28 + json + data == glb.size());
    CHECK(data == 12 * (4 * 12 * 2 + 6 * 4));
    CHECK_THROWS_AS(glb_bytes({}, starter_palette(), {}), InvalidArgument);
    CHECK_THROWS_AS(ply_text({}, starter_palette()), InvalidArgument);
    CHECK_THROWS_AS(obj_text(std::vector<Quad>{}, "a.mtl"), InvalidArgument);
    CHECK_THROWS_AS(obj_text(SmoothMesh{}, "a.mtl"), InvalidArgument);
    const Image strip = slice_strip(m, starter_palette());
    CHECK_THROWS_AS(slice_strip(VoxelModel({4096, 4096, 256}), starter_palette()), InvalidArgument);
    CHECK(strip.height == 9);
    CHECK(strip.at(0, 2).a == 255);
    CHECK(strip.at(2, 6).a == 255);
    CHECK(strip.at(1, 1).a == 0);
}

TEST_CASE("an exported model comes back the same as a mesh") {
    VoxelModel m({23, 17, 12});
    std::mt19937 rng(4);
    // Lumps, so that there are corners, holes and hidden voxels.
    for (int i = 0; i < 14; ++i) {
        const Vec3i a{static_cast<int>(rng() % 17), static_cast<int>(rng() % 12), static_cast<int>(rng() % 8)};
        m = with_box(m, a, a + Vec3i{5, 4, 3}, static_cast<uint8_t>(1 + rng() % 255));
    }
    m = with_box(m, {0, 0, 0}, {22, 16, 0}, 7);
    m = with_box(m, {0, 0, 11}, {0, 0, 11}, 8);
    const Palette palette = starter_palette();
    const std::map<std::string, Image> pictures{{"colors.png", palette_image(palette)}};
    const ColoredMesh mesh = with_library(with_z_up(read_obj(obj_text(greedy_mesh(m), "m.mtl"))), mtl_text("colors.png"));
    CHECK(mesh.libraries == std::vector<std::string>{"m.mtl"});
    const std::vector<ColoredVoxel> voxels = voxels_from_mesh(mesh, pictures, 23);
    int wrong = 0;
    VoxelModel shell(m.size());
    for (const ColoredVoxel& v : voxels) {
        const uint8_t c = m.at(v.cell);
        shell.set(v.cell, c);
        wrong += c == 0 || !(palette[c] == v.color);
    }
    CHECK(wrong == 0);
    CHECK(shell == hollowed(m));
}

static SmoothMesh mesh_of(const VoxelModel& model) {
    ModelBricks bricks;
    bricks.show(std::make_shared<VoxelModel>(model), nullptr);
    return smooth_mesh(bricks.map());
}

TEST_CASE("a smooth mesh follows the voxels without their steps") {
    // A flat slab, a slope of one to one on it, and a pole one voxel thick.
    VoxelModel m({40, 12, 40});
    m = with_box(m, {0, 0, 0}, {39, 11, 2}, 3);
    for (int i = 0; i < 12; ++i) m = with_box(m, {4 + i, 0, 3}, {4 + i, 11, 3 + i}, 4);
    m = with_box(m, {30, 6, 3}, {30, 6, 30}, 5);
    const SmoothMesh mesh = mesh_of(m);
    std::map<std::pair<int, int>, int> edges;
    float inside = 0.0f;
    for (const SmoothMesh::Face& f : mesh.faces) {
        const auto at = [&](size_t i) { return mesh.points[static_cast<size_t>(f.points[i])]; };
        for (size_t i = 0; i < 4; ++i) {
            const int a = f.points[i], b = f.points[(i + 1) % 4];
            edges[std::minmax(a, b)] += a < b ? 1 : -1;
        }
        inside += dot(at(0), cross(at(1), at(2)) + cross(at(2), at(3))) / 6.0f;
    }
    CHECK(std::all_of(edges.begin(), edges.end(), [](const auto& e) { return e.second == 0; }));
    CHECK(inside == doctest::Approx(count(m)).epsilon(0.05));
    int slope = 0, top = 0, pole = 0;
    for (size_t i = 0; i < mesh.points.size(); ++i) {
        const Vec3f p = mesh.points[i], n = mesh.normals[i];
        CHECK(length(n) == doctest::Approx(1.0f));
        if (p.y > 3.0f && p.y < 9.0f && p.x > 7.0f && p.x < 13.0f && p.z > 4.0f) {
            // In one plane, where the steps were.
            CHECK(p.z - p.x == doctest::Approx(-0.5f).epsilon(0.1));
            CHECK(n.x == doctest::Approx(-0.7071f).epsilon(0.05));
            ++slope;
        }
        if (p.x > 20.0f && p.x < 26.0f && p.y > 3.0f && p.y < 9.0f && p.z > 2.0f) {
            CHECK(std::abs(p.z - 3.0f) < 0.1f);
            ++top;
        }
        if (p.z > 10.0f && p.z < 25.0f && p.x > 25.0f) {
            CHECK(length(Vec3f{p.x - 30.5f, p.y - 6.5f, 0.0f}) > 0.2f);
            ++pole;
        }
    }
    CHECK(slope > 20);
    CHECK(top > 20);
    CHECK(pole > 40);

    // The file holds the same shape and colors.
    const ColoredMesh back = with_library(with_z_up(read_obj(obj_text(mesh, "m.mtl"))), mtl_text("colors.png"));
    CHECK(back.points.size() == mesh.points.size());
    const Palette palette = starter_palette();
    for (const ColoredVoxel& v : voxels_from_mesh(back, {{"colors.png", palette_image(palette)}}, 40)) CHECK((v.color == palette[3] || v.color == palette[4] || v.color == palette[5]));
    CHECK(mesh_of(VoxelModel({3, 3, 3})).faces.empty());
}

TEST_CASE("meshes from Voxeler come back at their own size") {
    for (const Vec3i size : {Vec3i{3, 2, 1}, Vec3i{13, 40, 6}, Vec3i{2000, 3, 3}}) {
        const VoxelModel m = with_box(VoxelModel(size), {0, 0, 0}, size - Vec3i{1, 1, 1}, 4);
        const std::string text = obj_text(greedy_mesh(m), "m.mtl");
        CHECK(usual_mesh_size(read_obj(text)) == std::max({size.x, size.y, size.z}));
        CHECK(document_from_voxels(voxels_from_mesh(with_z_up(read_obj(text)), {}, usual_mesh_size(read_obj(text)))).models.front()->size() == size);
    }
    CHECK(usual_mesh_size(read_obj(obj_text(mesh_of(with_box(VoxelModel({20, 20, 20}), {2, 2, 2}, {13, 9, 9}, 4)), "m.mtl"))) == 12);
    // From elsewhere: a unit is often a meter, or a millimeter.
    const auto triangle = [](const std::string& side) { return "v 0 0 0\nv " + side + " 0 0\nv 0 1 0\nf 1 2 3\n"; };
    CHECK(usual_mesh_size(read_obj(triangle("2"))) == 128);
    CHECK(usual_mesh_size(read_obj(triangle("180.2"))) == 180);
    CHECK(usual_mesh_size(read_obj(triangle("90000"))) == 128);
}

TEST_CASE("meshes become thin, closed voxels of the right color") {
    // A ball of flat pieces, some of them tiny.
    std::string ball;
    constexpr int kAround = 40, kUp = 20;
    for (int j = 0; j <= kUp; ++j)
        for (int i = 0; i < kAround; ++i) {
            const double a = i * 6.283185307179586 / kAround, b = j * 3.141592653589793 / kUp;
            ball += "v " + std::to_string(3.0 + std::sin(b) * std::cos(a)) + " " + std::to_string(-std::cos(b)) + " " + std::to_string(std::sin(b) * std::sin(a)) + (b < 1.5 ? " 1 0 0\n" : " 0 0 1\n");
        }
    for (int j = 0; j < kUp; ++j)
        for (int i = 0; i < kAround; ++i) {
            const auto at = [&](int x, int y) { return " " + std::to_string(y * kAround + x % kAround + 1); };
            ball += "f" + at(i, j) + at(i, j + 1) + at(i + 1, j + 1) + at(i + 1, j) + "\n";
        }
    const std::vector<ColoredVoxel> voxels = voxels_from_mesh(with_z_up(read_obj(ball)), {}, 40);
    VoxelModel shell({40, 40, 40});
    for (const ColoredVoxel& v : voxels) {
        shell.set(v.cell, 1);
        const Vec3f from = to_float(v.cell) + Vec3f{0.5f, 0.5f, 0.5f} - Vec3f{20.0f, 20.0f, 20.0f};
        CHECK(length(from) == doctest::Approx(20.0f).epsilon(0.06));
        if (v.cell.z < 15) CHECK(v.color == Rgba{255, 0, 0, 255});
        if (v.cell.z > 22) CHECK(v.color == Rgba{0, 0, 255, 255});
    }
    const VoxelModel solid_ball = filled(shell);
    CHECK(count(solid_ball) == doctest::Approx(4.0 / 3.0 * 3.14159 * 8000.0).epsilon(0.05));
    CHECK(hollowed(solid_ball) == shell);
    // One missing voxel, and there is no inside.
    VoxelModel open = shell;
    open.set(voxels[voxels.size() / 2].cell, 0);
    CHECK(filled(open) == open);

    // z up, on its side, a hollow corner, a hole in the picture, and names with spaces.
    const std::string corner = "mtllib a b.mtl\nv 0 0 0\nv 4 0 0\nv 4 0 1\nv 1 0 1\nv 1 0 4\nv 0 0 4\nvt 0.25 0.5\nvt 0.75 0.5\nusemtl my red\nf 1/1 2/1 3/1 \\\n4/1 5/1 -1/1\n";
    const std::string library = "newmtl other\nKd 0 1 0\nnewmtl my red\nKd 1 0 0\nmap_Kd -s 1 1 1 -clamp on my picture 2.png\n";
    const ColoredMesh l = with_library(read_obj(corner), library);
    CHECK(l.libraries.front() == "a b.mtl");
    CHECK(l.surfaces.back().picture == "my picture 2.png");
    const std::vector<ColoredVoxel> plain = voxels_from_mesh(l, {}, 8);
    CHECK(plain.size() == 16 + 12);
    for (const ColoredVoxel& v : plain) {
        CHECK(v.color == Rgba{255, 0, 0, 255});
        CHECK((v.cell.x < 2 || v.cell.z < 2));
    }
    const Image half{2, 1, {{10, 20, 30, 255}, {0, 0, 0, 0}}};
    CHECK(voxels_from_mesh(l, {{"my picture 2.png", half}}, 8).front().color == Rgba{10, 20, 30, 255});
    const ColoredMesh seen_through = with_library(read_obj("v 0 0 0\nv 1 0 0\nv 0 0 1\nvt 0.75 0.5\nusemtl my red\nf 1/1 2/1 3/1\n"), library);
    CHECK(voxels_from_mesh(seen_through, {{"my picture 2.png", half}}, 8).empty());

    // A detailed picture is averaged rather than picked at random.
    Image noise{256, 256, {}};
    for (int i = 0; i < 256 * 256; ++i) noise.pixels.push_back((i + i / 256) % 2 ? Rgba{255, 255, 255, 255} : Rgba{0, 0, 0, 255});
    const ColoredMesh sheet = with_library(read_obj("v 0 0 0\nv 1 0 0\nv 1 0 1\nv 0 0 1\nvt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\nusemtl my red\nf 1/1 2/2 3/3 4/4\n"), library);
    for (const ColoredVoxel& v : voxels_from_mesh(sheet, {{"my picture 2.png", noise}}, 16)) CHECK(std::abs(v.color.r - 128) < 3);

    for (const char* bad : {"", "v 0 0 0\n", "v 0 0\nf 1 1 1\n", "v 0 0 0\nf 1 2 3\n", "v 0 0 0\nf 1 1\n", "v 0 0 nan\nf 1 1 1\n", "v 0 0 0\nf 1/2 1/2 1/2\n", "v 0 0 0\nf 0 0 0\n", "v 0 0 0\nf a b c\n", "v 0 0 0\nvt 1e300 0\nf 1 1 1\n", "v 0 0 0\nvt 0 inf\nf 1 1 1\n"}) CHECK_THROWS_AS(read_obj(bad), ImportError);
    CHECK_THROWS_AS(voxels_from_mesh(read_obj("v 0 0 0\nf 1 1 1\n"), {}, 8), ImportError);
}

TEST_CASE("faces of a mesh may leave out numbers and go on in the next line") {
    const std::string points = "v 0 0 0\nv 1 0 0\nv 0 0 1\nvt 0 0\nvt 1 0\nvt 0 1\n";
    for (const char* face : {"f 1 2 3\n", "f 1/ 2/ 3/\n", "f 1// 2// 3//\n", "f 1//1 2//1 3//1\n", "f 1 2 \\\n3\n", "f 1 2 \\\r\n3\r\n"}) {
        CAPTURE(face);
        const ColoredMesh mesh = read_obj(points + face);
        REQUIRE(mesh.triangles.size() == 1);
        CHECK(mesh.triangles[0].points == std::array{0, 1, 2});
        CHECK(mesh.triangles[0].places == std::array{-1, -1, -1});
    }
    for (const char* face : {"f 1/3 2/2 3/1\n", "f 1/3/ 2/2/ 3/1/\n"}) CHECK(read_obj(points + face).triangles.at(0).places == std::array{2, 1, 0});
}

TEST_CASE("files that a mesh names are only taken from its own folder") {
    namespace fs = std::filesystem;
    const fs::path top = fs::temp_directory_path() / "voxeler_beside_test";
    fs::remove_all(top);
    fs::create_directories(top / "mesh/pictures");
    for (const char* file : {"secret.png", "mesh/a.png", "mesh/pictures/b.png"}) write_text(top / file, "x");
    const fs::path mesh = top / "mesh/a.obj", folder = fs::canonical(top / "mesh");
    for (const char* same : {"a.png", "./a.png", "pictures/../a.png", ".\\a.png", "/somewhere/else/a.png", "../a.png"}) {
        CAPTURE(same);
        CHECK(file_beside(mesh, same) == folder / "a.png");
    }
    CHECK(file_beside(mesh, "pictures\\b.png") == folder / "pictures/b.png");
    for (const std::string& none : {std::string{}, std::string{"."}, std::string{"pictures"}, std::string{"c.png"}, std::string{"../secret.png"}, std::string(5000, 'a') + ".png"}) CHECK_FALSE(file_beside(mesh, none));
#ifndef _WIN32
    fs::create_symlink(top / "secret.png", top / "mesh/link.png");
    fs::create_directory_symlink(top, top / "mesh/up");
    fs::create_symlink(top / "mesh/a.png", top / "mesh/same.png");
    CHECK_FALSE(file_beside(mesh, "link.png"));
    CHECK_FALSE(file_beside(mesh, "up/secret.png"));
    CHECK(file_beside(mesh, "same.png") == folder / "a.png");
#endif
    fs::remove_all(top);
}

TEST_CASE("large pictures of a mesh are halved until they fit") {
    Image checkered{64, 16, {}};
    for (int i = 0; i < 64 * 16; ++i) checkered.pixels.push_back((i + i / 64) % 2 ? Rgba{255, 0, 0, 255} : Rgba{0, 0, 255, 255});
    CHECK(at_most(checkered, 64 * 16).pixels == checkered.pixels);
    const Image small = at_most(checkered, 100);
    CHECK(small.width == 16);
    CHECK(small.height == 4);
    CHECK(small.pixels == std::vector<Rgba>(64, Rgba{128, 0, 128, 255}));
    CHECK(at_most(checkered, 0).pixels.size() == 1);
}

TEST_CASE("materials of a mesh are read in no time") {
    std::string mesh = "v 0 0 0\nv 1 0 0\nv 0 0 1\n", library;
    for (int i = 0; i < 30000; ++i) {
        const std::string name = "m" + std::to_string(i) + "\n";
        mesh += "usemtl " + name + "f 1 2 3\n";
        library += "newmtl " + name + "Kd 1 0 0\n";
    }
    library += "map_Kd";
    for (int i = 0; i < 300000; ++i) library += " -s 1";
    library += " last one.png\n";
    const auto start = std::chrono::steady_clock::now();
    const ColoredMesh read = with_library(read_obj(mesh), library);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(5));
    CHECK(read.surfaces.size() == 30001);
    CHECK(read.surfaces.back().color == Rgba{255, 0, 0, 255});
    CHECK(read.surfaces.back().picture == "last one.png");
}

TEST_CASE("a mesh with too much surface is refused before it fills the memory") {
    std::string text = "v 0 0 0\nv 1 0 0.9\nv 0 1 0.9\n";
    for (int i = 0; i < 400; ++i) text += "f 1 2 3\n";
    CHECK_THROWS_AS(voxels_from_mesh(read_obj(text), {}, 1024), ImportError);
}

TEST_CASE("a face with thousands of corners is cut in no time") {
    // The corners of the ring hide all points around its middle, which come last, so that none of them can be cut off early.
    std::string text, face = "f";
    std::mt19937 rng(1);
    constexpr int kCorners = 4096;
    for (int i = 0; i < kCorners; ++i) {
        const double around = i < kCorners / 2 ? i * 2.0945 : static_cast<double>(rng() % 628) * 0.01, away = i < kCorners / 2 ? 1.0 : static_cast<double>(rng() % 100) * 1e-4;
        text += "v " + std::to_string(away * std::cos(around)) + " " + std::to_string(away * std::sin(around)) + " 0\n";
        face += " " + std::to_string(i + 1);
    }
    const auto start = std::chrono::steady_clock::now();
    CHECK(read_obj(text + face + "\n").triangles.size() == kCorners - 2);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(10));

    // A comb. Hollow corners stay hollow, whichever corner comes first.
    for (int first = 0; first < 24; ++first) {
        std::string comb = "v 0 -1 0\nv 11 -1 0\n", around = "f";
        for (int i = 11; i >= 0; --i) comb += "v " + std::to_string(i) + (i % 2 ? " 9 0\n" : " 0 0\n");
        for (int i = 0; i < 14; ++i) around += " " + std::to_string((i + first) % 14 + 1);
        double area = 0.0;
        const ColoredMesh mesh = read_obj(comb + around + "\n");
        for (const ColoredMesh::Triangle& t : mesh.triangles) {
            const auto at = [&](size_t i) { return mesh.points[static_cast<size_t>(t.points[i])]; };
            const float twice = cross(at(1) - at(0), at(2) - at(0)).z;
            CHECK(twice >= 0.0f);
            area += static_cast<double>(twice) / 2.0;
        }
        CHECK(area == doctest::Approx(11.0 + 9.0 * 5.5));
    }
}

TEST_CASE("damaged imports fail cleanly") {
    struct Case {
        std::string file;
        bool is_text;
        std::function<void(const std::string&)> read;
    };
    const auto plain = [](const std::vector<std::byte>& bytes) { return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()); };
    const auto as_qubicle = [](const std::string& file) { document_from_voxels(read_qubicle(bytes_of(file))); };
    const auto as_palette = [](const std::string& file) { palette_from_text(starter_palette(), file); };
    const auto as_points = [](const std::string& file, int longest_side) { document_from_voxels(file.starts_with("p") ? read_ply(bytes_of(file), longest_side, true) : read_xyz(file, longest_side, false)); };
    const std::string corners = "ply\nformat ascii 1.0\nelement vertex 2\nproperty float x\nproperty float y\nproperty float z\nend_header\n0 0 0\n5 1 2\n";
    const std::string packed = "ply\nformat binary_little_endian 1.0\nelement vertex 2\nproperty uchar x\nproperty short y\nproperty float z\nend_header\nabcdefghijklmnop";
    // The first bytes say how large the picture is, the others are its pixels.
    const auto as_picture = [](const std::string& file) {
        const auto byte = [&](size_t i) { return static_cast<uint8_t>(file[i % file.size()]); };
        Image out{1 + byte(0) % 20, 1 + byte(1) % 20, {}};
        for (size_t i = 0; i < static_cast<size_t>(out.width) * static_cast<size_t>(out.height); ++i) out.pixels.push_back({byte(i), byte(i + 1), byte(i + 2), byte(i + 3)});
        return out;
    };
    const Image picture = as_picture("some picture");
    std::vector<Case> cases{
        {plain(qubicle_file(false)), false, as_qubicle},
        {plain(qubicle_file(true)), false, as_qubicle},
        {"GIMP Palette\nName: a\n#\n1 2 3 a\n4 5 6\n", true, as_palette},
        {"JASC-PAL\n0100\n3\n1 2 3\n4 5 6\n255 0 9\n", true, as_palette},
        {"ff0010\n#00ff00\nA0b1C2\n", true, as_palette},
        {"mtllib a\nv 0 0 0 1 0 0\nv 3 0 1\nv 1 2 0\nv 0 1 5\nvt 0 1\nvt 1 0.5\nvt -3 9\nusemtl a\nf 1/1 2//1 -2/1/1 4\nf 1/1 2/2 3/3\nnewmtl a\nKd 1 0 1\nmap_Kd -s 1 b.png\n", true,
         [&](const std::string& file) { voxels_from_mesh(with_library(read_obj(file), file), {{"b.png", picture}}, 40); }},
        {"a picture of some height", false, [&](const std::string& file) { voxels_from_heights(as_picture(file), 1 + static_cast<uint8_t>(file.back())); }},
        {"a picture that stands", false, [&](const std::string& file) { voxels_from_picture(as_picture(file)); }},
    };
    for (const std::string& file : {corners, packed, std::string{"1 2 3 4 5 6\n7 8 9\n"}})
        for (const int longest_side : {0, 50}) cases.push_back({file, true, [=](const std::string& f) { as_points(f, longest_side); }});
    const VoxelModel small({5, 4, 3});
    for (const NamedScript& s : script_library()) cases.push_back({s.source, true, [&](const std::string& file) { run(file, small); }});
    std::mt19937 rng(11);
    int rejected = 0, accepted = 0;
    for (int round = 0; round < 25000; ++round) {
        const Case& one = cases[rng() % cases.size()];
        std::string file = one.file;
        for (unsigned e = 0; e <= rng() % 4; ++e) {
            const size_t at = rng() % file.size();
            const char value = one.is_text ? "()[]+-*/%<>=!?:,.;#\nxyz0159e a"[rng() % 31] : static_cast<char>(rng());
            if (rng() % 3 == 0) file.insert(at, 1, value);
            else file[at] = value;
        }
        try {
            one.read(file);
            ++accepted;
        } catch (const ImportError&) {
            ++rejected;
        } catch (const ScriptError&) {
            ++rejected;
        }
    }
    MESSAGE(accepted, " accepted, ", rejected, " rejected");
    CHECK(accepted > 1000);
    CHECK(rejected > 1000);
}
