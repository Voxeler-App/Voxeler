#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

#include "app.hpp"
#include "core/edit_ops.hpp"
#include "core/errors.hpp"
#include "core/export.hpp"
#include "core/material.hpp"
#include "core/paths.hpp"
#include "core/sky_file.hpp"
#include "core/vox_io.hpp"
#include "core/voxelize.hpp"
#include "format/vxlr_io.hpp"
#include "render/image_io.hpp"
#include "save_target.hpp"

namespace vxl {
namespace {

constexpr uintmax_t kMaxTextFile = 1u << 20;

std::string read_text(const std::filesystem::path& path) {
    const std::vector<std::byte> bytes = read_file(path);
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

std::string read_small_text(const std::filesystem::path& path) {
    std::string text = read_text(path);
    if (text.size() > kMaxTextFile) throw ImportError(to_utf8(path.filename()) + " is too large");
    return text;
}

Document checked_scene(const std::filesystem::path& path) {
    Document doc = read_scene(read_file(path));
    // Unreadable values fail here, not on every frame later.
    render_settings_from(doc.render_objects);
    for (const Dict& d : *doc.materials) material_from(d);
    for (const CameraSlot& c : doc.cameras) camera_from(c.attributes);
    frame_rate(doc);
    return doc;
}

std::vector<Quad> visible_faces(const Editor& editor) { return scene_mesh(editor.document(), editor.frame()); }

}  // namespace

Document App::fresh_document() {
    Document d = new_document({32, 32, 32});
    d.render_objects = with_render_settings({}, usual_settings());
    return d;
}

void App::new_scene() {
    confirm_discard([this] {
        page_.stop_export();
        editor_.load(fresh_document());
        path_.clear();
        frame_view();
    });
}

void App::open(const std::filesystem::path& path) {
    guarded([&] {
        show_scene(path);
        path_ = path;
        remember_file(path);
        frame_view();
    });
}

void App::show_scene(const std::filesystem::path& path) {
    Document doc = with_sky_found(checked_scene(path), path);
    page_.stop_export();
    editor_.load(std::move(doc));
    const RenderSettings s = editor_.render_settings();
    if (s.sky == SkyKind::Image && !s.sky_image.empty() && !sky_file(s)) report("The scene is open, but its sky image is missing: " + s.sky_image + "\nYou can choose it again on the Render page, under Sky.");
}

void App::load_backup(const std::filesystem::path& original) {
    show_scene(backup_.file());
    editor_.mark_unsaved();
    backup_.keep();
    path_ = original;
    frame_view();
}

void App::remember_file(const std::filesystem::path& path) {
    constexpr size_t kMostRecent = 10;
    const std::filesystem::path full = std::filesystem::absolute(path);
    std::erase(recent_, full);
    recent_.insert(recent_.begin(), full);
    if (recent_.size() > kMostRecent) recent_.resize(kMostRecent);
    keep_recent_files();
}

void App::keep_recent_files() {
    std::string names;
    for (const std::filesystem::path& p : recent_) names += to_utf8(p) + "\n";
    host_.save_setting("recent_files", names);
}

void App::open_recent(const std::filesystem::path& path) {
    if (std::filesystem::exists(path)) return confirm_discard([this, path] { open(path); });
    std::erase(recent_, path);
    keep_recent_files();
    throw FileError(to_utf8(path) + " is no longer there");
}

void App::open_dialog() {
    guarded([&] {
        if (const auto path = host_.choose_open(kSceneFile)) confirm_discard([this, path] { open(*path); });
    });
}

void App::write_document(const std::filesystem::path& path) {
    if (!is_save_file(path)) throw InvalidArgument("Scenes are saved as .vxlr files, not as " + to_utf8(path.filename()) + ". File > Export > VOX writes one for other programs.");
    write_file(path, write_vxlr(with_sky_beside(editor_.document(), path)));
    editor_.mark_saved();
    path_ = path;
    remember_file(path);
}

bool App::save() {
    // What was imported only gives the scene its name.
    if (!is_save_file(path_)) return save_as();
    guarded([&] { write_document(path_); });
    return !editor_.modified();
}

bool App::save_as() {
    guarded([&] {
        if (const auto path = choose_target(host_, path_, kSceneFile, "untitled")) write_document(*path);
    });
    return !editor_.modified();
}

void App::load_dialog(const platform::FileType& type) {
    if (const auto path = host_.choose_open(type)) load_file(*path);
}

void App::take_dropped() {
    while (!dropped_.empty() && !due_dialog()) {
        const std::filesystem::path path = std::move(dropped_.front());
        dropped_.pop_front();
        guarded([&] { load_file(path); });
    }
}

void App::load_file(const std::filesystem::path& path) {
    const std::string e = extension_of(path);
    if (e == ".vxlr" || e == ".vox") confirm_discard([this, path] { open(path); });
    else if (e == ".hdr") page_.use_sky_image(path);
    else if (e == ".qb") import_voxels(read_qubicle(read_file(path)), path);
    else if (e == ".png" || e == ".xyz" || e == ".ply" || e == ".obj") {
        if (e == ".obj") {
            importing_mesh_ = read_obj(read_text(path));
            mesh_size_ = usual_mesh_size(importing_mesh_);
        }
        importing_ = path;
    }
    else if (e == ".gpl" || e == ".pal" || e == ".hex") apply_palette(palette_from_text(editor_.document().palette, read_small_text(path)));
    else if (e == ".vxscript") {
        script_.use(editor_, to_utf8(path.stem()), read_small_text(path));
        set_mode(Mode::Sculpt);
        choose_action(Action::Script);
    }
    else throw ImportError("Voxeler cannot open " + (e.empty() ? "files without an extension" : e + " files"));
}

void App::add_document(const Document& doc, const std::filesystem::path& path) {
    editor_.add_scene(doc, to_utf8(path.stem()));
    set_mode(Mode::Sculpt);
    choose_tool(Tool::Object);
    frame_view();
}

void App::import_voxels(std::span<const ColoredVoxel> voxels, const std::filesystem::path& path) { add_document(document_from_voxels(voxels), path); }

void App::import_points(const std::filesystem::path& path) {
    if (extension_of(path) == ".ply") import_voxels(read_ply(read_file(path), cloud_size_, cloud_y_up_), path);
    else import_voxels(read_xyz(read_text(path), cloud_size_, cloud_y_up_), path);
}

void App::import_mesh(const std::filesystem::path& path) {
    ColoredMesh mesh = std::move(importing_mesh_);
    if (mesh_y_up_) mesh = with_z_up(std::move(mesh));
    std::map<std::string, std::optional<std::filesystem::path>> known;
    std::set<std::string> missing;
    const auto beside = [&](const std::string& name) {
        const auto [it, added] = known.try_emplace(name);
        if (added) it->second = file_beside(path, name);
        if (!it->second) missing.insert(name);
        return it->second;
    };
    std::set<std::filesystem::path> libraries, found;
    for (const std::string& name : std::vector(mesh.libraries))
        if (const auto file = beside(name); file && libraries.insert(*file).second) mesh = with_library(std::move(mesh), read_small_text(*file));
    for (MeshSurface& s : mesh.surfaces) {
        if (s.picture.empty()) continue;
        const auto file = beside(s.picture);
        const std::string type = file ? extension_of(*file) : "";
        if (type == ".png" || type == ".jpg" || type == ".jpeg") {
            found.insert(*file);
            s.picture = to_utf8(*file);
        } else missing.insert(s.picture);
    }
    std::map<std::string, Image> pictures;
    for (const std::filesystem::path& file : found) pictures[to_utf8(file)] = at_most(read_image(file), kMaxPicturePixels / found.size());
    Document doc = document_from_voxels(voxels_from_mesh(mesh, std::move(pictures), mesh_size_));
    if (mesh_solid_) doc = with_model(doc, 0, filled(*doc.models.front()));
    add_document(doc, path);
    if (missing.empty()) return;
    std::string names;
    size_t listed = 0;
    for (const std::string& name : missing) {
        if (listed++ == 10) {
            names += "\nand " + std::to_string(missing.size() - 10) + " more";
            break;
        }
        names += "\n" + name.substr(0, 100);
    }
    throw ImportError("The mesh was added, but parts of it may have a plain color. These files are not beside it, or not PNG or JPEG:" + names);
}

void App::add_scene_dialog() {
    if (const auto path = host_.choose_open(kSceneFile)) add_document(checked_scene(*path), *path);
}

void App::open_palette(const platform::FileType& type) {
    const auto path = host_.choose_open(type);
    if (!path) return;
    if (extension_of(*path) == ".png") use_picture_palette(read_image(*path));
    else load_file(*path);
}

void App::apply_palette(const Palette& palette) {
    Document doc = editor_.document();
    doc.palette = palette;
    editor_.apply(std::move(doc));
}

// Small pictures list their colors one by one. Larger ones are summed up.
void App::use_picture_palette(const Image& picture) {
    if (picture.pixels.size() > 256) apply_palette(quantize(picture.pixels, editor_.document().palette).palette);
    else apply_palette(palette_from_pixels(editor_.document().palette, picture.pixels));
}

void App::save_palette_image() {
    if (const auto path = choose_target(host_, path_, {"Palette image", "png"}, "palette")) write_image(*path, palette_image(editor_.document().palette));
}

void App::save_palette_text() {
    if (const auto path = choose_target(host_, path_, {"GIMP palette", "gpl"}, "palette")) write_text(*path, gpl_text(editor_.document().palette));
}

void App::confirm_replace(std::span<const std::filesystem::path> files, std::function<void()> action) {
    std::string names;
    for (const std::filesystem::path& file : files)
        if (std::filesystem::exists(file)) names += "\n" + to_utf8(file.filename());
    if (names.empty()) return action();
    question_ = Question{"Replace files", "These are already there:" + names, "Replace", "Cancel", std::move(action)};
}

void App::export_obj(const std::function<std::string(const std::string&)>& text) {
    const auto path = choose_target(host_, path_, {"Wavefront model", "obj"}, "untitled");
    if (!path) return;
    std::filesystem::path material = *path, image = *path;
    material.replace_extension(".mtl");
    // Not "<name>.png", which could be a render the user saved next to it.
    image.replace_filename(from_utf8(to_utf8(path->stem()) + "_palette.png"));
    const std::string model = text(to_utf8(material.filename()));
    confirm_replace(std::array{material, image}, [=, this] {
        write_text(*path, model);
        write_text(material, mtl_text(to_utf8(image.filename())));
        write_image(image, palette_image(editor_.document().palette));
    });
}

void App::export_voxel_obj() {
    export_obj([&](const std::string& material) { return obj_text(visible_faces(editor_), material); });
}

void App::export_smooth_obj() {
    export_obj([&](const std::string& material) { return obj_text(smooth_mesh(brickmap_of_instances(editor_.document(), flatten(editor_.document(), editor_.frame()))), material); });
}

void App::export_vox() {
    if (const auto path = choose_target(host_, path_, {"MagicaVoxel scene", "vox"}, "untitled")) write_file(*path, write_vox(with_sky_beside(editor_.document(), *path)));
}

void App::export_ply() {
    if (const auto path = choose_target(host_, path_, {"PLY model", "ply"}, "untitled")) write_text(*path, ply_text(visible_faces(editor_), editor_.document().palette));
}

void App::export_gltf() {
    if (const auto path = choose_target(host_, path_, {"glTF model", "glb"}, "untitled")) write_file(*path, glb_bytes(visible_faces(editor_), editor_.document().palette, *editor_.document().materials));
}

void App::export_game(GameWindow::Save format) {
    if (format == GameWindow::Save::None) return;
    const auto path = format == GameWindow::Save::Glb ? choose_target(host_, path_, {"glTF model", "glb"}, "untitled") : choose_target(host_, path_, {"Wavefront model", "obj"}, "untitled");
    if (!path) return;
    const GameTextures& t = games_.textures();
    const bool glows = !t.glow.pixels.empty();
    if (format == GameWindow::Save::Glb) {
        const auto png = [](const Image& image) { return png_bytes(image.width, image.height, std::as_bytes(std::span(image.pixels))); };
        return write_file(*path, game_glb(games_.model(), {png(t.color), png(t.surface), glows ? png(t.glow) : std::vector<std::byte>{}}, t.glow_strength, games_.voxel_size()));
    }
    const auto beside = [&](const char* ending) {
        std::filesystem::path other = *path;
        other.replace_filename(from_utf8(to_utf8(path->stem()) + ending));
        return other;
    };
    const std::filesystem::path material = beside(".mtl"), color = beside("_color.png"), glow = beside("_glow.png");
    std::vector<std::filesystem::path> others{material, color};
    if (glows) others.push_back(glow);
    confirm_replace(others, [=, this] {
        const GameTextures& textures = games_.textures();
        const ObjFiles files = game_obj(games_.model(), to_utf8(material.filename()), to_utf8(color.filename()), glows ? to_utf8(glow.filename()) : "", games_.voxel_size());
        write_text(*path, files.model);
        write_text(material, files.material);
        write_image(color, textures.color);
        if (glows) write_image(glow, textures.glow);
    });
}

void App::export_slices() {
    if (editor_.active_node() < 0) throw InvalidArgument("there is no model to export");
    if (const auto path = choose_target(host_, path_, {"PNG image", "png"}, "slices")) write_image(*path, slice_strip(editor_.model(), editor_.document().palette));
}

// Scripts

}  // namespace vxl
