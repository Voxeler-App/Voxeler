#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "app/editor.hpp"
#include "core/vox_io.hpp"

using namespace vxl;

namespace {

int count(const VoxelModel& m) {
    int n = 0;
    for_each_voxel(m, [&](Vec3i, uint8_t) { ++n; });
    return n;
}

Ray down(float x, float y) { return {{x, y, 50.0f}, {0.0f, 0.0f, -1.0f}}; }
Ray along_y(float x, float z) { return {{x, -50.0f, z}, {0.0f, 1.0f, 0.0f}}; }

void stroke(Editor& e, std::initializer_list<Ray> rays) {
    bool first = true;
    for (const Ray& r : rays) {
        if (first) e.begin_stroke(r);
        else e.continue_stroke(r);
        first = false;
    }
    e.end_stroke();
}

Editor empty_editor() { return Editor(new_document({16, 16, 16})); }

Editor slab_editor() {
    Editor e = empty_editor();
    e.brush.color = 5;
    e.brush.tool = Tool::Box;
    stroke(e, {down(2.5f, 2.5f), down(9.5f, 7.5f)});
    return e;
}

}  // namespace

TEST_CASE("pen builds on the floor and does not climb during one stroke") {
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
    e.brush.tool = Tool::Pen;
    e.brush.mirror = {true, false, false};
    stroke(e, {down(7.5f, 5.5f)});
    CHECK(count(e.model()) == 46);
}

TEST_CASE("face extrudes by dragging and digs when erasing") {
    Editor e = slab_editor();
    e.brush.tool = Tool::Face;
    stroke(e, {{{5.5f, -20.0f, 21.0f}, normalize(Vec3f{0.0f, 1.0f, -0.8f})}});
    CHECK(count(e.model()) == 96);
    e.begin_stroke(down(5.5f, 5.5f));
    e.continue_stroke(along_y(5.5f, 5.5f));
    e.end_stroke();
    CHECK(content_bounds(e.model())->hi.z == 5);
    e.brush.action = Action::Erase;
    e.begin_stroke(down(5.5f, 5.5f));
    e.continue_stroke(along_y(5.5f, 3.5f));
    e.end_stroke();
    CHECK(content_bounds(e.model())->hi.z == 2);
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
    e.brush.action = Action::Attach;
    e.begin_stroke(down(4.5f, 4.5f));
    e.cancel_stroke();
    CHECK(count(e.model()) == 0);
}

TEST_CASE("moving a selection over other voxels does not destroy them") {
    Editor e = slab_editor();
    e.brush.tool = Tool::Pen;
    stroke(e, {down(12.5f, 4.5f)});
    e.select(Cells{{9, 4, 0}}, Combine::Replace);
    for (int i = 0; i < 4; ++i) e.nudge({1, 0, 0});
    CHECK(e.model().at({12, 4, 0}) == 5);
    CHECK(e.model().at({13, 4, 0}) == 5);
    CHECK(e.model().at({9, 4, 0}) == 0);
    CHECK(count(e.model()) == 49);
    CHECK(e.selected_cells() == Cells{{13, 4, 0}});

    e.brush.tool = Tool::Move;
    e.begin_stroke(down(13.5f, 4.5f));
    e.continue_stroke(down(12.5f, 4.5f));
    e.continue_stroke(down(12.5f, 9.5f));
    e.end_stroke();
    CHECK(e.selected_cells() == Cells{{12, 9, 0}});
    CHECK(count(e.model()) == 49);

    const VoxelModel before = e.model();
    e.begin_stroke(down(12.5f, 9.5f));
    e.continue_stroke(down(4.5f, 4.5f));
    e.cancel_stroke();
    CHECK(e.model() == before);
    CHECK(e.selected_cells() == Cells{{12, 9, 0}});
}

TEST_CASE("copy, paste, cut, delete and color picking") {
    Editor e = slab_editor();
    e.select(box_cells({2, 2, 0}, {3, 3, 0}), Combine::Replace);
    e.copy();
    e.paste();
    e.nudge({0, 0, 1});
    CHECK(count(e.model()) == 52);
    e.cut();
    CHECK(count(e.model()) == 48);
    CHECK_FALSE(e.has_selection());
    e.brush.color = 1;
    e.brush.tool = Tool::PickColor;
    e.begin_stroke(down(4.5f, 4.5f));
    CHECK(e.brush.color == 5);
}

TEST_CASE("screen area selection respects add and subtract") {
    Editor e = slab_editor();
    Camera c;
    c.target = {8.0f, 8.0f, 0.0f};
    c.pitch = 1.5f;
    const CameraFrame view = camera_frame(c, 1.0f);
    e.select_area(view, {-1.0f, -1.0f, 1.0f, 1.0f}, Combine::Replace);
    CHECK(e.selected_cells().size() == 48);
    e.select(box_cells({2, 2, 0}, {2, 7, 0}), Combine::Subtract);
    CHECK(e.selected_cells().size() == 42);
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

TEST_CASE("stage: move, turn, duplicate, group, delete") {
    Editor e = slab_editor();
    e.mode = Mode::Stage;
    const int node = e.active_node();
    e.select_node(node, false);
    e.duplicate_nodes(true);
    REQUIRE(e.selected_nodes().size() == 1);
    const int copy = e.selected_nodes()[0];
    CHECK(e.document().models.size() == 1);
    e.select_node(node, true);
    e.group_selected();
    const int group = e.selected_nodes()[0];
    CHECK(top_level_node(e.document(), copy) == group);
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
    CHECK(top_level_node(e.document(), copy) == copy);
    e.delete_nodes();
    CHECK(flatten(e.document(), 0).empty());
    CHECK(e.active_node() == -1);
    e.brush.tool = Tool::Pen;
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
