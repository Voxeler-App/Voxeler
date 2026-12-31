#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <set>
#include <tuple>

#include "app/editor.hpp"
#include "core/vox_io.hpp"
#include "fixtures.hpp"

using namespace vxl;

namespace {

// Counted from the low corner of the first object, which is centered on the origin.
Ray down(float x, float y) { return {{x - 8.0f, y - 8.0f, 50.0f}, {0.0f, 0.0f, -1.0f}}; }
Ray along_y(float x, float z) { return {{x - 8.0f, -50.0f, z}, {0.0f, 1.0f, 0.0f}}; }

void stroke(Editor& e, std::initializer_list<Ray> rays) {
    bool first = true;
    for (const Ray& r : rays) {
        if (first) e.begin_stroke(r);
        else e.continue_stroke(r);
        first = false;
    }
    e.end_stroke();
}

void select_cells(Editor& e, const std::vector<Vec3i>& cells) { e.select(marks_on(e.model().size(), cells), Combine::Replace); }
VoxelModel marked_box(const Editor& e, Vec3i a, Vec3i b) { return with_box(VoxelModel(e.model().size()), a, b, 1); }
std::vector<Vec3i> selected_cells(const Editor& e) { return e.has_selection() ? cells_of(*e.selection()) : std::vector<Vec3i>{}; }

Editor empty_editor() { return Editor(new_document({16, 16, 16})); }

Editor slab_editor() {
    Editor e = empty_editor();
    e.brush.color = 5;
    e.brush.tool = Tool::Box;
    stroke(e, {down(2.5f, 2.5f), down(9.5f, 7.5f)});
    return e;
}

}  // namespace

TEST_CASE("the voxel brush builds on the floor and does not climb during one stroke") {
    Editor e = empty_editor();
    e.brush.color = 9;
    stroke(e, {down(3.5f, 3.5f), down(3.5f, 3.5f), down(4.5f, 3.5f)});
    CHECK(count(e.model()) == 2);
    CHECK(e.model().at({4, 3, 0}) == 9);
    stroke(e, {down(3.5f, 3.5f)});
    CHECK(e.model().at({3, 3, 1}) == 9);
    e.undo();
    CHECK(count(e.model()) == 2);
    e.undo();
    CHECK(count(e.model()) == 0);
    e.redo();
    CHECK(count(e.model()) == 2);
}

TEST_CASE("box, depth, erase, paint and mirror") {
    Editor e = slab_editor();
    CHECK(count(e.model()) == 48);
    e.brush.depth = 3;
    stroke(e, {down(2.5f, 2.5f), down(3.5f, 3.5f)});
    CHECK(count(e.model()) == 60);
    e.undo();
    e.brush.depth = 1;
    e.brush.action = Action::Paint;
    e.brush.color = 7;
    stroke(e, {down(2.5f, 2.5f), down(3.5f, 2.5f)});
    CHECK(e.model().at({3, 2, 0}) == 7);
    CHECK(e.model().at({4, 2, 0}) == 5);
    e.brush.action = Action::Erase;
    e.brush.tool = Tool::Voxel;
    e.brush.mirror = {true, false, false};
    stroke(e, {down(7.5f, 5.5f)});
    CHECK(count(e.model()) == 46);
}

TEST_CASE("face extrudes by dragging and digs when erasing") {
    Editor e = slab_editor();
    e.brush.tool = Tool::Face;
    stroke(e, {{{-2.5f, -28.0f, 21.0f}, normalize(Vec3f{0.0f, 1.0f, -0.8f})}});
    CHECK(count(e.model()) == 96);
    e.begin_stroke(down(5.5f, 5.5f));
    e.continue_stroke(along_y(5.5f, 5.5f));
    e.end_stroke();
    CHECK(content_bounds(e.model())->hi.z == 6);
    e.brush.action = Action::Erase;
    e.begin_stroke(down(5.5f, 5.5f));
    e.continue_stroke(along_y(5.5f, 3.5f));
    e.end_stroke();
    CHECK(content_bounds(e.model())->hi.z == 3);
}

TEST_CASE("a missed or empty stroke leaves no undo step") {
    Editor e = empty_editor();
    e.brush.action = Action::Erase;
    stroke(e, {down(3.5f, 3.5f)});
    CHECK_FALSE(e.can_undo());
    e = slab_editor();
    e.brush.action = Action::Paint;
    e.brush.tool = Tool::Region;
    stroke(e, {down(4.5f, 4.5f)});
    e.undo();
    CHECK(count(e.model()) == 0);
    e.brush.action = Action::Add;
    e.begin_stroke(down(4.5f, 4.5f));
    e.cancel_stroke();
    CHECK(count(e.model()) == 0);
}

TEST_CASE("undo and redo of a move take the selection along") {
    Editor e = slab_editor();
    const std::vector<Vec3i> cells{{4, 4, 0}, {5, 4, 0}};
    select_cells(e, cells);
    for (int i = 0; i < 3; ++i) e.nudge({0, 0, 2});
    CHECK(selected_cells(e) == std::vector<Vec3i>{{4, 4, 6}, {5, 4, 6}});
    e.undo();
    CHECK(selected_cells(e) == std::vector<Vec3i>{{4, 4, 4}, {5, 4, 4}});
    e.undo();
    e.undo();
    CHECK(selected_cells(e) == cells);
    e.redo();
    CHECK(selected_cells(e) == std::vector<Vec3i>{{4, 4, 2}, {5, 4, 2}});

    e.brush.tool = Tool::Move;
    stroke(e, {down(4.5f, 4.5f), down(12.5f, 4.5f)});
    CHECK(selected_cells(e) == std::vector<Vec3i>{{12, 4, 2}, {13, 4, 2}});
    e.undo();
    CHECK(selected_cells(e) == std::vector<Vec3i>{{4, 4, 2}, {5, 4, 2}});

    // One made since the move is not lost with another step.
    e.redo();
    select_cells(e, {{2, 2, 0}});
    e.recolor_selected();
    e.brush.color = 9;
    e.recolor_selected();
    e.undo();
    CHECK(selected_cells(e) == std::vector<Vec3i>{{2, 2, 0}});

    e.copy();
    e.paste();
    e.nudge({0, 0, 5});
    e.undo();
    CHECK(selected_cells(e) == std::vector<Vec3i>{{2, 2, 0}});
}

TEST_CASE("changing the frame ends a stroke without a trace") {
    Editor e = slab_editor();
    e.apply(with_model_key(e.document(), e.active_node(), 5));
    e.set_frame(5);
    e.fit();
    const VoxelModel later = e.model();
    e.set_frame(0);
    const VoxelModel first = e.model();
    for (const Tool tool : {Tool::Move, Tool::Voxel}) {
        e.brush.tool = tool;
        e.begin_stroke(down(4.5f, 4.5f));
        e.continue_stroke(down(6.5f, 4.5f));
        CHECK(e.editing());
        e.set_frame(5);
        CHECK_FALSE(e.editing());
        e.continue_stroke(down(9.5f, 4.5f));
        e.end_stroke();
        CHECK(e.model() == later);
        e.set_frame(0);
        CHECK(e.model() == first);
    }
}

