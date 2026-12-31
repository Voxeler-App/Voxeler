#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

#include "app.hpp"
#include "core/edit_ops.hpp"
#include "core/export.hpp"
#include "core/material.hpp"
#include "core/paths.hpp"
#include "core/vox_io.hpp"
#include "core/voxelize.hpp"
#include "render/image_io.hpp"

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

void write_image(const std::filesystem::path& path, const Image& image) { write_file(path, png_bytes(image.width, image.height, std::as_bytes(std::span(image.pixels)))); }

Document read_scene(const std::filesystem::path& path) {
    Document doc = read_vox(read_file(path));
    // Unreadable values fail here, not on every frame later.
    render_settings_from(doc.render_objects);
    for (const Dict& d : *doc.materials) material_from(d);
    for (const CameraSlot& c : doc.cameras) camera_from(c.attributes);
    return doc;
}

std::filesystem::path numbered(size_t i) {
    std::array<char, 16> name{};
    std::snprintf(name.data(), name.size(), "%04zu.png", i);
    return name.data();
}

std::vector<Quad> visible_faces(const Editor& editor) { return scene_mesh(editor.document(), editor.frame()); }

// Fits the voxels of every frame, so nothing jumps or gets cut off.
Camera framed_animation(const Camera& camera, const Document& doc) {
    std::optional<Box> all;
    for (int f = 0; f <= last_frame(doc); ++f)
        for (const Instance& i : flatten(doc, f)) {
            const VoxelModel& model = *doc.models[static_cast<size_t>(i.model)];
            const auto content = content_bounds(model);
            if (!i.visible || !content) continue;
            all = joined(all, world_box(i, model.size(), *content));
        }
    if (!all) throw InvalidArgument("there is nothing visible to export");
    return framed(camera, to_float(all->lo), to_float(all->hi));
}

}  // namespace

Document App::fresh_document() {
    Document d = new_document({32, 32, 32});
    d.render_objects = with_render_settings({}, {});
    return d;
}

void App::use_sky_image(const std::filesystem::path& path) {
    if (exporting_) throw InvalidArgument("The sky image cannot be changed while images are being made.");
    renderer_.set_sky_image(read_hdr(path));
    sky_path_ = path;
    Document doc = editor_.document();
    RenderSettings settings = render_settings_from(doc.render_objects);
    settings.sky = SkyKind::Image;
    doc.render_objects = with_render_settings(doc.render_objects, settings);
    editor_.apply(std::move(doc));
}

void App::new_scene() {
    confirm_discard([this] {
        stop_export();
        editor_.load(fresh_document());
        path_.clear();
        frame_view();
    });
}

void App::open(const std::filesystem::path& path) {
    guarded([&] {
        Document doc = read_scene(path);
        stop_export();
        editor_.load(std::move(doc));
        path_ = path;
        remember_file(path);
        frame_view();
    });
}

void App::load_backup(const std::filesystem::path& original) {
    editor_.load(read_scene(backup_.file()));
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
        if (const auto path = host_.choose_open({"Voxel model", "vox"})) confirm_discard([this, path] { open(*path); });
    });
}

void App::write_document(const std::filesystem::path& path) {
    write_file(path, write_vox(editor_.document()));
    editor_.mark_saved();
    path_ = path;
    remember_file(path);
}

bool App::save() {
    if (path_.empty()) return save_as();
    guarded([&] { write_document(path_); });
    return !editor_.modified();
}

bool App::save_as() {
    guarded([&] {
        if (const auto path = choose_target({"Voxel model", "vox"}, "untitled")) write_document(*path);
    });
    return !editor_.modified();
}

