#include "tools.hpp"

#include <algorithm>
#include <array>
#include <numbers>
#include <set>

#include "core/paths.hpp"
#include "core/render_settings.hpp"
#include "core/tags.hpp"
#include "core/vox_io.hpp"
#include "exports.hpp"
#include "materials.hpp"
#include "picture_export.hpp"
#include "platform/video.hpp"
#include "scene_facts.hpp"
#include "scene_file.hpp"
#include "schema.hpp"
#include "turntable.hpp"

namespace vxl::mcp {
namespace {

constexpr int64_t kMaxCellsChanged = int64_t{1} << 26;  // in one call
constexpr size_t kMaxSteps = 256, kMaxSingles = 8192, kMaxObjects = 1024, kObjectsAtOnce = 100;
constexpr int kLastKey = 9999, kMaxScriptFrames = 240;
constexpr size_t kMaxKeys = 512;
constexpr size_t kLongestName = 200, kLongestPath = 4096, kLongestScript = 16384;

// Reading arguments

Vec3i cell_in(const Json& v) { return {v.list()[0].whole(), v.list()[1].whole(), v.list()[2].whole()}; }
float number_in(const Json& arguments, std::string_view name) { return static_cast<float>(arguments.at(name).number()); }

OpenScene& scene_in(Workshop& workshop, const Json& arguments) {
    OpenScene& scene = workshop.scene(arguments.at("scene").text());
    if (const Json* frame = arguments.find("frame")) {
        const Json* new_key = arguments.find("new_key");
        const int last = new_key && new_key->flag() ? kLastKey : last_frame(scene.editor.document());
        if (frame->whole() > last) throw InvalidArgument("the scene has no frame " + std::to_string(frame->whole()) + ". Its last one is " + std::to_string(last));
        scene.editor.set_frame(frame->whole());
    }
    return scene;
}

template <typename T, size_t N>
T chosen(const std::array<std::pair<const char*, T>, N>& choices, const Json& name) {
    return std::find_if(choices.begin(), choices.end(), [&](const auto& c) { return name.text() == c.first; })->second;
}
template <typename T, size_t N>
std::vector<std::string> names_of(const std::array<std::pair<const char*, T>, N>& choices) {
    std::vector<std::string> out;
    for (const auto& c : choices) out.push_back(c.first);
    return out;
}

int node_in(const Document& doc, const Json& v) {
    const int node = v.whole();
    if (node == kRootNode || !parents_of(doc).contains(node)) throw InvalidArgument("the scene has no object " + std::to_string(node));
    return node;
}

Instance object_in(const Document& doc, int frame, const Json& v) {
    const int node = node_in(doc, v);
    for (const Instance& i : flatten(doc, frame))
        if (i.node == node) return i;
    throw InvalidArgument(std::to_string(node) + " is a group. Name one of the objects in it");
}

// Those of a list, none of them twice, also not as part of a group.
std::vector<int> nodes_in(const Document& doc, const Json& v) {
    const Parents parents = parents_of(doc);
    std::vector<int> out;
    std::set<int> named;
    for (const Json& item : v.list()) {
        const int node = item.whole();
        if (node == kRootNode || !parents.contains(node)) throw InvalidArgument("the scene has no object " + std::to_string(node));
        if (!named.insert(node).second) throw InvalidArgument(std::to_string(node) + " is named twice");
        out.push_back(node);
    }
    for (const int node : out)
        for (auto up = parents.find(node); up != parents.end(); up = parents.find(up->second))
            if (named.contains(up->second)) throw InvalidArgument(std::to_string(node) + " is in group " + std::to_string(up->second) + ", which already stands for it");
    return out;
}

// Answers

Json state_of(const OpenScene& scene) {
    const Editor& e = scene.editor;
    return Json::Members{{"unsaved", e.modified()}, {"can_undo", e.can_undo()}, {"can_redo", e.can_redo()}, {"file", scene.file ? Json(to_utf8(scene.file->place)) : Json()}};
}

Answer opened(Workshop& workshop, const std::string& name) {
    const Document& doc = workshop.scene(name).editor.document();
    return {Json::Members{{"scene", name}, {"objects_and_groups", nodes_in_order(doc).size()}, {"last_frame", last_frame(doc)}}};
}

Answer changed(const OpenScene& scene, const std::vector<int>& nodes) {
    const size_t told = std::min(nodes.size(), kObjectsAtOnce);
    Json facts = Json::Members{{"objects", node_facts(scene.editor.document(), scene.editor.frame(), std::span(nodes).first(told))}};
    if (told < nodes.size()) facts.set("not_listed", nodes.size() - told);
    if (const int last = last_frame(scene.editor.document()); last > 0) facts.set("last_frame", last);
    return {std::move(facts)};
}

// Files and scenes

Answer new_scene(Workshop& workshop, const Json&) {
    Document doc = new_document({1, 1, 1});
    doc = remove_nodes(doc, root_group(doc).children);
    doc.render_objects = with_render_settings({}, usual_settings());
    return opened(workshop, workshop.add(std::move(doc), std::nullopt));
}

Answer open_scene(Workshop& workshop, const Json& a) {
    const std::filesystem::path place = workshop.folders.place_of(a.at("path").text());
    check_readable(place);
    const std::optional<KnownFile> file = is_save_file(place) ? std::optional(known_file(place)) : std::nullopt;
    return opened(workshop, workshop.add(read_scene(place), file));
}

Answer save_scene(Workshop& workshop, const Json& a) {
    OpenScene& scene = scene_in(workshop, a);
    const Json* path = a.find("path");
    if (!path && !scene.file) throw InvalidArgument("the scene has no file yet. Give a path");
    // Also for its own file, whose folder may have been exchanged for a link.
    const std::filesystem::path place = workshop.folders.place_of(path ? path->text() : to_utf8(scene.file->place));
    if (!is_save_file(place)) throw InvalidArgument("scenes are saved as .vxlr files. export_vox writes a .vox file for other programs");
    std::error_code gone;
    const bool own = scene.file && scene.file->place == place, still_there = own && std::filesystem::exists(place, gone);
    if (still_there && *scene.file != known_file(place) && !a.at("overwrite").flag()) throw FileError(to_utf8(place) + " was changed by someone else since. Save under another name, or set \"overwrite\" to replace it");
    check_writable(std::array{place}, a.at("overwrite").flag(), own ? place : std::filesystem::path());
    write_scene(place, scene.editor.document());
    scene.editor.mark_saved();
    scene.file = known_file(place);
    return {Json::Members{{"file", to_utf8(place)}, {"bytes", scene.file->bytes}}};
}

Answer close_scene(Workshop& workshop, const Json& a) {
    const std::string& name = a.at("scene").text();
    if (workshop.scene(name).editor.modified() && !a.at("discard_changes").flag()) throw InvalidArgument("the scene has changes that are not saved. Save it first, or set \"discard_changes\"");
    workshop.close(name);
    return {Json::Members{{"closed", name}}};
}

// Reading

Answer read_objects(Workshop& workshop, const Json& a) {
    OpenScene& scene = scene_in(workshop, a);
    const Document& doc = scene.editor.document();
    const std::vector<int> nodes = nodes_in_order(doc);
    const size_t first = std::min(static_cast<size_t>(a.at("first").whole()), nodes.size()), count = std::min(nodes.size() - first, kObjectsAtOnce);
    Json out = state_of(scene);
    out.set("objects", node_facts(doc, scene.editor.frame(), std::span(nodes).subspan(first, count)));
    out.set("objects_and_groups", nodes.size());
    if (first + count < nodes.size()) out.set("next_first", first + count);
    out.set("frame", scene.editor.frame());
    out.set("last_frame", last_frame(doc));
    out.set("frames_per_second", frame_rate(doc));
    return {std::move(out)};
}

Answer read_palette(Workshop& workshop, const Json& a) { return {palette_facts(scene_in(workshop, a).editor.document())}; }

Answer read_voxels(Workshop& workshop, const Json& a) {
    const Editor& e = scene_in(workshop, a).editor;
    const Json* object = a.find("object");
    return {voxel_facts(e.document(), e.frame(), object ? std::optional(object_in(e.document(), e.frame(), *object).node) : std::nullopt, box_between(cell_in(a.at("from")), cell_in(a.at("to"))))};
}

// Voxels

struct Shape {
    std::string name;
    std::vector<std::string> needs;
    Boxes (*boxes)(const Json& step);  // in the scene
};

Boxes boxes_of_line(const Json& step) {
    const Vec3i from = cell_in(step.at("from")), to = cell_in(step.at("to")), way = to - from;
    if (std::max({std::abs(way.x), std::abs(way.y), std::abs(way.z)}) >= kMaxModelSize) throw InvalidArgument("a line can be " + std::to_string(kMaxModelSize) + " voxels long");
    const Box tip = cube_boxes(step.at("diameter").whole()).front();
    Boxes out;
    for (const Vec3i c : line_cells(from, to)) out.push_back(moved(tip, c));
    return out;
}
Boxes boxes_of_ball(const Json& step) {
    Boxes out = ball_boxes(step.at("diameter").whole());
    for (Box& b : out) b = moved(b, cell_in(step.at("center")));
    return out;
}
Boxes boxes_of_cells(const Json& step) {
    Boxes out;
    for (const Json& cell : step.at("cells").list()) out.push_back(box_between(cell_in(cell), cell_in(cell)));
    return out;
}

const std::array<Shape, 4> kShapes{{
    {"box", {"from", "to"}, [](const Json& step) { return Boxes{box_between(cell_in(step.at("from")), cell_in(step.at("to")))}; }},
    {"ball", {"center", "diameter"}, boxes_of_ball},
    {"line", {"from", "to", "diameter"}, boxes_of_line},
    {"voxels", {"cells"}, boxes_of_cells},
}};

Boxes boxes_of(const Json& step) {
    const auto shape = std::find_if(kShapes.begin(), kShapes.end(), [&](const Shape& s) { return s.name == step.at("shape").text(); });
    const std::string is = "a " + shape->name + " step ";
    for (const std::string& need : shape->needs)
        if (!step.find(need)) throw InvalidArgument(is + "needs \"" + need + "\"");
    for (const char* name : {"from", "to", "center", "diameter", "cells"})
        if (step.find(name) && std::find(shape->needs.begin(), shape->needs.end(), name) == shape->needs.end()) throw InvalidArgument(is + "has no use for \"" + name + "\"");
    return shape->boxes(step);
}

bool places(const Json& step) { return step.at("action").text() == "place"; }

Print print_of(const Json& step, Boxes boxes) {
    const Json* color = step.find("color");
    const bool erases = step.at("action").text() == "erase";
    if (erases == (color != nullptr)) throw InvalidArgument(erases ? "erasing has no use for \"color\"" : "placing and painting need \"color\"");
    return colored(std::move(boxes), erases ? uint8_t{1} : static_cast<uint8_t>(color->whole()));
}

Box in_model(const Instance& i, Vec3i size, const Box& scene) { return box_between(model_cell(i, size, scene.lo), model_cell(i, size, scene.hi - Vec3i{1, 1, 1})); }

VoxelModel with_step(const VoxelModel& model, const Json& step, const Print& print) {
    const std::span<const Print> prints(&print, 1);
    if (places(step)) return paint(add(model, prints), prints);
    return step.at("action").text() == "paint" ? paint(model, prints) : erase(model, prints);
}

// With voxels of its own from this frame on, when the call asks for that.
Document keyed_for_voxels(const Editor& e, const Json& a) {
    const int node = object_in(e.document(), e.frame(), a.at("object")).node;
    return a.at("new_key").flag() ? with_model_key(e.document(), node, e.frame()) : e.document();
}

Answer edit_voxels(Workshop& workshop, const Json& a) {
    OpenScene& scene = scene_in(workshop, a);
    const Document doc = keyed_for_voxels(scene.editor, a);
    const Instance object = object_in(doc, scene.editor.frame(), a.at("object"));
    const VoxelModel& before = model_at(doc, object.model);
    const auto to_model = [&](const Box& box) { return in_model(object, before.size(), box); };

    std::optional<Box> needed;
    for (const Json& step : a.at("steps").list())
        if (places(step))
            for (const Box& box : boxes_of(step)) needed = joined(needed, to_model(box));
    Patch room{{}, before};
    if (needed && joined(before.box(), *needed) != before.box()) {
        if (!can_resize_in_place(doc, object.model)) throw InvalidArgument("the object shows other voxels at other frames, so it cannot grow. Stay inside of it");
        room = with_room(std::move(room), *needed);
        if (const Box now = moved(room.voxels.box(), room.origin); joined(now, *needed) != now) throw InvalidArgument("the object would become too large. A side can have " + std::to_string(kMaxModelSize) + " voxels. Use another object");
    }

    VoxelModel voxels = std::move(room.voxels);
    int64_t cells = 0;
    for (const Json& step : a.at("steps").list()) {
        Boxes boxes = boxes_of(step);
        for (Box& box : boxes) {
            box = overlap(moved(to_model(box), -room.origin), voxels.box());
            if (!is_empty(box)) cells += volume(box.size());
        }
        if (cells > kMaxCellsChanged) throw InvalidArgument("one call can change " + std::to_string(kMaxCellsChanged) + " cells. Use several");
        voxels = with_step(voxels, step, print_of(step, std::move(boxes)));
    }
    workshop.apply(scene, with_resized_model(doc, object.model, std::move(voxels), {}, -room.origin));
    return changed(scene, {object.node});
}

Answer run_script_on(Workshop& workshop, const Json& a) {
    OpenScene& scene = scene_in(workshop, a);
    const int frame = scene.editor.frame();
    const Document doc = keyed_for_voxels(scene.editor, a);
    const Instance object = object_in(doc, frame, a.at("object"));
    const VoxelModel& model = model_at(doc, object.model);
    const Json *from = a.find("from"), *to = a.find("to");
    if (!from != !to) throw InvalidArgument("a part needs both \"from\" and \"to\"");
    std::optional<VoxelModel> marks;
    if (from) {
        const Box part = overlap(in_model(object, model.size(), box_between(cell_in(*from), cell_in(*to))), model.box());
        if (is_empty(part)) throw InvalidArgument("the part is outside of the object");
        if (volume(part.size()) > kMaxCellsChanged) throw InvalidArgument("a part can have " + std::to_string(kMaxCellsChanged) + " cells");
        marks = marked(VoxelModel(model.size()), std::array{colored({part}, 1)});
    }
    BrushSettings brush;
    brush.color = static_cast<uint8_t>(a.at("color").whole());
    brush.script = std::make_shared<Script>(compile_script(a.at("script").text()));
    for (const ScriptArgument& argument : brush.script->arguments) brush.script_values.push_back(argument.value);
    const Json* frames = a.find("frames");
    const int runs = frames ? frames->whole() : 1;
    const auto computed = [&](int at) { return Brushwork(brush, object, model, false, at).scripted(model, marks ? &*marks : nullptr, runs); };
    if (!frames) {
        workshop.apply(scene, with_model(doc, object.model, computed(frame)));
        return changed(scene, {object.node});
    }
    if (a.at("new_key").flag()) throw InvalidArgument("frames makes all keys itself, so leave out new_key");
    if (volume(model.size()) > kMaxCellsChanged / runs) throw InvalidArgument("the object has too many cells for " + std::to_string(runs) + " frames. All together can have " + std::to_string(kMaxCellsChanged));
    std::vector<VoxelModel> voxels;
    for (int i = 0; i < runs; ++i) voxels.push_back(computed(i));
    workshop.apply(scene, with_voxels_over_time(doc, object.node, std::move(voxels)));
    return changed(scene, {object.node});
}

// Objects

Answer add_object(Workshop& workshop, const Json& a) {
    OpenScene& scene = scene_in(workshop, a);
    const Vec3i size = cell_in(a.at("size"));
    const Added r = add_instance(scene.editor.document(), VoxelModel(size), cell_in(a.at("low")) + size / 2, scene.editor.frame());
    workshop.apply(scene, with_name(r.doc, r.node, a.at("name").text()));
    return changed(scene, {r.node});
}

Document with_only_tags(Document doc, std::span<const int> nodes, const Json& tags) {
    for (const int node : nodes)
        for (const std::string& tag : tags_of(doc, node)) doc = without_tag(std::move(doc), std::array{node}, tag);
    std::vector<std::string> names;
    for (const Json& tag : tags.list()) names.push_back(tag.text());
    return with_tags(std::move(doc), nodes, names);
}

// The middle, in half voxels, or one next to it from where voxels stay on the grid.
Vec3i turning_point(const Document& doc, int node, int frame, int axis, int quarters) {
    const Box room = node_bounds(doc, node, frame).value_or(Box{});  // a group can be empty
    Vec3i middle = room.lo + room.hi;
    const int u = (axis + 1) % 3, v = (axis + 2) % 3;
    if (quarters == 2 || (middle[u] - middle[v]) % 2 == 0) return middle;
    // Where an object is placed by, so that four turns end where they began.
    if (std::holds_alternative<ShapeNode>(doc.nodes.at(transform_node(doc, node).child))) return compose(parent_transform(doc, node, frame), key_at(transform_node(doc, node), frame).transform).translation * 2;
    --middle[u];
    return middle;
}

Document turned(const Document& doc, std::span<const int> nodes, int frame, const Json& turn) {
    const int axis = turn.at("axis").text()[0] - 'x', quarters = turn.at("quarters").whole();
    const Rotation quarter = quarter_turn(axis);
    Rotation all;
    for (int i = 0; i < quarters; ++i) all = quarter * all;
    const Json* around = turn.find("around");
    return turned_nodes(doc, nodes, frame, all, around ? cell_in(*around) * 2 + Vec3i{1, 1, 1} : turning_point(doc, nodes.front(), frame, axis, quarters));
}

Answer change_objects(Workshop& workshop, const Json& a) {
    OpenScene& scene = scene_in(workshop, a);
    const int frame = scene.editor.frame();
    Document doc = scene.editor.document();
    const std::vector<int> nodes = nodes_in(doc, a.at("objects"));
    const Json *turn = a.find("turn"), *move = a.find("move"), *name = a.find("name"), *visible = a.find("visible"), *tags = a.find("tags");
    if (!turn && !move && !name && !visible && !tags) throw InvalidArgument("say what to change: move, turn, name, visible or tags");
    const bool new_key = a.at("new_key").flag();
    if (new_key && !turn && !move) throw InvalidArgument("a new key needs a move or a turn. Names, tags and whether objects are visible are the same at all frames");
    if (name && nodes.size() > 1) throw InvalidArgument("only one object at a time can be given a name");
    if (new_key)
        for (const int node : nodes) doc = with_transform_key(doc, node, frame);
    if (turn) doc = turned(doc, nodes, frame, *turn);
    if (move) doc = moved_nodes(doc, nodes, frame, cell_in(*move));
    if (name) doc = with_name(doc, nodes.front(), name->text());
    if (visible)
        for (const int node : nodes) doc = with_visibility(std::move(doc), node, visible->flag());
    if (tags) doc = with_only_tags(std::move(doc), nodes, *tags);
    workshop.apply(scene, std::move(doc));
    return changed(scene, nodes);
}

Answer animate_objects(Workshop& workshop, const Json& a) {
    OpenScene& scene = scene_in(workshop, a);
    const std::vector<int> nodes = nodes_in(scene.editor.document(), a.at("objects"));
    std::set<int> frames;
    for (const Json& key : a.at("keys").list())
        if (const int frame = key.at("frame").whole(); !frames.insert(frame).second) throw InvalidArgument("frame " + std::to_string(frame) + " has two keys");
    Document doc = with_position_keys(scene.editor.document(), nodes, std::vector(frames.begin(), frames.end()));
    for (const Json& key : a.at("keys").list()) {
        const int frame = key.at("frame").whole();
        if (const Json* turn = key.find("turn")) doc = turned(doc, nodes, frame, *turn);
        if (const Json* move = key.find("move")) doc = moved_nodes(doc, nodes, frame, cell_in(*move));
    }
    workshop.apply(scene, std::move(doc));
    return changed(scene, nodes);
}

Answer delete_keys(Workshop& workshop, const Json& a) {
    OpenScene& scene = scene_in(workshop, a);
    const int frame = scene.editor.frame();
    const Document& before = scene.editor.document();
    const std::vector<int> nodes = nodes_in(before, a.at("objects"));
    Document doc = before;
    for (const int node : nodes) {
        doc = without_transform_key(doc, node, frame);
        if (std::holds_alternative<ShapeNode>(doc.nodes.at(transform_node(doc, node).child))) doc = without_model_key(doc, node, frame);
    }
    if (doc.nodes == before.nodes) throw InvalidArgument("none of them has a key at frame " + std::to_string(frame) + " that could go. read_scene lists the keys, and the last one of an object stays");
    workshop.apply(scene, std::move(doc));
    return changed(scene, nodes);
}

Answer set_frame_rate(Workshop& workshop, const Json& a) {
    OpenScene& scene = scene_in(workshop, a);
    workshop.apply(scene, with_frame_rate(scene.editor.document(), a.at("frames_per_second").whole()));
    const Document& doc = scene.editor.document();
    return {Json::Members{{"frames_per_second", frame_rate(doc)}, {"last_frame", last_frame(doc)}}};
}

Answer duplicate_objects(Workshop& workshop, const Json& a) {
    OpenScene& scene = scene_in(workshop, a);
    Document doc = scene.editor.document();
    std::vector<int> copies;
    for (const int node : nodes_in(doc, a.at("objects"))) {
        Added r = (a.at("linked").flag() ? duplicate_linked : duplicate_unique)(doc, node, scene.editor.frame(), cell_in(a.at("move")));
        doc = std::move(r.doc);
        copies.push_back(r.node);
    }
    workshop.apply(scene, std::move(doc));
    return changed(scene, copies);
}

Answer delete_objects(Workshop& workshop, const Json& a) {
    OpenScene& scene = scene_in(workshop, a);
    const Document& doc = scene.editor.document();
    workshop.apply(scene, remove_nodes(doc, nodes_in(doc, a.at("objects"))));
    return {Json::Members{{"objects_and_groups", nodes_in_order(scene.editor.document()).size()}}};
}

Answer group_objects(Workshop& workshop, const Json& a) {
    OpenScene& scene = scene_in(workshop, a);
    const Document& doc = scene.editor.document();
    const Added r = group_nodes(doc, nodes_in(doc, a.at("objects")));
    workshop.apply(scene, with_name(r.doc, r.node, a.at("name").text()));
    return changed(scene, {r.node});
}

// Colors

Answer set_colors(Workshop& workshop, const Json& a) {
    OpenScene& scene = scene_in(workshop, a);
    workshop.apply(scene, with_color_changes(scene.editor.document(), a.at("colors")));
    return {Json::Members{{"changed", a.at("colors").list().size()}}};
}

constexpr std::array<std::pair<const char*, Look>, 4> kLooks{{{"studio", Look::Studio}, {"daylight", Look::Daylight}, {"sunset", Look::Sunset}, {"night", Look::Night}}};

Answer set_look(Workshop& workshop, const Json& a) {
    OpenScene& scene = scene_in(workshop, a);
    Document doc = scene.editor.document();
    doc.render_objects = with_render_settings(doc.render_objects, with_look(render_settings_from(doc.render_objects), chosen(kLooks, a.at("look"))));
    workshop.apply(scene, std::move(doc));
    return {Json::Members{{"look", a.at("look")}}};
}

// Steps

Answer undo(Workshop& workshop, const Json& a) {
    OpenScene& scene = scene_in(workshop, a);
    if (!scene.editor.can_undo()) throw InvalidArgument("there is nothing to undo");
    scene.editor.undo();
    return {state_of(scene)};
}
Answer redo(Workshop& workshop, const Json& a) {
    OpenScene& scene = scene_in(workshop, a);
    if (!scene.editor.can_redo()) throw InvalidArgument("there is nothing to redo");
    scene.editor.redo();
    return {state_of(scene)};
}

// Results

Json written(const ExportedFiles& files, bool overwrite) {
    std::vector<std::filesystem::path> places;
    for (const ExportedFile& f : files) places.push_back(f.place);
    check_writable(places, overwrite);
    Json::List out;
    for (const ExportedFile& f : files) {
        write_file(f.place, f.content);
        out.push_back(Json::Members{{"file", to_utf8(f.place)}, {"bytes", f.content.size()}});
    }
    return out;
}

// Checked before the work as well, so that it is not done for nothing.
std::filesystem::path export_place(const Workshop& workshop, const Json& a) {
    const std::filesystem::path place = workshop.folders.place_of(a.at("path").text());
    check_writable(std::array{place}, a.at("overwrite").flag());
    return place;
}

// The object and nothing else, or the whole scene.
Document exported_part(const Editor& e, const Json& a) {
    const Json* object = a.find("object");
    return object ? only_with(e.document(), node_in(e.document(), *object)) : e.document();
}

Document pictured_part(const Editor& e, const Json& a) {
    if (!a.at("only").flag()) return e.document();
    if (!a.find("object")) throw InvalidArgument("\"only\" needs an \"object\"");
    return exported_part(e, a);
}

// Of all that is visible at frame 0.
Shot shot_in(const Json& a) {
    constexpr float kDegree = std::numbers::pi_v<float> / 180.0f;
    const Json* style = a.find("style");
    return {0, std::nullopt, number_in(a, "yaw") * kDegree, number_in(a, "pitch") * kDegree, number_in(a, "zoom"), a.at("width").whole(), a.at("height").whole(), style && style->text() == "plain" ? 0 : a.at("samples").whole()};
}
Shot shot_in(const Editor& e, const Json& a) {
    Shot out = shot_in(a);
    out.frame = e.frame();
    if (const Json* object = a.find("object")) out.object = node_in(e.document(), *object);
    return out;
}

Answer take_picture(Workshop& workshop, const Json& a) {
    const Editor& e = scene_in(workshop, a).editor;
    const bool show = a.at("show").flag();
    if (!show && !a.find("path")) throw InvalidArgument("without \"show\" it needs a \"path\"");
    const std::optional<std::filesystem::path> place = a.find("path") ? std::optional(export_place(workshop, a)) : std::nullopt;
    if (place && extension_of(*place) != ".png") throw unknown_ending(*place, ".png");
    const Shot shot = shot_in(e, a);
    Photo photo = workshop.photographer.take(pictured_part(e, a), shot);
    Json facts = Json::Members{{"width", shot.width}, {"height", shot.height}};
    if (shot.samples > 0) facts.set("samples", photo.samples);
    if (place) facts.set("files", written({{*place, photo.png}}, a.at("overwrite").flag()));
    return {std::move(facts), show ? std::move(photo.png) : std::vector<std::byte>{}};
}

// So long that an order that fails at once does so in its own answer.
constexpr std::chrono::seconds kFirstLook{1};

// One export at a time. Forgets the last one.
void make_way(Workshop& workshop) {
    if (workshop.background && !workshop.background->wait(std::chrono::seconds(0))) throw InvalidArgument("pictures are being made already. Wait for them with export_progress, or end it with stop_export");
    workshop.background.reset();
}

Answer begun(Workshop& workshop, std::unique_ptr<Background> background) {
    workshop.background = std::move(background);
    workshop.background->wait(kFirstLook);
    return workshop.background->answer();
}

Background& background_in(const Workshop& workshop) {
    if (!workshop.background) throw InvalidArgument("no export was started. Use export_pictures or export_turntable");
    return *workshop.background;
}

std::vector<int> turntable_frames(const Document& doc, int frame, const Json& a) {
    constexpr int kMostPictures = 1000;
    const int wanted = a.at("pictures").whole();
    if (!a.at("animated").flag()) return std::vector<int>(static_cast<size_t>(wanted), frame);
    if (last_frame(doc) == 0) throw InvalidArgument("nothing is animated there");
    const int pictures = in_whole_loops(doc, wanted, platform::kVideoRate);
    if (pictures > kMostPictures) throw InvalidArgument("the animation takes " + std::to_string(pictures) + " pictures, and a turntable can have " + std::to_string(kMostPictures) + ". set_frame_rate can make it play faster");
    std::vector<int> out;
    for (int i = 0; i < pictures; ++i) out.push_back(frame_at(doc, i, platform::kVideoRate));
    return out;
}

Answer export_turntable(Workshop& workshop, const Json& a) {
    const Editor& e = scene_in(workshop, a).editor;
    make_way(workshop);
    Document doc = pictured_part(e, a);
    TurntableOrder order{workshop.folders.place_of(a.at("path").text()), shot_in(e, a), turntable_frames(doc, e.frame(), a), a.at("overwrite").flag()};
    return begun(workshop, start_turntable(workshop.folders, std::move(doc), std::move(order)));
}

Answer export_pictures(Workshop& workshop, const Json& a) {
    make_way(workshop);
    PicturesOrder order{{}, workshop.folders.place_of(a.at("to").text()), std::nullopt, shot_in(a), a.at("overwrite").flag()};
    for (const Json& folder : a.at("from").list()) order.from.push_back(workshop.folders.folder_of(folder.text()));
    if (const Json* look = a.find("look")) order.look = chosen(kLooks, *look);
    return begun(workshop, start_pictures(workshop.folders, std::move(order)));
}

Answer export_progress(Workshop& workshop, const Json& a) {
    const Background& background = background_in(workshop);
    background.wait(std::chrono::seconds(a.at("wait").whole()));
    return background.answer();
}

Answer stop_export(Workshop& workshop, const Json&) {
    Background& background = background_in(workshop);
    background.stop();
    return background.answer();
}

Answer export_vox(Workshop& workshop, const Json& a) {
    const Editor& e = scene_in(workshop, a).editor;
    const std::filesystem::path place = export_place(workshop, a);
    if (extension_of(place) != ".vox") throw unknown_ending(place, ".vox");
    write_vox_scene(place, exported_part(e, a));
    return {Json::Members{{"file", to_utf8(place)}, {"bytes", std::filesystem::file_size(place)}}};
}

Answer export_mesh(Workshop& workshop, const Json& a) {
    const Editor& e = scene_in(workshop, a).editor;
    return {Json::Members{{"files", written(mesh_files(exported_part(e, a), e.frame(), export_place(workshop, a), a.at("rounded").flag()), a.at("overwrite").flag())}}};
}

constexpr std::array<std::pair<const char*, Pivot>, 3> kPivots{{{"feet", Pivot::Feet}, {"center", Pivot::Center}, {"scene", Pivot::Scene}}};

Answer export_game(Workshop& workshop, const Json& a) {
    const Editor& e = scene_in(workshop, a).editor;
    const GameOrder order{{number_in(a, "detail"), a.at("levels").whole(), a.at("pixels_per_voxel").whole(), a.at("separate_objects").flag(), a.at("animated").flag()}, chosen(kPivots, a.at("pivot")), number_in(a, "voxel_size")};
    const GameExport made = game_files(exported_part(e, a), e.frame(), export_place(workshop, a), order);
    return {Json::Members{{"files", written(made.files, a.at("overwrite").flag())}, {"triangles", Json::List(made.triangles.begin(), made.triangles.end())}, {"frames", made.frames}, {"texture", Json::List{made.texture_width, made.texture_height}}}};
}

// What clients read. Every conversation of an assistant carries all of it, so it says only what the names do not.

Json cell_schema(const std::string& about = "") { return list_schema(whole_schema(-kMaxPosition, kMaxPosition), 3, 3, "[x, y, z]" + (about.empty() ? "" : ". " + about)); }
Json size_schema() { return list_schema(whole_schema(1, kMaxModelSize), 3, 3, "Room in cells, [x, y, z]"); }
Json id_schema(const std::string& about = "") { return whole_schema(0, std::numeric_limits<int>::max(), about); }
Json ids_schema() { return list_schema(id_schema(), 1, kMaxObjects, "Ids of objects or groups"); }
Json name_schema(const std::string& about = "") { return text_schema(kLongestName, about); }
Json path_schema(const std::string& about = "") { return text_schema(kLongestPath, about); }
Json overwrite_schema() { return with_default(flag_schema(), false); }
Json color_schema(const std::string& about) { return whole_schema(1, 255, about); }
Json look_schema(const std::string& about) { return choice_schema(names_of(kLooks), about); }
Json part_schema() { return id_schema("Only this object or group, even when hidden"); }

// For a tool that works on an open scene.
Json scene_schema(Json::Members more, std::vector<std::string> required) {
    more.emplace("scene", text_schema(40));
    required.push_back("scene");
    return object_schema(std::move(more), required);
}
// The same, at one frame of its animation.
Json frame_schema(Json::Members more, std::vector<std::string> required) {
    more.emplace("frame", with_default(whole_schema(0, kMaxFrame), 0));
    return scene_schema(std::move(more), std::move(required));
}

// From where a picture is taken, and how. With `more`.
Json::Members view_schema(int width, int height, Json::Members more) {
    more.merge(Json::Members{{"zoom", with_default(number_schema(0.5, 10.0, "1 fits everything, 2 shows the middle twice as large"), 1)},
                             {"yaw", with_default(number_schema(-360.0, 360.0, "Where the camera stands, in degrees: 0 at the end of X, 90 at the end of Y, -90 in front, with X to the right"), -50)},
                             {"pitch", with_default(number_schema(-90.0, 90.0, "0 is level, 90 looks straight down"), 25)},
                             {"width", with_default(whole_schema(64, 2048), width)},
                             {"height", with_default(whole_schema(64, 2048), height)},
                             {"samples", with_default(whole_schema(1, 1024, "Quality when rendered"), 64)},
                             {"overwrite", overwrite_schema()}});
    return more;
}
// What a picture of an open scene shows.
Json::Members subject_schema(Json::Members more) {
    more.merge(Json::Members{{"object", id_schema("Aims at this object or group")}, {"only", with_default(flag_schema("Leaves out all but the object, and shows it even when hidden"), false)}});
    return more;
}
Json style_schema(const char* usual) {
    return with_default(choice_schema({"plain", "rendered"}, "plain is quick, and shows the edges of voxels and a ground with X in red and Y in green. rendered has light, shadows and materials"), usual);
}

Json new_key_schema() { return with_default(flag_schema("First makes a key at this frame, which can be past last_frame. Without it, all frames that share the key change"), false); }
Json turn_schema() {
    return object_schema({{"axis", choice_schema({"x", "y", "z"})}, {"quarters", whole_schema(1, 3, "Counterclockwise when the axis points at you")}, {"around", cell_schema("Voxel to turn around, such as a hinge. Without it, the middle of the first object")}}, {"axis", "quarters"});
}

std::vector<std::string> shape_names() {
    std::vector<std::string> out;
    for (const Shape& s : kShapes) out.push_back(s.name);
    return out;
}

Json step_schema() {
    return object_schema({{"shape", choice_schema(shape_names(), "box needs from, to. ball: center, diameter. line: from, to, diameter. voxels: cells")},
                          {"action", choice_schema({"place", "paint", "erase"}, "place also replaces voxels, paint only colors those that are there")},
                          {"color", color_schema("For place and paint")},
                          {"from", cell_schema()},
                          {"to", cell_schema()},
                          {"center", cell_schema("An even diameter reaches one cell further down than up")},
                          {"diameter", whole_schema(1, kMaxBrushSize)},
                          {"cells", list_schema(cell_schema(), 1, kMaxSingles)}},
                         {"shape", "action"});
}

const std::string kScriptHelp =
    "Computes every cell of an object with one formula, as one undo step. The object keeps its size, so give it enough room first. "
    "The last line gives the palette color of the cell, 0 for empty. Lines before it can name values: \"top = sz / 3 + noise(x / 28, y / 28) * 12\", then \"z < top ? color : old\". "
    "Values: x y z (the cell, counted from the low corner of the object), sx sy sz (its size), color, old (what is there now), frame, pi. "
    "Operators: + - * / % < <= > >= == != && || ! and a ? b : c. # starts a comment. There are no loops. "
    "voxel(x, y, z) reads another cell, noise and fbm give -1 to 1, random 0 to 1, cells the distance to scattered points. Functions: ";

}  // namespace

const std::vector<Tool>& tools() {
    static const std::vector<Tool> all{
        {"new_scene", "New scene", "Opens an empty scene and returns its name, which other tools need. " + std::to_string(kMaxScenes) + " can be open. They are gone when the server stops, unless saved.",
         object_schema({}, {}), false, false, new_scene},
        {"open_scene", "Open scene", "Opens a .vxlr file, or imports a .vox file, and returns the name of the scene, which other tools need.",
         object_schema({{"path", path_schema()}}, {"path"}), false, false, open_scene},
        {"save_scene", "Save scene", "Saves as .vxlr. Without a path, to the file it was opened from or last saved to.",
         scene_schema({{"path", path_schema()}, {"overwrite", overwrite_schema()}}, {}), false, true, save_scene},
        {"close_scene", "Close scene", "Closes a scene. The file stays as it was last saved.",
         scene_schema({{"discard_changes", with_default(flag_schema("Needed when changes are not saved"), false)}}, {}), false, true, close_scene},
        {"read_scene", "Read scene", "Lists objects and groups, up to " + std::to_string(kObjectsAtOnce) + " at a time, with their boxes, voxels, tags and the frames of their keys. size is the room an object has. When its voxels take less, filled_low and filled_size say where they are. Linked objects share their voxels, so editing one changes all.",
         frame_schema({{"first", with_default(whole_schema(0, std::numeric_limits<int>::max(), "How many to skip"), 0)}}, {}), true, false, read_objects},
        {"read_palette", "Read palette", "The 255 colors, starting with color 1, which of them are in use, and the materials that are not matte.",
         scene_schema({}, {}), true, false, read_palette},
        {"read_voxels", "Read voxels", "Shows a box of up to " + std::to_string(kMaxCellsRead) + " cells as text. Each layer has a row for each y, lowest first, and a sign for each x. A dot is empty, colors explains the other signs. Empty layers are left out.",
         frame_schema({{"object", part_schema()}, {"from", cell_schema()}, {"to", cell_schema()}}, {"from", "to"}), true, false, read_voxels},
        {"edit_voxels", "Edit voxels", "Places, paints or erases voxels of one object in steps, as one undo step. Placing outside of the object makes it larger. Positions are those in the scene, also for objects that were moved or turned.",
         frame_schema({{"object", id_schema()}, {"steps", list_schema(step_schema(), 1, kMaxSteps)}, {"new_key", new_key_schema()}}, {"object", "steps"}), false, false, edit_voxels},
        {"run_script", "Run script", kScriptHelp + script_functions() + ".",
         frame_schema({{"object", id_schema()},
                       {"script", lines_schema(kLongestScript)},
                       {"color", with_default(color_schema("What color means in the script"), 1)},
                       {"from", cell_schema("Computes only the part from here, in the scene")},
                       {"to", cell_schema()},
                       {"new_key", new_key_schema()},
                       {"frames", whole_schema(1, kMaxScriptFrames, "Animates: computes it once for each of so many frames, with frame counting from 0, always from the voxels there are now. Replaces all voxels over time. 1 makes it still")}},
                      {"object", "script"}),
         false, false, run_script_on},
        {"add_object", "Add object", "Adds an object without voxels, for edit_voxels or run_script.",
         frame_schema({{"name", name_schema()}, {"low", cell_schema("Its lowest corner")}, {"size", size_schema()}}, {"name", "low", "size"}), false, false, add_object},
        {"change_objects", "Change objects", "Moves, turns, names, hides, shows or tags objects and groups, as one undo step. Turns come before moves.",
         frame_schema({{"objects", ids_schema()},
                       {"move", cell_schema("By how much")},
                       {"turn", turn_schema()},
                       {"new_key", new_key_schema()},
                       {"name", name_schema("For one object")},
                       {"visible", flag_schema("Hidden ones are not in pictures and exports")},
                       {"tags", list_schema(name_schema(), 0, 32, "All they have from now on")}},
                      {"objects"}),
         false, false, change_objects},
        {"animate_objects", "Animate objects", "Moves and turns objects or groups over time. Each key says how they stand from its frame until the next one, counted from where they stand at frame 0. Nothing is filled in between, so a smooth move needs a key for each frame. Replaces all position keys they had, and without keys they stand still. To animate voxels, use run_script with frames.",
         scene_schema({{"objects", ids_schema()},
                       {"keys", list_schema(object_schema({{"frame", whole_schema(1, kLastKey)}, {"move", cell_schema("From frame 0")}, {"turn", turn_schema()}}, {"frame"}), 0, kMaxKeys, "Turns come before moves")}},
                      {"objects", "keys"}),
         false, false, animate_objects},
        {"delete_keys", "Delete keys", "Removes the position and voxel keys that objects have at one frame. The key before lasts longer then.", frame_schema({{"objects", ids_schema()}}, {"objects", "frame"}), false, false, delete_keys},
        {"set_frame_rate", "Set frame rate", "How fast the animation plays, from frame 0 to last_frame and over again.", scene_schema({{"frames_per_second", whole_schema(1, kHighestRate)}}, {"frames_per_second"}), false, false, set_frame_rate},
        {"duplicate_objects", "Duplicate objects", "Copies objects or groups, and returns the copies.",
         frame_schema({{"objects", ids_schema()}, {"move", cell_schema("From the original to its copy")}, {"linked", with_default(flag_schema("Copies share their voxels with the original, so editing one changes all"), false)}}, {"objects", "move"}), false, false, duplicate_objects},
        {"delete_objects", "Delete objects", "Removes objects, or groups with all that is in them.", scene_schema({{"objects", ids_schema()}}, {"objects"}), false, false, delete_objects},
        {"group_objects", "Group objects", "Puts objects or groups into a new group. They must be in the same group, or in none.",
         scene_schema({{"objects", ids_schema()}, {"name", name_schema()}}, {"objects", "name"}), false, false, group_objects},
        {"set_colors", "Set colors", "Changes palette colors and their materials, for all voxels that use them.", scene_schema({{"colors", list_schema(color_change_schema(), 1, 255)}}, {"colors"}), false, false, set_colors},
        {"set_look", "Set look", "Changes the light, ground and background of rendered pictures, which are saved with the scene.",
         scene_schema({{"look", look_schema("studio, which new scenes have, suits nearly everything: soft light and a slate background. daylight has a blue sky, sunset a low warm sun, and night is dark, so that lights stand out")}}, {"look"}), false, false, set_look},
        {"undo", "Undo", "Takes back the last edit.", scene_schema({}, {}), false, false, undo},
        {"redo", "Redo", "Does again what was undone last.", scene_schema({}, {}), false, false, redo},
        {"take_picture", "Take picture", "Shows the scene, from as close as all voxels fit.",
         frame_schema(view_schema(800, 600, subject_schema({{"style", style_schema("plain")}, {"path", path_schema("Also writes it to this .png file")}, {"show", with_default(flag_schema("false only writes the file, which keeps the picture out of the conversation"), true)}})), {}),
         false, true, take_picture},
        {"export_pictures", "Export pictures", "Takes a picture of every .vxlr and .vox file in a folder and the folders in it, without opening them as scenes. With more folders, such as before and after, files with the same path go side by side into one picture, all seen from the same place. Writes .png files, and _all.png with all of them, which export_progress shows at the end. Works in the background like export_turntable.",
         object_schema(view_schema(640, 640, {{"from", list_schema(path_schema(), 1, 4, "Folders, left to right")}, {"to", path_schema("Folder, made when missing")}, {"look", look_schema("Same light and background for all, as in set_look. Without it, each file has its own")}, {"style", style_schema("rendered")}}), {"from", "to"}),
         false, true, export_pictures},
        {"export_turntable", "Export turntable", "Films the scene from all around, once. Works in the background, on the scene as it is now, so other tools can be used meanwhile. Ask export_progress until it is finished. One export at a time, and it ends with the server. Take a picture first to check the view.",
         frame_schema(view_schema(720, 720, subject_schema({{"path", path_schema("A .gif or .mp4 file, or a folder for .png files, made when missing")},
                                                            {"pictures", with_default(whole_schema(2, 1000, "For the whole turn. A video shows " + std::to_string(platform::kVideoRate) + " in a second"), 4 * platform::kVideoRate)},
                                                            {"animated", with_default(flag_schema("Plays the animation meanwhile. Takes as many pictures as make it end where it began"), false)}})),
                      {"path"}),
         false, true, export_turntable},
        {"export_progress", "Export progress", "Says whether export_pictures or export_turntable is working, finished or stopped, and about how many seconds are left.",
         object_schema({{"wait", with_default(whole_schema(0, 30, "Seconds to wait for the end"), 20)}}, {}), true, false, export_progress},
        {"stop_export", "Stop export", "Ends the work in the background. Finished pictures stay, an unfinished video is not written.",
         object_schema({}, {}), false, true, stop_export},
        {"export_vox", "Export VOX", "Writes all frames and hidden objects as a .vox file for MagicaVoxel and other programs. This does not save the scene.",
         scene_schema({{"path", path_schema()}, {"object", part_schema()}, {"overwrite", overwrite_schema()}}, {"path"}), false, true, export_vox},
        {"export_mesh", "Export mesh", "Writes the visible voxels as a mesh of flat sides: .obj (with .mtl and a palette picture beside it), .ply or .glb.",
         frame_schema({{"path", path_schema()}, {"object", part_schema()}, {"rounded", with_default(flag_schema("Only .obj: rounds off the steps between voxels"), false)}, {"overwrite", overwrite_schema()}}, {"path"}), false, true, export_mesh},
        {"export_game", "Export for games", "Writes the visible voxels as a closed mesh with few triangles and textures, with Y up: .glb, or .obj with .mtl and .png files beside it.",
         frame_schema({{"path", path_schema()},
                       {"object", part_schema()},
                       {"detail", with_default(number_schema(0.01, 1.0, "Share of the triangles to keep"), 1)},
                       {"levels", with_default(whole_schema(1, 5, "Of detail, each with half the triangles of the one before"), 1)},
                       {"pixels_per_voxel", with_default(whole_schema(1, 8), 1)},
                       {"separate_objects", with_default(flag_schema("Instead of one mesh"), false)},
                       {"animated", with_default(flag_schema("All frames, only as .glb. With separate_objects, those that only move need one mesh, and not one for each frame"), false)},
                       {"pivot", with_default(choice_schema(names_of(kPivots), "Where the mesh has its origin. feet is the middle of the underside"), "feet")},
                       {"voxel_size", with_default(number_schema(0.001, 100.0, "Meters"), Json(0.1f))},
                       {"overwrite", overwrite_schema()}},
                      {"path"}),
         false, true, export_game}};
    return all;
}

}  // namespace vxl::mcp