TEST_CASE("moving a selection over other voxels does not destroy them") {
    Editor e = slab_editor();
    e.brush.tool = Tool::Voxel;
    stroke(e, {down(12.5f, 4.5f)});
    select_cells(e, {{9, 4, 0}});
    for (int i = 0; i < 4; ++i) e.nudge({1, 0, 0});
    CHECK(e.model().at({12, 4, 0}) == 5);
    CHECK(e.model().at({13, 4, 0}) == 5);
    CHECK(e.model().at({9, 4, 0}) == 0);
    CHECK(count(e.model()) == 49);
    CHECK(selected_cells(e) == std::vector<Vec3i>{{13, 4, 0}});

    e.brush.tool = Tool::Move;
    e.begin_stroke(down(13.5f, 4.5f));
    e.continue_stroke(down(12.5f, 4.5f));
    e.continue_stroke(down(12.5f, 9.5f));
    e.end_stroke();
    CHECK(selected_cells(e) == std::vector<Vec3i>{{12, 9, 0}});
    CHECK(count(e.model()) == 49);

    const VoxelModel before = e.model();
    e.begin_stroke(down(12.5f, 9.5f));
    e.continue_stroke(down(4.5f, 4.5f));
    e.cancel_stroke();
    CHECK(e.model() == before);
    CHECK(selected_cells(e) == std::vector<Vec3i>{{12, 9, 0}});
}

TEST_CASE("copy, paste, cut, delete and color picking") {
    Editor e = slab_editor();
    e.select(marked_box(e, {2, 2, 0}, {3, 3, 0}), Combine::Replace);
    e.copy();
    e.paste();
    e.nudge({0, 0, 1});
    CHECK(count(e.model()) == 52);
    e.cut();
    CHECK(count(e.model()) == 48);
    CHECK_FALSE(e.has_selection());
    CHECK(e.color_at(down(4.5f, 4.5f)) == 5);
    CHECK_FALSE(e.color_at(down(0.5f, 0.5f)).has_value());
}

TEST_CASE("screen area selection respects add and subtract") {
    Editor e = slab_editor();
    Camera c;
    c.target = {};
    c.pitch = 1.5f;
    const CameraFrame view = camera_frame(c, 1.0f);
    e.select_area(view, {-1.0f, -1.0f, 1.0f, 1.0f}, Combine::Replace);
    CHECK(e.selected_count() == 48);
    e.select(marked_box(e, {2, 2, 0}, {2, 7, 0}), Combine::Subtract);
    CHECK(e.selected_count() == 42);
    e.select_area(view, {0.99f, 0.99f, 1.0f, 1.0f}, Combine::Replace);
    CHECK_FALSE(e.has_selection());
}

TEST_CASE("resizing drops a stale selection") {
    Editor e = slab_editor();
    e.select_all();
    e.edit_model(resized(e.model(), {8, 8, 8}, {}));
    CHECK_FALSE(e.has_selection());
    e.undo();
    CHECK(e.model().size() == Vec3i{16, 16, 16});
}

TEST_CASE("objects: move, turn, duplicate, group, delete") {
    Editor e = slab_editor();
    const int node = e.active_node();
    e.select_node(node, false);
    e.duplicate_nodes(true);
    REQUIRE(e.selected_nodes().size() == 1);
    const int copy = e.selected_nodes()[0];
    CHECK(e.document().models.size() == 1);
    e.select_node(node, true);
    e.group_selected();
    const int group = e.selected_nodes()[0];
    CHECK(top_level_node(parents_of(e.document()), copy) == group);
    CHECK(e.highlighted_leaves().size() == 2);

    e.turn_nodes(quarter_turn(2));
    const auto before = flatten(e.document(), 0);
    e.select_node(copy, false);
    e.move_nodes({5, 0, 0});
    const auto after = flatten(e.document(), 0);
    for (size_t i = 0; i < after.size(); ++i) {
        const Vec3i d = after[i].transform.translation - before[i].transform.translation;
        CHECK(d == (after[i].node == copy ? Vec3i{5, 0, 0} : Vec3i{}));
    }
    e.turn_nodes(quarter_turn(0));
    CHECK(flatten(e.document(), 0).size() == 2);
    e.select_node(group, false);
    e.ungroup_selected();
    CHECK(e.selected_nodes().size() == 2);
    const auto flat = flatten(e.document(), 0);
    CHECK(top_level_node(parents_of(e.document()), copy) == copy);
    e.delete_nodes();
    CHECK(flatten(e.document(), 0).empty());
    CHECK(e.active_node() == -1);
    e.brush.tool = Tool::Voxel;
    e.begin_stroke(down(4.5f, 4.5f));
    CHECK_FALSE(e.stroking());
    e.undo();
    CHECK(flatten(e.document(), 0).size() == flat.size());
    CHECK(same_content(e.document(), read_vox(write_vox(e.document()))));
}

TEST_CASE("new models become active and drafts make one undo step") {
    Editor e = slab_editor();
    e.add_model({5, 6, 7});
    CHECK(e.model().size() == Vec3i{5, 6, 7});
    Document d = e.document();
    d.palette[3] = {1, 2, 3, 255};
    e.set_draft(d);
    d.palette[3] = {4, 5, 6, 255};
    e.set_draft(d);
    e.commit_draft();
    CHECK(e.document().palette[3] == Rgba{4, 5, 6, 255});
    e.undo();
    CHECK(e.document().palette[3] == starter_palette()[3]);
    CHECK(e.model().size() == Vec3i{5, 6, 7});
}

namespace {

ModelPtr two_tone() {
    VoxelModel m({2, 1, 3});
    for_each_cell({2, 1, 3}, [&](Vec3i p) { m.set(p, p.z == 2 ? 30 : 20); });
    return std::make_shared<VoxelModel>(std::move(m));
}

void set_script(Editor& e, const std::string& source) {
    e.brush.action = Action::Script;
    e.brush.script = std::make_shared<Script>(compile_script(source));
    e.brush.script_values.clear();
    for (const ScriptArgument& a : e.brush.script->arguments) e.brush.script_values.push_back(a.value);
}

}  // namespace

TEST_CASE("stamps stand on the floor and on walls, and tile while dragging") {
    Editor e = empty_editor();
    e.brush.tool = Tool::Stamp;
    e.brush.stamp_kind = StampKind::Solid;
    e.brush.solid = two_tone();
    CHECK(e.hover(down(8.5f, 8.5f)).boxes.at(0).lo.z == 0);
    stroke(e, {down(8.5f, 8.5f)});
    CHECK(count(e.model()) == 6);
    CHECK(e.model().at({7, 8, 0}) == 20);
    CHECK(e.model().at({8, 8, 2}) == 30);
    e.undo();
    stroke(e, {down(4.5f, 4.5f), down(5.4f, 4.5f), down(6.5f, 4.5f), down(8.5f, 5.5f)});
    CHECK(count(e.model()) == 18);
    e.undo();
    // On the far wall the stamp's top points at the viewer.
    stroke(e, {along_y(8.5f, 8.5f)});
    CHECK(count(e.model()) == 6);
    CHECK(e.model().at({8, 13, 8}) == 30);
    CHECK(e.model().at({8, 15, 8}) == 20);
    e.undo();
    e.brush.turn_stamp = false;
    stroke(e, {along_y(8.5f, 8.5f)});
    CHECK(e.model().at({8, 15, 9}) == 30);
}