std::optional<std::filesystem::path> App::choose_target(const platform::FileType& type, const std::string& fallback_stem, const std::string& suffix) {
    return host_.choose_save(type, (path_.empty() ? fallback_stem : to_utf8(path_.stem())) + suffix + "." + type.extension);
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
    if (e == ".vox") confirm_discard([this, path] { open(path); });
    else if (e == ".hdr") use_sky_image(path);
    else if (e == ".qb") import_voxels(read_qubicle(read_file(path)), path);
    else if (e == ".png" || e == ".xyz" || e == ".ply" || e == ".obj") {
        if (e == ".obj") mesh_size_ = usual_mesh_size(read_text(path));
        importing_ = path;
    }
    else if (e == ".gpl" || e == ".pal" || e == ".hex") apply_palette(palette_from_text(editor_.document().palette, read_small_text(path)));
    else if (e == ".vxscript") {
        use_script(to_utf8(path.stem()), read_small_text(path));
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
    if (extension_of(path) == ".ply") import_voxels(read_ply(read_file(path), cloud_size_), path);
    else import_voxels(read_xyz(read_text(path), cloud_size_), path);
}

void App::import_mesh(const std::filesystem::path& path) {
    ColoredMesh mesh = read_obj(read_text(path), mesh_y_up_);
    std::set<std::string> missing;
    // Files it names are only taken from its own folder.
    const auto beside = [&](const std::string& name) {
        std::string plain = name;
        std::replace(plain.begin(), plain.end(), '\\', '/');
        const std::filesystem::path relative = from_utf8(plain).lexically_normal();
        const bool inside = relative.is_relative() && !relative.empty() && *relative.begin() != "..";
        std::filesystem::path file = path.parent_path() / (inside ? relative : relative.filename());
        if (std::filesystem::is_regular_file(file)) return std::optional(std::move(file));
        missing.insert(name);
        return std::optional<std::filesystem::path>{};
    };
    for (const std::string& name : std::vector(mesh.libraries))
        if (const auto file = beside(name)) mesh = with_library(std::move(mesh), read_text(*file));
    std::map<std::string, Image> pictures;
    for (const MeshSurface& s : mesh.surfaces) {
        if (s.picture.empty() || pictures.contains(s.picture)) continue;
        const auto file = beside(s.picture);
        const std::string type = file ? extension_of(*file) : "";
        if (type == ".png" || type == ".jpg" || type == ".jpeg") pictures[s.picture] = read_image(*file);
        else missing.insert(s.picture);
    }
    Document doc = document_from_voxels(voxels_from_mesh(mesh, pictures, mesh_size_));
    if (mesh_solid_) doc = with_model(doc, 0, filled(*doc.models.front()));
    add_document(doc, path);
    if (missing.empty()) return;
    std::string names;
    for (const std::string& name : missing) names += "\n" + name;
    throw ImportError("The mesh was added, but parts of it may have a plain color. These files are not beside it, or not PNG or JPEG:" + names);
}

void App::add_vox_dialog() {
    if (const auto path = host_.choose_open({"Voxel model", "vox"})) add_document(read_scene(*path), *path);
}

// The first model of a file, in the closest colors of the current palette.
void App::open_pattern(const std::filesystem::path& path) {
    const Document other = read_vox(read_file(path));
    std::array<uint8_t, 256> map{};
    const std::array<bool, 256> used = used_colors(other);
    for (size_t i = 1; i < 256; ++i)
        if (used[i]) map[i] = nearest_color(editor_.document().palette, other.palette[i]);
    editor_.brush.pattern = std::make_shared<VoxelModel>(fitted(remapped(*other.models.front(), map)));
    editor_.brush.stamp_kind = StampKind::Solid;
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
    if (const auto path = choose_target({"Palette image", "png"}, "palette")) write_image(*path, palette_image(editor_.document().palette));
}

void App::save_palette_text() {
    if (const auto path = choose_target({"GIMP palette", "gpl"}, "palette")) write_text(*path, gpl_text(editor_.document().palette));
}

void App::confirm_replace(std::span<const std::filesystem::path> files, std::function<void()> action) {
    std::string names;
    for (const std::filesystem::path& file : files)
        if (std::filesystem::exists(file)) names += "\n" + to_utf8(file.filename());
    if (names.empty()) return action();
    question_ = Question{"Replace files", "These are already there:" + names, "Replace", "Cancel", std::move(action)};
}

void App::export_obj(const std::function<std::string(const std::string&)>& text) {
    const auto path = choose_target({"Wavefront model", "obj"}, "untitled");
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

void App::export_ply() {
    if (const auto path = choose_target({"PLY model", "ply"}, "untitled")) write_text(*path, ply_text(visible_faces(editor_), editor_.document().palette));
}

void App::export_gltf() {
    if (const auto path = choose_target({"glTF model", "glb"}, "untitled")) write_file(*path, glb_bytes(visible_faces(editor_), editor_.document().palette, *editor_.document().materials));
}

void App::export_game(GameWindow::Save format) {
    if (format == GameWindow::Save::None) return;
    const auto path = format == GameWindow::Save::Glb ? choose_target({"glTF model", "glb"}, "untitled") : choose_target({"Wavefront model", "obj"}, "untitled");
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
        const GameTextures& t = games_.textures();
        const ObjFiles files = game_obj(games_.model(), to_utf8(material.filename()), to_utf8(color.filename()), glows ? to_utf8(glow.filename()) : "", games_.voxel_size());
        write_text(*path, files.model);
        write_text(material, files.material);
        write_image(color, t.color);
        if (glows) write_image(glow, t.glow);
    });
}

void App::export_slices() {
    if (editor_.active_node() < 0) throw InvalidArgument("there is no model to export");
    if (const auto path = choose_target({"PNG image", "png"}, "slices")) write_image(*path, slice_strip(editor_.model(), editor_.document().palette));
}

// Scripts

void App::use_script(const std::string& name, const std::string& source) {
    script_name_ = name;
    script_source_ = source;
    compile_current_script();
}

void App::compile_current_script() {
    try {
        auto script = std::make_shared<Script>(compile_script(script_source_));
        std::vector<float> values;
        for (const ScriptArgument& a : script->arguments) {
            values.push_back(a.value);
            if (!editor_.brush.script) continue;
            const auto& old = editor_.brush.script->arguments;
            for (size_t i = 0; i < old.size(); ++i)
                if (old[i].name == a.name && old[i].low == a.low && old[i].high == a.high && old[i].value == a.value) values.back() = editor_.brush.script_values[i];
        }
        editor_.brush.script = std::move(script);
        editor_.brush.script_values = std::move(values);
        script_error_.clear();
    } catch (const ScriptError& e) {
        script_error_ = e.what();
    }
}

void App::save_script() {
    if (const auto path = host_.choose_save({"Voxeler script", "vxscript"}, script_name_ + ".vxscript")) {
        write_text(*path, script_source_);
        script_name_ = to_utf8(path->stem());
    }
}

// Rendering to files

void App::start_export(ImageExport job) {
    if (job.shots.size() > 1 && job.columns == 0 && !job.video) {
        job.path.replace_extension();
        if (std::filesystem::exists(job.path)) throw FileError(to_utf8(job.path.filename()) + " already exists here. Choose another name for the image folder.");
        std::filesystem::create_directory(job.path);
    }
    if (job.columns > 0) {
        const int rows = (static_cast<int>(job.shots.size()) + job.columns - 1) / job.columns;
        if (job.width * job.columns > 16384 || job.height * rows > 16384) throw InvalidArgument("the sheet would be larger than 16384 pixels");
        job.sheet = {job.width * job.columns, job.height * rows, {}};
        job.sheet.pixels.resize(static_cast<size_t>(job.sheet.width) * static_cast<size_t>(job.sheet.height));
    }
    playing_ = false;
    made_.reset();
    job.engine = engine_;
    job.doc = editor_.document();
    job.settings = render_settings_from(job.doc.render_objects);
    if (job.transparent) job.settings.backdrop = Backdrop::Transparent;
    job.denoise = denoise_;
    exporting_ = std::move(job);
    // So that what is wrong with the scene stops the export.
    if (!scene_ready_) shown_scene_.reset();
}

void App::stop_export() {
    if (!exporting_) return;
    offline_.reset();
    exporting_.reset();
    scene_revision_ = -1;
}

void App::finish_shot() {
    ImageExport& job = *exporting_;
    if (job.path.empty()) {
        Picture picture = std::move(job.picture);
        stop_export();
        made_ = std::move(picture);
        return;
    }
    const auto target = device_.create_texture({{job.width, job.height, 1}, gpu::Format::RGBA8, false, true});
    renderer_.draw_picture(target, job.picture, job.settings, job.denoise, Transparency::Keep);
    const std::vector<std::byte> pixels = device_.read_back(target);
    if (job.video) {
        job.video->add(pixels);
    } else if (job.columns > 0) {
        const size_t row_bytes = static_cast<size_t>(job.width) * sizeof(Rgba), place = job.done;
        const size_t left = place % static_cast<size_t>(job.columns) * static_cast<size_t>(job.width), top = place / static_cast<size_t>(job.columns) * static_cast<size_t>(job.height);
        const std::span<std::byte> sheet = std::as_writable_bytes(std::span(job.sheet.pixels));
        for (size_t y = 0; y < static_cast<size_t>(job.height); ++y)
            std::copy_n(pixels.begin() + static_cast<std::ptrdiff_t>(y * row_bytes), row_bytes, sheet.begin() + static_cast<std::ptrdiff_t>(((top + y) * static_cast<size_t>(job.sheet.width) + left) * sizeof(Rgba)));
    } else {
        write_file(job.shots.size() == 1 ? job.path : job.path / numbered(job.done), png_bytes(job.width, job.height, pixels));
    }
    if (++job.done < job.shots.size()) return;
    if (job.video) job.video->finish();
    if (job.columns > 0) write_image(job.path, job.sheet);
    stop_export();
}