TEST_CASE("stamps erase, paint and mirror") {
    Editor e = slab_editor();
    e.brush.tool = Tool::Stamp;
    e.brush.stamp_kind = StampKind::Solid;
    e.brush.solid = two_tone();
    e.brush.action = Action::Paint;
    stroke(e, {down(5.5f, 5.5f)});
    CHECK(count(e.model()) == 48);
    CHECK(e.model().at({5, 5, 0}) == 30);
    e.brush.action = Action::Erase;
    stroke(e, {down(5.5f, 5.5f)});
    CHECK(count(e.model()) == 46);
    e.brush.action = Action::Add;
    e.brush.mirror = {true, false, false};
    e.edit_model(VoxelModel({16, 16, 16}));
    stroke(e, {down(3.5f, 3.5f)});
    CHECK(count(e.model()) == 12);
    CHECK(e.model().at({12, 3, 2}) == 30);
}

TEST_CASE("a fill with a stamp repeats across a shape") {
    Editor e = empty_editor();
    e.brush.fill = Fill::Stamp;
    e.brush.stamp_kind = StampKind::Solid;
    CHECK_THROWS_AS(stroke(e, {down(1.5f, 1.5f)}), InvalidArgument);
    e.cancel_stroke();
    VoxelModel checks({2, 2, 1});
    checks.set({0, 0, 0}, 7);
    checks.set({1, 1, 0}, 8);
    e.brush.solid = std::make_shared<VoxelModel>(checks);
    e.brush.tool = Tool::Box;
    stroke(e, {down(0.5f, 0.5f), down(7.5f, 7.5f)});
    CHECK(count(e.model()) == 32);
    CHECK(e.model().at({4, 6, 0}) == 7);
    CHECK(e.model().at({5, 7, 0}) == 8);
}

TEST_CASE("script brush works through every shape tool") {
    Editor e = empty_editor();
    e.brush.color = 40;
    set_script(e, "(x + y) % 2 ? color : color + 1");
    e.brush.tool = Tool::Box;
    stroke(e, {down(0.5f, 0.5f), down(3.5f, 3.5f)});
    CHECK(count(e.model()) == 16);
    CHECK(e.model().at({1, 0, 0}) == 40);
    CHECK(e.model().at({1, 1, 0}) == 41);
    e.brush.tool = Tool::Face;
    stroke(e, {down(1.5f, 1.5f)});
    CHECK(count(e.model()) == 32);
    set_script(e, "arg to = 90 [1 .. 255]\nold ? to : 0");
    e.brush.tool = Tool::Region;
    stroke(e, {down(1.5f, 1.5f)});
    CHECK(e.model().at({1, 1, 1}) == 90);
    CHECK(count(e.model()) == 32);
    e.brush.tool = Tool::Voxel;
    e.brush.size = 3;
    stroke(e, {down(1.5f, 1.5f)});
    CHECK(e.model().at({2, 2, 1}) == 90);
}

TEST_CASE("scripts run on the model, on the selection and as an animation") {
    Editor e = slab_editor();
    set_script(e, "old ? 60 + frame : 0");
    select_cells(e, {{2, 2, 0}, {3, 2, 0}});
    e.run_script_on_model();
    CHECK(e.model().at({3, 2, 0}) == 60);
    CHECK(e.model().at({4, 2, 0}) == 5);
    e.clear_selection();
    e.run_script_on_frames(4);
    CHECK(last_frame(e.document()) == 3);
    for (int f = 0; f < 4; ++f) {
        e.set_frame(f);
        CHECK(e.model().at({4, 2, 0}) == 60 + f);
    }
    e.undo();
    CHECK(last_frame(e.document()) == 0);
    CHECK_THROWS_AS(e.run_script_on_frames(0), InvalidArgument);
    e.brush.script.reset();
    CHECK_THROWS_AS(e.run_script_on_model(), InvalidArgument);
}

TEST_CASE("the frames of a script share one limit") {
    Editor e{new_document({256, 256, 256})};
    set_script(e, "old");
    e.run_script_on_frames(2);
    CHECK(last_frame(e.document()) == 1);
    CHECK_THROWS_AS(e.run_script_on_frames(64), InvalidArgument);
    CHECK(last_frame(e.document()) == 1);
}

TEST_CASE("taking a stamp crops to the content") {
    Editor e = slab_editor();
    e.take_stamp();
    CHECK(e.brush.solid->size() == Vec3i{8, 6, 1});
    select_cells(e, {{2, 2, 0}, {4, 2, 0}});
    e.take_stamp();
    CHECK(e.brush.solid->size() == Vec3i{3, 1, 1});
    CHECK(count(*e.brush.solid) == 2);
}

TEST_CASE("aligning, grounding, merging and adding scenes") {
    Editor e = slab_editor();
    e.set_selected_nodes({e.active_node()});
    e.duplicate_nodes(false);
    e.move_nodes({3, 5, 9});
    const int copy = e.selected_nodes().front();
    e.set_selected_nodes({2, copy});
    e.align_selected(1, Edge::Low);
    e.ground_selected();
    e.set_selected_nodes({copy});
    CHECK(e.selected_bounds()->lo.z == 0);
    CHECK(e.selected_bounds()->lo.y == -8);
    e.set_selected_nodes({2, copy});
    e.combine_selected(Boolean::Union);
    CHECK(flatten(e.document(), 0).size() == 1);
    CHECK(count(e.model()) == 96);
    e.undo();
    CHECK(flatten(e.document(), 0).size() == 2);

    const Document other = slab_editor().document();
    e.add_scene(other, "more");
    CHECK(flatten(e.document(), 0).size() == 3);
    CHECK(e.selected_nodes().size() == 1);
    Editor blank = empty_editor();
    blank.add_scene(other, "first");
    CHECK(flatten(blank.document(), 0).size() == 1);
    CHECK(blank.can_undo());
}

namespace {

using Placed = std::set<std::tuple<int, int, int, int>>;

Placed scene_voxels(const Editor& e) {
    Placed out;
    for (const Instance& i : flatten(e.document(), e.frame())) {
        const VoxelModel& m = *e.document().models[static_cast<size_t>(i.model)];
        for_each_voxel(m, [&](Vec3i p, uint8_t c) {
            const Vec3i w = world_cell(i, m.size(), p);
            out.insert({w.x, w.y, w.z, c});
        });
    }
    return out;
}

std::vector<Rotation> all_turns() {
    std::vector<Rotation> out;
    for (const auto& axes : {std::array{0, 1, 2}, {0, 2, 1}, {1, 0, 2}, {1, 2, 0}, {2, 0, 1}, {2, 1, 0}})
        for (int signs = 0; signs < 8; ++signs) {
            Rotation r;
            for (size_t i = 0; i < 3; ++i) r.rows[i] = unit_axis(axes[i]) * (signs >> i & 1 ? -1 : 1);
            out.push_back(r);
        }
    return out;
}

FlatStamp corner_mark() {
    FlatStamp s;
    s.size = 4;
    s.depth = 2;
    // An L, which looks different after any turn or flip.
    for (int row = 0; row < 4; ++row) s.cells[FlatStamp::index(0, row)] = 1;
    s.cells[FlatStamp::index(1, 3)] = 1;
    return s;
}

}  // namespace

TEST_CASE("a turned or flipped object is sculpted as it looks") {
    const std::vector<std::pair<std::string, void (*)(Editor&)>> steps{
        {"box", [](Editor& e) { e.brush.tool = Tool::Box; e.brush.depth = 2; stroke(e, {down(2.5f, 3.5f), down(9.5f, 7.5f)}); }},
        {"box up a wall", [](Editor& e) { stroke(e, {down(12.5f, 10.5f), along_y(14.5f, 6.5f)}); }},
        {"mirrored brush", [](Editor& e) { e.brush.tool = Tool::Voxel; e.brush.mirror = {true, false, false}; e.brush.color = 9; stroke(e, {down(1.5f, 12.5f)}); e.brush.mirror = {}; }},
        {"wide brush", [](Editor& e) { e.brush.size = 2; stroke(e, {down(13.5f, 13.5f)}); e.brush.size = 1; }},
        {"flat stamp on the floor", [](Editor& e) { e.brush.tool = Tool::Stamp; e.brush.flat = corner_mark(); stroke(e, {down(12.5f, 4.5f)}); }},
        {"flat stamp on a wall", [](Editor& e) { stroke(e, {along_y(4.5f, 9.5f)}); }},
        {"solid stamp on a wall", [](Editor& e) { e.brush.stamp_kind = StampKind::Solid; e.brush.solid = two_tone(); stroke(e, {along_y(11.5f, 11.5f)}); }},
        {"solid stamp upright", [](Editor& e) { e.brush.turn_stamp = false; stroke(e, {along_y(13.5f, 6.5f)}); }},
        {"filled box", [](Editor& e) { e.brush.stamp_kind = StampKind::Flat; e.brush.fill = Fill::Stamp; e.brush.tool = Tool::Box; e.brush.color = 33; stroke(e, {along_y(1.5f, 11.5f), along_y(8.5f, 15.5f)}); e.brush.fill = Fill::Color; }},
        {"face", [](Editor& e) { e.brush.tool = Tool::Face; stroke(e, {down(5.5f, 5.5f), along_y(5.5f, 4.5f)}); }},
        {"script", [](Editor& e) { set_script(e, "old ? (z > 3 ? 50 : 60 + x % 4) : 0"); e.run_script_on_model(); }},
        {"nudge", [](Editor& e) { e.nudge({1, 0, 0}); e.nudge({0, -1, 2}); }},
        {"move", [](Editor& e) { e.brush.tool = Tool::Move; e.brush.action = Action::Add; stroke(e, {down(5.5f, 5.5f), down(7.5f, 6.5f)}); e.clear_selection(); }},
        {"resize", [](Editor& e) { e.resize({20, 17, 13}); }},
        {"scale", [](Editor& e) { e.stretch({10, 34, 13}); }},
        {"repeat", [](Editor& e) { e.repeat({2, 1, 3}); }},
        {"fit", [](Editor& e) { e.fit(); }},
        {"double", [](Editor& e) { e.stretch(e.size() * 2); }},
    };
    Editor plain = empty_editor();
    std::vector<Editor> turned;
    for (const Rotation& r : all_turns()) {
        turned.push_back(empty_editor());
        turned.back().turn_nodes(r);
    }
    for (const auto& [name, step] : steps) {
        CAPTURE(name);
        const Placed before = scene_voxels(plain);
        step(plain);
        const Placed expected = scene_voxels(plain);
        if (name != "fit") CHECK(expected != before);
        else CHECK(expected == before);
        for (size_t i = 0; i < turned.size(); ++i) {
            CAPTURE(i);
            step(turned[i]);
            CHECK(scene_voxels(turned[i]) == expected);
            CHECK(turned[i].size() == plain.size());
        }
    }
}

TEST_CASE("a flat stamp reads upright on every side") {
    Editor e = empty_editor();
    e.brush.tool = Tool::Stamp;
    e.brush.flat = corner_mark();
    e.brush.flat.depth = 1;
    // On the far wall, seen from the front: the stem on the left, the foot at the bottom right of it.
    stroke(e, {along_y(8.5f, 8.5f)});
    const Box b = *content_bounds(e.model());
    const Vec3i high = b.hi - Vec3i{1, 1, 1};
    CHECK(b.lo.y == 15);
    CHECK(b.size() == Vec3i{2, 1, 4});
    CHECK(e.model().at({b.lo.x, 15, high.z}) != 0);
    CHECK(e.model().at({high.x, 15, b.lo.z}) != 0);
    CHECK(e.model().at({high.x, 15, high.z}) == 0);
    const Editor::Hover hover = e.hover(along_y(3.5f, 3.5f));
    CHECK(cells_in(hover.drawing) == 5);
    CHECK(hover.side == Vec3i{0, -1, 0});
}

TEST_CASE("brushes build on other objects, and point at the ones out of reach") {
    Editor e = slab_editor();
    const int slab = e.active_node();
    e.add_model({6, 6, 6});
    const int small = e.active_node();
    CHECK(small != slab);
    CHECK(e.selected_nodes() == std::vector<int>{small});
    // Beside the first one, so nothing overlaps.
    CHECK(e.selected_bounds()->lo.x == 8);
    CHECK(e.hover(down(4.5f, 4.5f)).other == slab);
    e.begin_stroke(down(4.5f, 4.5f));
    CHECK_FALSE(e.stroking());

    // Moved over the slab, its box takes voxels that rest on the slab.
    e.move_nodes({-13, 0, 0});
    e.brush.tool = Tool::Voxel;
    e.brush.color = 44;
    CHECK_FALSE(e.hover(down(4.5f, 6.5f)).other.has_value());
    CHECK(e.hover(down(4.5f, 6.5f)).boxes == Boxes{box_between({-4, -2, 1}, {-4, -2, 1})});
    stroke(e, {down(4.5f, 6.5f)});
    CHECK(count(e.model()) == 1);
    CHECK(scene_voxels(e).contains({-4, -2, 1, 44}));
    CHECK(e.color_at(down(4.5f, 6.5f)) == 44);
    CHECK(e.color_at(down(8.5f, 6.5f)) == 5);
    // Erasing never reaches into another object.
    e.brush.action = Action::Erase;
    CHECK(e.hover(down(8.5f, 6.5f)).other == slab);

    // Alone, the slab is out of the way.
    e.set_alone(true);
    CHECK_FALSE(e.hover(down(8.5f, 6.5f)).other.has_value());
    CHECK(e.others().empty());
    e.set_alone(false);
    e.select_node(slab, false);
    CHECK(e.active_node() == slab);
    CHECK(e.others().size() == 1);
}

TEST_CASE("something is always selected, and hidden objects are left alone") {
    Editor e = slab_editor();
    const int first = e.active_node();
    CHECK(e.selected_nodes() == std::vector<int>{first});
    e.duplicate_nodes(false);
    const int second = e.active_node();
    CHECK(e.selected_nodes() == std::vector<int>{second});
    e.select_node(second, true);
    CHECK(e.selected_nodes() == std::vector<int>{second});
    e.select_node(first, true);
    CHECK(e.selected_nodes().size() == 2);
    e.set_selected_nodes({second});
    e.delete_nodes();
    CHECK(e.active_node() == first);
    CHECK(e.selected_nodes() == std::vector<int>{first});
    e.apply(with_visibility(e.document(), first, false));
    e.brush.tool = Tool::Voxel;
    e.begin_stroke(down(1.5f, 1.5f));
    CHECK_FALSE(e.stroking());
    CHECK(e.hover(down(1.5f, 1.5f)).boxes.empty());
}