const App::RendererFiles& App::files_of(const OfflineEngine& engine) {
    if (const auto known = renderer_files_.find(&engine); known != renderer_files_.end()) return known->second;
    RendererFiles files;
    const RendererPart *python = renderer_part(kPythonPart), *part = renderer_part(engine.part);
    if (python && part) {
        const std::vector<std::filesystem::path> folders = host_.renderer_folders();
        const auto complete = std::find_if(folders.begin(), folders.end(), [&](const auto& folder) { return has_part(folder, *python) && has_part(folder, *part); });
        if (complete != folders.end()) files.folder = *complete;
        for (const RendererPart* p : {python, part})
            if (!has_part(folders.front(), *p)) files.missing.push_back(*p);
    }
    return renderer_files_.emplace(&engine, std::move(files)).first->second;
}

void App::start_download(const OfflineEngine& engine) { download_.emplace(host_, engine.name, host_.renderer_folders().front(), files_of(engine).missing); }

void App::stop_download() {
    download_.reset();
    renderer_files_.clear();
}

void App::update_download() {
    if (!download_) return;
    try {
        if (download_->update()) stop_download();
    } catch (const std::exception&) {
        stop_download();
        throw;
    }
}

void App::remove_renderer(const OfflineEngine& engine) {
    renderer_files_.clear();
    const std::filesystem::path folder = host_.renderer_folders().front();
    std::filesystem::remove_all(folder / engine.part);
    const auto engines = offline_engines();
    if (std::none_of(engines.begin(), engines.end(), [&](const OfflineEngine& e) { return std::filesystem::exists(folder / e.part); })) std::filesystem::remove_all(folder / kPythonPart);
}

void App::render_offline() { start_export({{}, image_width_, image_height_, max_samples_, {{picture_camera(), editor_.frame()}}}); }

void App::export_image() {
    const auto path = choose_target({"PNG image", "png"}, "render");
    if (!path) return;
    if (made_) {
        // What is on screen, with the film as it is now.
        const Vec3i size = made_->size();
        const auto target = device_.create_texture({size, gpu::Format::RGBA8, false, true});
        renderer_.draw_picture(target, *made_, render_settings_from(editor_.document().render_objects), denoise_, Transparency::Keep);
        write_file(*path, png_bytes(size.x, size.y, device_.read_back(target)));
        return;
    }
    start_export({*path, image_width_, image_height_, max_samples_, {{picture_camera(), editor_.frame()}}});
}

void App::export_turntable() {
    const bool transparent = render_settings_from(editor_.document().render_objects).backdrop == Backdrop::Transparent;
    if (turntable_video_ && transparent) throw InvalidArgument("A video cannot be transparent. Choose another backdrop, or save the turntable as images.");
    if (turntable_video_ && (image_width_ % 2 || image_height_ % 2)) throw InvalidArgument("A video needs an even width and height.");
    const auto path = choose_target(turntable_video_ ? platform::FileType{"MP4 video", "mp4"} : platform::FileType{"Image folder", "png"}, "scene", "_turntable");
    if (!path) return;
    std::vector<Shot> shots(static_cast<size_t>(turntable_images_), {picture_camera(), editor_.frame()});
    for (size_t i = 0; i < shots.size(); ++i) shots[i].camera.yaw += kTurn * static_cast<float>(i) / static_cast<float>(shots.size());
    ImageExport job{*path, image_width_, image_height_, max_samples_, std::move(shots)};
    if (turntable_video_) job.video = host_.start_video(*path, {image_width_, image_height_, kVideoRate});
    start_export(std::move(job));
}

void App::export_animation() {
    const auto path = choose_target({"Image folder", "png"}, "scene", "_frames");
    if (!path) return;
    std::vector<Shot> shots;
    for (int f = 0; f <= last_frame(editor_.document()); ++f) shots.push_back({picture_camera(), f});
    start_export({*path, image_width_, image_height_, max_samples_, std::move(shots)});
}

// One row per direction, one column per animation frame.
void App::export_sprites() {
    const auto path = choose_target({"Sprite sheet", "png"}, "scene", "_sprites");
    if (!path) return;
    Camera view = framed_animation(picture_camera(), editor_.document());
    if (view.projection == Projection::Isometric) {
        view.pitch = std::asin(1.0f / std::sqrt(3.0f));
        view.yaw = (std::floor(view.yaw / (kTurn / 4.0f)) + 0.5f) * kTurn / 4.0f;
    }
    view.projection = Projection::Orthographic;
    const int frames = last_frame(editor_.document()) + 1;
    std::vector<Shot> shots;
    for (int d = 0; d < sprite_directions_; ++d)
        for (int f = 0; f < frames; ++f) {
            shots.push_back({view, f});
            shots.back().camera.yaw += kTurn * static_cast<float>(d) / static_cast<float>(sprite_directions_);
        }
    start_export({*path, sprite_size_, sprite_size_, max_samples_, std::move(shots), frames, true});
}

}  // namespace vxl