TEST_CASE("the selection box surrounds the selected voxels in the scene") {
    Editor e = empty_editor();
    CHECK_FALSE(e.selection_box().has_value());
    e.brush.tool = Tool::Box;
    stroke(e, {down(2.5f, 3.5f), down(9.5f, 7.5f)});
    e.select(marked_box(e, {0, 0, 0}, {5, 15, 15}), Combine::Replace);
    REQUIRE(e.selection_box().has_value());
    CHECK(e.selection_box()->lo == Vec3i{-6, -5, 0});
    CHECK(e.selection_box()->hi == Vec3i{-2, 0, 1});
    e.nudge({1, 0, 3});
    CHECK(e.selection_box()->lo == Vec3i{-5, -5, 3});
    e.clear_selection();
    CHECK_FALSE(e.selection_box().has_value());

    e.turn_nodes(quarter_turn(2));
    e.select_all();
    const Placed voxels = scene_voxels(e);
    Vec3i low{99, 99, 99}, high{-99, -99, -99};
    for (const auto& [x, y, z, c] : voxels) low = min(low, Vec3i{x, y, z}), high = max(high, Vec3i{x, y, z});
    CHECK(e.selection_box()->lo == low);
    CHECK(e.selection_box()->hi == high + Vec3i{1, 1, 1});
}

TEST_CASE("the script brush draws the same on a turned object") {
    const auto drawn = [](bool turned) {
        Editor e(with_model(new_document({16, 16, 16}), 0, solid({16, 16, 16}, 5)));
        if (turned) {
            e.turn_nodes(quarter_turn(2));
            e.turn_nodes(quarter_turn(1));
        }
        e.brush.size = 2;
        set_script(e, "z > 12 && x % 3 ? 60 + x + y * 2 : old");
        stroke(e, {{{-4.5f, -6.5f, 50.0f}, {0.0f, 0.0f, -1.0f}}, {{0.5f, -4.5f, 50.0f}, {0.0f, 0.0f, -1.0f}}});
        return scene_voxels(e);
    };
    CHECK(drawn(true) == drawn(false));
}

TEST_CASE("a box runs from corner to corner") {
    Editor e = empty_editor();
    e.brush.tool = Tool::Box;
    const auto extent = [&] {
        const auto b = content_bounds(e.model());
        return b ? std::pair{b->lo, b->hi - Vec3i{1, 1, 1}} : std::pair{Vec3i{}, Vec3i{}};
    };
    const auto spans = [&](Vec3i lo, Vec3i hi) {
        CHECK(extent() == std::pair{lo, hi});
        CHECK(count(e.model()) == volume(hi - lo + Vec3i{1, 1, 1}));
    };
    // From the floor onto the far wall: as high as the pointer.
    stroke(e, {down(3.5f, 9.5f), along_y(8.5f, 6.5f)});
    spans({3, 9, 0}, {8, 15, 6});
    e.undo();
    // Back on the floor it is flat again.
    stroke(e, {down(3.5f, 9.5f), along_y(8.5f, 6.5f), down(8.5f, 12.5f)});
    spans({3, 9, 0}, {8, 12, 0});
    e.undo();
    // Past the walls it reaches their edge, also when the pointer never touched them on the way.
    stroke(e, {down(3.5f, 9.5f), along_y(8.5f, 14.5f), along_y(8.5f, 40.5f)});
    spans({3, 9, 0}, {8, 15, 15});
    e.undo();
    stroke(e, {down(3.5f, 9.5f), along_y(40.5f, 40.5f)});
    spans({3, 9, 0}, {15, 15, 15});
    e.undo();
    stroke(e, {down(3.5f, 9.5f), down(-20.5f, 12.5f)});
    spans({0, 9, 0}, {3, 12, 0});
    e.undo();
    e.walls = false;
    stroke(e, {down(3.5f, 9.5f), down(40.5f, 12.5f)});
    spans({3, 9, 0}, {15, 12, 0});
    e.undo();
    e.walls = true;
    e.brush.depth = 40;
    stroke(e, {down(3.5f, 9.5f), down(4.5f, 9.5f)});
    spans({3, 9, 0}, {4, 9, 15});
    e.undo();
    e.brush.depth = 1;
    CHECK(e.model().size() == Vec3i{16, 16, 16});
    // One that starts outside makes the object larger.
    stroke(e, {down(18.5f, 3.5f), down(20.5f, 5.5f)});
    CHECK(e.model().size() == Vec3i{21, 16, 16});
    CHECK(count(e.model()) == 9);
    e.undo();
    // More layers than the wall asks for, then fewer.
    e.brush.depth = 9;
    stroke(e, {down(3.5f, 9.5f), along_y(8.5f, 6.5f)});
    spans({3, 9, 0}, {8, 15, 8});
    e.undo();
    e.brush.depth = 3;
    stroke(e, {down(3.5f, 9.5f), along_y(8.5f, 6.5f)});
    spans({3, 9, 0}, {8, 15, 6});

    // Onto the side of voxels, and back into them when erasing.
    e.brush.depth = 1;
    stroke(e, {down(0.5f, 2.5f), along_y(4.5f, 4.5f)});
    CHECK(e.model().at({0, 2, 4}) != 0);
    CHECK(e.model().at({4, 8, 4}) != 0);
    CHECK(e.model().at({0, 2, 5}) == 0);
    e.brush.action = Action::Erase;
    stroke(e, {down(8.5f, 15.5f), along_y(3.5f, 5.5f)});
    CHECK(e.model().at({8, 15, 6}) == 0);
    CHECK(e.model().at({3, 9, 5}) == 0);
    CHECK(e.model().at({3, 9, 6}) == 0);
    CHECK(e.model().at({3, 9, 4}) != 0);
}

TEST_CASE("a trail is one stroke, however often it crosses itself") {
    const auto draw = [](Editor& e, Tool tool, Action action) {
        e.brush.tool = tool;
        e.brush.action = action;
        e.brush.size = 3;
        e.brush.mirror = {true, false, false};
        stroke(e, {down(3.5f, 3.5f), down(6.5f, 4.5f), down(3.5f, 3.5f), down(9.5f, 9.5f), down(6.5f, 4.5f)});
    };
    Editor e = slab_editor();
    draw(e, Tool::Voxel, Action::Erase);
    // One layer deep, although the ray meets the floor below on the way back.
    CHECK(count(e.model()) == 48 - 9 - 9 - 6);
    e.undo();
    CHECK(count(e.model()) == 48);

    // Scripts change each cell once.
    set_script(e, "old ? old + 1 : 0");
    draw(e, Tool::Voxel, Action::Script);
    for_each_voxel(e.model(), [&](Vec3i, uint8_t c) { CHECK((c == 5 || c == 6)); });
    CHECK(count(color_marks(e.model(), 6)) > 9);
}

TEST_CASE("a failed stroke leaves nothing behind") {
    Editor e = slab_editor();
    e.brush.tool = Tool::Stamp;
    e.brush.stamp_kind = StampKind::Solid;
    const int revision = e.revision();
    CHECK_THROWS_AS(e.begin_stroke(down(4.5f, 4.5f)), InvalidArgument);
    CHECK_FALSE(e.stroking());
    CHECK(count(e.model()) == 48);
    CHECK(e.hover(down(4.5f, 4.5f)).boxes.empty());
    CHECK(e.revision() >= revision);
}

TEST_CASE("drawing past the walls makes the object grow") {
    Editor e = empty_editor();
    e.brush.color = 5;
    // On the ground beside it. Voxels keep their place in the scene.
    stroke(e, {down(3.5f, 3.5f)});
    stroke(e, {down(-4.5f, 20.5f)});
    CHECK(scene_voxels(e) == Placed{{-5, -5, 0, 5}, {-13, 12, 0, 5}});
    CHECK(e.model().size() == Vec3i{21, 21, 16});
    e.undo();
    CHECK(e.model().size() == Vec3i{16, 16, 16});
    e.redo();
    CHECK(scene_voxels(e) == Placed{{-5, -5, 0, 5}, {-13, 12, 0, 5}});
    e.undo();

    SUBCASE("in one stroke, that can be taken back") {
        select_cells(e, {{3, 3, 0}});
        const VoxelModel before = e.model();
        e.brush.size = 3;
        e.begin_stroke(down(8.5f, 8.5f));
        for (const float x : {12.5f, 17.5f, 22.5f, -9.5f}) e.continue_stroke(down(x, 8.5f));
        // Not into the ground.
        CHECK(e.model().size() == Vec3i{24 + 11, 16, 16});
        CHECK(count(e.model()) == 1 + 5 * 3 * 3 * 2);
        CHECK(scene_voxels(e).contains({-5, -5, 0, 5}));
        CHECK(e.selection_box() == box_between({-5, -5, 0}, {-5, -5, 0}));
        e.cancel_stroke();
        CHECK(e.model() == before);
        CHECK(e.selection_box() == box_between({-5, -5, 0}, {-5, -5, 0}));
    }
    SUBCASE("mirrored on both sides alike") {
        e.brush.mirror = {true, false, false};
        stroke(e, {down(20.5f, 8.5f)});
        CHECK(e.model().size() == Vec3i{26, 16, 16});
        CHECK(scene_voxels(e) == Placed{{-5, -5, 0, 5}, {12, 0, 0, 5}, {-13, 0, 0, 5}});
        stroke(e, {down(21.5f, 8.5f)});
        CHECK(scene_voxels(e).size() == 5);
        CHECK(scene_voxels(e).contains({-14, 0, 0, 5}));
        // The mirror image does not go through a wall either.
        e.brush.size = 3;
        const Vec3i size = e.model().size();
        stroke(e, {{{0.5f, 0.5f, 3.5f}, {1.0f, 0.0f, 0.0f}}});
        CHECK(e.model().size() == size);
    }
    SUBCASE("turned, flipped and moved") {
        e.turn_nodes(quarter_turn(2));
        e.turn_nodes(reflection(0));
        e.turn_nodes(quarter_turn(1));
        e.move_nodes({3, 0, -e.selected_bounds()->lo.z});
        Placed expected = scene_voxels(e);
        e.brush.tool = Tool::Line;
        stroke(e, {{{40.5f, 1.5f, 9.0f}, {0.0f, 0.0f, -1.0f}}, {{40.5f, -30.5f, 9.0f}, {0.0f, 0.0f, -1.0f}}});
        for (int y = -31; y <= 1; ++y) expected.insert({40, y, 0, 5});
        CHECK(scene_voxels(e) == expected);
        CHECK(e.selected_bounds()->lo.z == 0);
    }
    SUBCASE("not where it was not meant to") {
        // Toward the horizon, from below, with the ground hidden, or without adding voxels.
        const Ray flat{{0.0f, 0.0f, 9.0f}, normalize(Vec3f{1.0f, 0.0f, -0.05f})}, below{{40.0f, 0.0f, -9.0f}, {0.0f, 0.0f, 1.0f}};
        e.walls = false;
        for (const Ray& r : {flat, below}) CHECK(e.hover(r).boxes.empty());
        CHECK(e.hover(down(40.5f, 0.5f)).boxes == Boxes{box_between({32, -8, 0}, {32, -8, 0})});
        e.ground = false;
        CHECK(e.hover(down(40.5f, 0.5f)).boxes.empty());
        CHECK(e.hover(down(10.5f, 0.5f)).boxes.empty());
        e.walls = e.ground = true;
        for (const Action a : {Action::Erase, Action::Paint, Action::Script}) {
            e.brush.action = a;
            CHECK(e.hover(down(40.5f, 0.5f)).boxes.empty());
        }
        // A stroke that starts up on voxels does not fall to the ground.
        e.brush.action = Action::Add;
        stroke(e, {down(3.5f, 3.5f), down(40.5f, 0.5f)});
        CHECK(count(e.model()) == 2);
    }
    SUBCASE("not with other voxels at other frames") {
        e.apply(with_model_key(e.document(), e.active_node(), 5));
        CHECK(e.hover(down(40.5f, 0.5f)).boxes.empty());
        e.brush.tool = Tool::Box;
        stroke(e, {down(8.5f, 8.5f), down(40.5f, 8.5f)});
        CHECK(e.model().size() == Vec3i{16, 16, 16});
        CHECK(count(e.model()) == 1 + 8);
    }
    SUBCASE("a linked copy grows along") {
        e.duplicate_nodes(true);
        stroke(e, {down(18.5f, -2.5f)});
        CHECK(scene_voxels(e).size() == 4);
        CHECK(scene_voxels(e).contains({10, -11, 0, 5}));
        CHECK(scene_voxels(e).contains({-6, -11, 0, 5}));
    }
}

TEST_CASE("moved and pasted voxels make the object grow, and shrink again on the way back") {
    Editor e = slab_editor();
    const VoxelModel slab = e.model();
    const Placed before = scene_voxels(e);
    select_cells(e, {{2, 2, 0}, {3, 2, 0}});
    e.nudge({-5, 0, 0});
    CHECK(e.model().size() == Vec3i{19, 16, 16});
    CHECK(scene_voxels(e).contains({-11, -6, 0, 5}));
    CHECK(e.selection_box() == box_between({-11, -6, 0}, {-10, -6, 0}));
    e.nudge({0, -4, 0});
    CHECK(e.model().size() == Vec3i{19, 18, 16});
    CHECK(count(e.model()) == 48);
    e.nudge({5, 4, 0});
    CHECK(e.model() == slab);
    CHECK(scene_voxels(e) == before);

    // The same by dragging, in one step.
    e.brush.tool = Tool::Move;
    stroke(e, {down(2.5f, 2.5f), down(-3.5f, 2.5f), down(-1.5f, 0.5f)});
    CHECK(e.model().size() == Vec3i{18, 16, 16});
    CHECK(scene_voxels(e).contains({-10, -8, 0, 5}));
    stroke(e, {down(-1.5f, 0.5f), down(2.5f, 2.5f)});
    CHECK(e.model() == slab);
    CHECK(scene_voxels(e) == before);
    e.begin_stroke(down(2.5f, 2.5f));
    e.continue_stroke(down(-3.5f, 2.5f));
    e.cancel_stroke();
    CHECK(scene_voxels(e) == before);
    CHECK(e.selection_box() == box_between({-6, -6, 0}, {-5, -6, 0}));

    e.copy();
    e.add_model({1, 1, 1});
    e.paste();
    CHECK(e.model().size() == Vec3i{4, 3, 1});
    CHECK(e.selected_count() == 2);
}

TEST_CASE("copies keep their direction in the scene, whichever way the objects are turned") {
    Editor e = slab_editor();
    select_cells(e, {{2, 2, 0}, {3, 2, 0}, {4, 2, 0}, {4, 3, 0}});
    e.copy();
    const Box copied = *e.selection_box();
    CHECK(copied.size() == Vec3i{3, 2, 1});
    for (const Rotation& turn : {quarter_turn(2), quarter_turn(0), quarter_turn(1)}) {
        e.add_model({16, 16, 16});
        e.turn_nodes(turn);
        const Vec3i low = e.selected_bounds()->lo;
        e.paste();
        CHECK(e.selection_box() == moved(copied, low - Vec3i{-8, -8, 0}));
        // The next one gets it from this one.
        e.copy();
    }
}

TEST_CASE("a move for which there is no room left changes nothing") {
    // As many blocks as an object can have, all of them the same one.
    Editor e(with_model(new_document({16, 16, 16}), 0, repeated(solid({16, 16, 16}, 5), {64, 64, 32})));
    const std::vector<Vec3i> cells{{1023, 1018, 5}};
    select_cells(e, cells);
    CHECK_THROWS_AS(e.nudge({1, 0, 0}), InvalidArgument);
    CHECK(e.selection()->size() == e.model().size());
    CHECK(selected_cells(e) == cells);
    CHECK_FALSE(e.can_undo());
    e.brush.tool = Tool::Move;
    e.begin_stroke({{600.0f, 502.5f, 5.5f}, {-1.0f, 0.0f, 0.0f}});
    REQUIRE(e.stroking());
    CHECK_THROWS_AS(e.continue_stroke({{600.0f, 522.5f, 5.5f}, {-1.0f, 0.0f, 0.0f}}), InvalidArgument);
    e.end_stroke();
    CHECK(selected_cells(e) == cells);
    CHECK_FALSE(e.can_undo());
}

TEST_CASE("the work plane takes voxels in mid-air") {
    Editor e = empty_editor();
    e.brush.color = 5;
    e.place_plane(2);
    CHECK(e.plane == WorkPlane{2, 8});
    // The same layer from above and from below, inside the walls and outside.
    const Ray up{{-4.5f, -4.5f, -50.0f}, {0.0f, 0.0f, 1.0f}};
    CHECK(e.hover(down(3.5f, 3.5f)).boxes == Boxes{box_between({-5, -5, 8}, {-5, -5, 8})});
    CHECK(e.hover(up).boxes == Boxes{box_between({-5, -5, 8}, {-5, -5, 8})});
    stroke(e, {down(3.5f, 3.5f), down(-4.5f, 3.5f)});
    CHECK(scene_voxels(e) == Placed{{-5, -5, 8, 5}, {-13, -5, 8, 5}});
    // A voxel in front of it comes first, one behind it does not.
    CHECK(e.hover(down(3.5f, 3.5f)).boxes == Boxes{box_between({-5, -5, 9}, {-5, -5, 9})});
    e.plane->at = 12;
    CHECK(e.hover(down(3.5f, 3.5f)).boxes == Boxes{box_between({-5, -5, 12}, {-5, -5, 12})});
    // Erasing goes through.
    e.brush.action = Action::Erase;
    CHECK(e.hover(down(3.5f, 3.5f)).boxes == Boxes{box_between({-5, -5, 8}, {-5, -5, 8})});
    e.brush.action = Action::Add;

    // Below the ground, and wide brushes reach to both sides.
    e.plane->at = -4;
    e.brush.size = 3;
    e.brush.color = 6;
    stroke(e, {down(3.5f, 3.5f), down(3.5f, 3.5f)});
    CHECK_FALSE(scene_voxels(e).contains({-5, -5, -4, 6}));  // the voxel at 8 was in front
    stroke(e, {down(8.5f, 8.5f)});
    CHECK(scene_voxels(e).contains({0, 0, -5, 6}));
    CHECK(scene_voxels(e).contains({1, 1, -3, 6}));
    e.undo();
    e.undo();

    SUBCASE("across another axis, on a turned object") {
        e.turn_nodes(quarter_turn(0));
        e.turn_nodes(quarter_turn(2));
        e.plane = WorkPlane{0, 3};
        e.brush = {};
        e.brush.tool = Tool::Box;
        e.brush.color = 7;
        const auto from_side = [](float y, float z) { return Ray{{90.0f, y, z}, {-1.0f, 0.0f, 0.0f}}; };
        Placed expected = scene_voxels(e);
        stroke(e, {from_side(30.5f, 40.5f), from_side(28.5f, 41.5f)});
        for (int y = 28; y <= 30; ++y)
            for (int z = 40; z <= 41; ++z) expected.insert({3, y, z, 7});
        CHECK(scene_voxels(e) == expected);
    }
    SUBCASE("cuts off what is above or below") {
        for (const bool turned : {false, true}) {
            Editor cut = Editor(with_model(new_document({6, 6, 6}), 0, solid({6, 6, 6}, 3)));
            if (turned) cut.turn_nodes(quarter_turn(1)), cut.turn_nodes(reflection(2));
            const Box whole = *cut.selected_bounds();
            cut.clear_above_plane();
            CHECK(count(cut.model()) == 216);
            cut.plane = WorkPlane{2, whole.lo.z + 2};
            cut.clear_above_plane();
            CHECK(count(cut.model()) == 36 * 3);
            cut.clear_below_plane();
            CHECK(count(cut.model()) == 36);
            for (const auto& [x, y, z, c] : scene_voxels(cut)) CHECK(z == whole.lo.z + 2);
            CHECK(cut.selected_bounds()->lo.z == whole.lo.z);
            cut.plane->at = 100;
            cut.clear_below_plane();
            CHECK(count(cut.model()) == 0);
        }
    }
    SUBCASE("only inside the walls when the object must keep its size") {
        e.apply(with_model_key(e.document(), e.active_node(), 5));
        e.plane->at = 5;
        CHECK(e.hover(down(8.5f, 8.5f)).boxes == Boxes{box_between({-1, -1, 4}, {1, 1, 6})});
        CHECK(e.hover(down(40.5f, 0.5f)).boxes.empty());
    }
}

TEST_CASE("a linked copy becomes independent") {
    Editor e = slab_editor();
    const int first = e.active_node();
    CHECK_FALSE(are_linked(e.document(), e.selected_nodes()));
    e.duplicate_nodes(true);
    e.duplicate_nodes(true);
    const int third = e.active_node();
    REQUIRE(are_linked(e.document(), e.selected_nodes()));
    const Placed before = scene_voxels(e);
    e.unlink_selected();
    CHECK(scene_voxels(e) == before);
    CHECK_FALSE(are_linked(e.document(), std::array{third}));
    CHECK(are_linked(e.document(), std::array{first}));
    e.edit_model(VoxelModel({16, 16, 16}));
    CHECK(scene_voxels(e).size() == 2 * 48);
    e.undo();
    // All of them at once: each has its own, without one left over.
    e.undo();
    e.set_selected_nodes({root_group(e.document()).children});
    e.unlink_selected();
    CHECK(e.document().models.size() == 3);
    CHECK_FALSE(are_linked(e.document(), root_group(e.document()).children));
    CHECK(scene_voxels(e) == before);
}

TEST_CASE("objects are selected by an area, and selections inverted") {
    Editor e = slab_editor();
    const int a = e.active_node();
    e.duplicate_nodes(false);
    const int b = e.active_node();
    e.duplicate_nodes(false);
    const int c = e.active_node();
    e.group_selected();
    const int group = e.selected_nodes().front();
    Camera camera;
    camera.projection = Projection::Orthographic;
    camera.pitch = 1.55f;
    camera.yaw = 0.0f;
    camera.target = {16.0f, 0.0f, 0.0f};
    camera.distance = 200.0f;
    const CameraFrame view = camera_frame(camera, 1.0f);
    const ScreenArea all{-1.0f, -1.0f, 1.0f, 1.0f};
    const auto around = [&](int node) {
        const Box box = *node_bounds(e.document(), node, 0);
        ScreenArea out{9.0f, 9.0f, -9.0f, -9.0f};
        for (const int x : {box.lo.x, box.hi.x})
            for (const int y : {box.lo.y, box.hi.y})
                for (const int z : {box.lo.z, box.hi.z}) {
                    const ScreenPoint p = project(view, to_float({x, y, z}));
                    out = {std::min(out.x0, p.x - 0.001f), std::min(out.y0, p.y - 0.001f), std::max(out.x1, p.x + 0.001f), std::max(out.y1, p.y + 0.001f)};
                }
        return out;
    };
    const auto selected = [&] { return std::set<int>(e.selected_nodes().begin(), e.selected_nodes().end()); };
    e.select_nodes_in(view, all, Combine::Replace);
    CHECK(selected() == std::set<int>{a, b, group});
    e.select_nodes_in(view, around(b), Combine::Subtract);
    CHECK(selected() == std::set<int>{a, group});
    e.select_nodes_in(view, around(b), Combine::Replace);
    CHECK(selected() == std::set<int>{b});
    e.select_nodes_in(view, around(a), Combine::Add);
    CHECK(selected() == std::set<int>{a, b});
    // Only what lies in it as a whole. Nothing leaves the selection alone.
    ScreenArea part = around(b);
    part.x1 = part.x0 + (part.x1 - part.x0) / 4.0f;
    e.select_nodes_in(view, part, Combine::Replace);
    CHECK(selected() == std::set<int>{a, b});
    e.invert_selected_nodes();
    CHECK(selected() == std::set<int>{group});
    CHECK(e.active_node() == c);
    e.select_node(c, false);
    e.invert_selected_nodes();
    CHECK(selected() == std::set<int>{a, b});

    e.set_active(a);
    e.select(marked_box(e, {2, 2, 0}, {9, 2, 0}), Combine::Replace);
    CHECK(e.selected_count() == 8);
    e.invert_selection();
    CHECK(e.selected_count() == 40);
    e.invert_selection();
    CHECK(e.selected_count() == 8);
    e.clear_selection();
    e.invert_selection();
    CHECK(e.selected_count() == 48);
    e.invert_selection();
    CHECK_FALSE(e.has_selection());
}

TEST_CASE("the view moves around the point it was gripped at") {
    Camera camera;
    camera.target = {4.0f, -7.0f, 11.0f};
    camera.yaw = 0.4f;
    camera.pitch = 0.3f;
    camera.distance = 70.0f;
    const Vec3f point{12.0f, 3.0f, 20.0f};
    const auto place = [&](const Camera& c, Vec3f p) { return project(camera_frame(c, 1.5f), p); };
    const auto stays = [&](const Camera& c) {
        const ScreenPoint a = place(camera, point), b = place(c, point);
        CHECK(b.in_front);
        CHECK(b.x == doctest::Approx(a.x).epsilon(0.001));
        CHECK(b.y == doctest::Approx(a.y).epsilon(0.001));
    };
    for (const Projection p : {Projection::Perspective, Projection::Orthographic, Projection::Isometric}) {
        camera.projection = p;
        stays(turned_to(camera, point, 1.9f, -0.7f));
        stays(turned_to(camera, point, -2.0f, kSteepest));
        stays(zoomed_at(camera, point, 0.5f));
        stays(zoomed_at(camera, point, 3.0f));
        CHECK(zoomed_at(camera, point, 0.5f).distance == doctest::Approx(35.0f));
        CHECK(zoomed_at(camera, point, 1e-6f).distance == 1.0f);
        // Another target for the same picture.
        const Camera focused = focused_on(camera, point);
        const Vec3f forward = camera_frame(camera, 1.0f).forward;
        CHECK(dot(focused.target - point, forward) == doctest::Approx(0.0f).epsilon(0.001));
        for (const Vec3f q : {point, Vec3f{-5.0f, 8.0f, 2.0f}, Vec3f{0.0f, 0.0f, 0.0f}}) {
            CHECK(place(focused, q).x == doctest::Approx(place(camera, q).x).epsilon(0.001));
            CHECK(place(focused, q).y == doctest::Approx(place(camera, q).y).epsilon(0.001));
        }
    }
    CHECK(turned_to(camera, point, 0.0f, 9.0f).pitch == kSteepest);
    camera.projection = Projection::Perspective;
    // What is behind the eye cannot be focused on.
    const CameraFrame f = camera_frame(camera, 1.0f);
    CHECK(focused_on(camera, f.eye - f.forward * 3.0f) == camera);
    // Turning the head, and flying where it looks.
    CHECK(length(camera_frame(turned_to(camera, f.eye, 2.0f, 0.1f), 1.0f).eye - f.eye) < 0.001f);
    CHECK(length(camera_frame(flown(camera, {0.0f, 5.0f, 0.0f}), 1.0f).eye - (f.eye + f.forward * 5.0f)) < 0.001f);
    CHECK(length(flown(camera, {0.0f, 0.0f, 2.0f}).target - (camera.target + Vec3f{0.0f, 0.0f, 2.0f})) < 0.001f);
    camera.projection = Projection::Orthographic;
    CHECK(flown(camera, {0.0f, 5.0f, 0.0f}).target.z == doctest::Approx(camera.target.z));
    // From straight above, X runs to the right and Y up.
    camera.projection = Projection::Perspective;
    const CameraFrame top = camera_frame(turned_to(camera, point, -kSteepest, kSteepest), 1.0f);
    CHECK(length(normalize(top.right) - Vec3f{1.0f, 0.0f, 0.0f}) < 0.001f);
    CHECK(length(normalize(top.up) - Vec3f{0.0f, 1.0f, 0.0f}) < 0.001f);
}

TEST_CASE("the cursor shows every mirror image") {
    Editor e = empty_editor();
    e.brush.size = 2;
    e.brush.mirror = {true, true, false};
    const Boxes boxes = e.hover(down(3.5f, 4.5f)).boxes;
    REQUIRE(boxes.size() == 4);
    stroke(e, {down(3.5f, 4.5f)});
    const Placed voxels = scene_voxels(e);
    for (const auto& [x, y, z, c] : voxels) CHECK(std::any_of(boxes.begin(), boxes.end(), [&](const Box& b) { return touches(b, box_between({x, y, z}, {x, y, z})); }));
    CHECK(voxels.size() == 16);
}

TEST_CASE("a group stands for its members when selecting") {
    Editor e = slab_editor();
    const int first = e.active_node();
    e.duplicate_nodes(false);
    const int second = e.active_node();
    e.select_node(first, true);
    e.group_selected();
    const int group = e.selected_nodes().front();
    e.select_node(first, false);
    e.select_node(second, true);
    e.select_node(group, true);
    CHECK(e.selected_nodes() == std::vector<int>{group});
    e.select_node(second, true);
    CHECK(e.selected_nodes() == std::vector<int>{second});
}
