// Runs the real app offscreen from a script of input events. One command per line:
//   size W H [PIXELS PER UNIT] | open PATH | drop PATH... | dialog PATH | renderers FOLDER (that came with the app) | own_renderers FOLDER | downloads SCRIPT (instead of the real one) | python SCRIPT (instead of the downloaded one) | move X Y | down B | up B | drag B X0 Y0 X1 Y1 | wheel Y [X (sideways)]
//   press LABEL | row LABEL (its name in a list) | set LABEL = VALUE (sliders and number fields; labels as in the code, "Height##image")
//   key NAME | chord NAME+NAME | hold NAME | release NAME | type TEXT | frames N | shot PATH | time_drag B X0 Y0 X1 Y1 | finish_export | make_folder PATH | remove PATH
//   copy PATH PATH | exists PATH | missing PATH | same PATH PATH | different PATH PATH | click X Y | click_in LABEL X Y | menu_in LABEL X Y (right click) | panel NAME (its tab) | move_panel NAME X Y | fingers Y X (on a trackpad) | pinch SCALE | remember_view (for "expect moved": no, turned, aside, closer, away) | sign KEY TEXT (on the user's keyboard) | break_gpu (the next command fails, and all textures are damaged) | wait SECONDS | quit | setting NAME TEXT (for the next restart) | restart (with the saved layout, as after a crash) | save_layout PATH | layout PATH (restart with that one)
//   expect WHAT VALUE, where WHAT is
//     voxels|size|bounds|name|tags|alone of the current object, selected (voxels), nodes (selected objects), models|instances|shown (instances)|frames of the scene
//     undo|mode|tool (its kind)|holding (its name)|color|swatch|stamp|solid|frame|view|title|samples|exporting|error|resting (nothing left to draw)|drawing (the last frame drew the view)
// X and Y are window units, or percentages of the view ("50% 40%") or of the widget.
// "@/" at the start of a path is the folder of the script.
// "Command" in chords is Cmd on Apple systems and Ctrl elsewhere.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <numeric>
#include <span>
#include <sstream>
#include <thread>
#include <utility>

#include "app/app.hpp"
#include "app/ui_names.hpp"
#include "core/errors.hpp"
#include "core/paths.hpp"
#include "core/tags.hpp"
#include "core/vox_io.hpp"
#include "platform/program.hpp"
#include "platform/video.hpp"
#include "render/image_io.hpp"

namespace {

using namespace vxl;

const std::map<std::string, platform::Key>& key_names() {
    static const std::map<std::string, platform::Key> names{
#define X(name) {#name, platform::Key::k##name},
        VOXELER_KEYS(X)
#undef X
    };
    return names;
}

class ScriptedHost final : public platform::Host {
public:
    std::optional<std::filesystem::path> choose_open(const platform::FileType&) override { return std::exchange(next_path, std::nullopt); }
    std::optional<std::filesystem::path> choose_save(const platform::FileType&, const std::string&) override { return std::exchange(next_path, std::nullopt); }
    std::optional<std::filesystem::path> choose_folder() override { return std::exchange(next_path, std::nullopt); }
    void set_title(const std::string& t) override { title = t; }
    void set_clipboard(const std::string& text) override { clipboard_text = text; }
    std::string clipboard() override { return clipboard_text; }
    void set_cursor(platform::Cursor) override {}
    void open_page(const std::string& address) override { page = address; }
    std::string sign_on(platform::Key key) override {
        const auto it = signs.find(key);
        return it == signs.end() ? "" : it->second;
    }
    std::string load_setting(const std::string& name) override { return settings[name]; }
    void save_setting(const std::string& name, const std::string& text) override { settings[name] = text; }
    std::filesystem::path own_folder() override { return "own"; }
    std::vector<std::filesystem::path> renderer_folders() override { return {own_renderers, bundled_renderers}; }
    std::filesystem::path assistant_server() override {
        if (!std::filesystem::is_regular_file("voxeler_mcp")) throw FileError("the server for assistants is missing");
        return "voxeler_mcp";
    }
    std::unique_ptr<platform::Program> start(const std::vector<std::string>& arguments, const std::filesystem::path& folder) override {
        std::vector<std::string> real = arguments;
        // Scripts must not depend on the network.
        if (real.size() > 1 && real[1].ends_with("fetch_renderers.sh") && fetch_script) real[1] = to_utf8(*fetch_script);
        return platform::start_program(real, folder, {});
    }
    std::unique_ptr<platform::Video> start_video(const std::filesystem::path& path, const platform::VideoFormat& format) override { return platform::create_video(path, format); }

    std::optional<std::filesystem::path> next_path, fetch_script;
    std::filesystem::path own_renderers = "renderers", bundled_renderers = "bundled";
    std::string title, clipboard_text, page;
    std::map<std::string, std::string> settings;
    std::map<platform::Key, std::string> signs;
};

// Fails when told to, as after a command that took the graphics chip too long.
class FragileDevice final : public gpu::Device {
public:
    void break_now() {
        broken_ = true;
        for (const std::weak_ptr<gpu::Texture>& known : textures_)
            if (const gpu::TexturePtr texture = known.lock()) real_->upload_all(texture, std::vector(gpu::texture_bytes(texture->desc()), std::byte{0x3f}));
    }

    int passes() const { return passes_; }

    gpu::TexturePtr create_texture(const gpu::TextureDesc& desc) override {
        gpu::TexturePtr texture = real_->create_texture(desc);
        textures_.push_back(texture);
        return texture;
    }
    gpu::PipelinePtr create_fullscreen_pipeline(const gpu::PipelineDesc& desc) override { return real_->create_fullscreen_pipeline(desc); }
    gpu::PipelinePtr create_ui_pipeline(const gpu::PipelineDesc& desc) override { return real_->create_ui_pipeline(desc); }
    void upload(const gpu::TexturePtr& texture, std::span<const gpu::TexelBlock> blocks) override { working().upload(texture, blocks); }
    void draw_fullscreen(std::span<const gpu::TexturePtr> targets, const gpu::Pipeline& pipeline, std::span<const gpu::TexturePtr> inputs,
                         std::span<const std::byte> uniforms, std::optional<gpu::Rows> rows) override {
        working().draw_fullscreen(targets, pipeline, inputs, uniforms, rows);
        ++passes_;
    }
    void draw_ui(const gpu::TexturePtr& target, const gpu::Pipeline& pipeline, const gpu::UiDraw& draw) override { working().draw_ui(target, pipeline, draw); }
    // Always the same, since the window says how long images will take, and scripts compare pictures of it.
    gpu::WorkTime submit() override {
        real_->submit();
        return work_time_;
    }
    std::vector<std::byte> read_back(const gpu::TexturePtr& texture) override { return working().read_back(texture); }
    gpu::TexturePtr acquire_backbuffer(Vec3i window_pixels) override { return real_->acquire_backbuffer(window_pixels); }
    gpu::Format backbuffer_format() const override { return real_->backbuffer_format(); }
    void present() override { real_->present(); }

private:
    gpu::Device& working() {
        if (std::exchange(broken_, false)) {
            ++failures_;
            throw GpuError("the graphics chip gave up");
        }
        return *real_;
    }

    std::unique_ptr<gpu::Device> real_ = gpu::create_offscreen_device();
    std::vector<std::weak_ptr<gpu::Texture>> textures_;
    gpu::WorkTime work_time_ = std::make_shared<const std::atomic<double>>(0.001);
    bool broken_ = false;
    int passes_ = 0;
};

class Replay {
public:
    Replay() {
        resize(1280, 800, 1.0f);
        start();
    }

    void run(const std::string& line) {
        std::istringstream in(line);
        std::string command;
        if (!(in >> command) || command[0] == '#') return;
        if (command == "size") {
            const int w = read<int>(in), h = read<int>(in);
            float scale = 1.0f;
            resize(w, h, in >> scale ? scale : 1.0f);
        } else if (command == "open") {
            app_->open(read<std::string>(in));
        } else if (command == "drop") {
            for (std::string path; in >> path;) app_->handle(platform::FileDrop{path});
        } else if (command == "dialog") {
            host_.next_path = read<std::string>(in);
        } else if (command == "renderers") {
            host_.bundled_renderers = read<std::string>(in);
        } else if (command == "own_renderers") {
            host_.own_renderers = read<std::string>(in);
        } else if (command == "downloads") {
            host_.fetch_script = read<std::string>(in);
        } else if (command == "python") {
            std::filesystem::copy_file(read<std::string>(in), host_.own_renderers / "python/bin/python3", std::filesystem::copy_options::overwrite_existing);
        } else if (command == "setting") {
            const std::string name = read<std::string>(in);
            host_.settings[name] = rest_of(in);
        } else if (command == "break_gpu") {
            device_.break_now();
        } else if (command == "quit") {
            app_->handle(platform::QuitRequest{});
        } else if (command == "wait") {
            draw_after(read<double>(in));
        } else if (command == "restart") {
            draw_after(10.0);
            start();
        } else if (command == "save_layout") {
            draw_after(10.0);
            write_file(read<std::string>(in), std::as_bytes(std::span(host_.settings["layout"])));
        } else if (command == "layout") {
            const std::vector<std::byte> bytes = read_file(read<std::string>(in));
            host_.settings["layout"].assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            start();
        } else if (command == "move") {
            const ImVec2 at = read_point(in, view());
            app_->handle(pointer_at(at));
        } else if (command == "down" || command == "up") {
            app_->handle(platform::PointerButton{read<int>(in), command == "down"});
        } else if (command == "drag") {
            drag(in);
            return;
        } else if (command == "time_drag") {
            const auto start = std::chrono::steady_clock::now();
            const int before = frames_;
            drag(in);
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            std::printf("     %.2f ms per frame over %d frames\n", ms / (frames_ - before), frames_ - before);
            return;
        } else if (command == "make_folder") {
            std::filesystem::create_directories(read<std::string>(in));
            return;
        } else if (command == "remove") {
            std::filesystem::remove_all(read<std::string>(in));
            return;
        } else if (command == "copy") {
            const std::string from = read<std::string>(in);
            std::filesystem::copy_file(from, read<std::string>(in));
            return;
        } else if (command == "exists") {
            const std::string path = read<std::string>(in);
            if (!std::filesystem::exists(path) || std::filesystem::file_size(path) == 0) throw std::runtime_error("missing or empty " + path);
            return;
        } else if (command == "missing") {
            const std::string path = read<std::string>(in);
            if (std::filesystem::exists(path)) throw std::runtime_error("still there: " + path);
            return;
        } else if (command == "warn") {
            app_->warn(rest_of(in));
            return draw();
        } else if (command == "same" || command == "different") {
            const std::string a = read<std::string>(in), b = read<std::string>(in);
            if ((read_file(a) == read_file(b)) != (command == "same")) throw std::runtime_error(a + " and " + b + " are not " + command);
            return;
        } else if (command == "click") {
            const ImVec2 at = read_point(in, view());
            click(at.x, at.y);
        } else if (command == "click_in" || command == "menu_in") {
            const std::string label = read<std::string>(in);
            const ImVec2 at = read_point(in, box_of(label));
            click(at.x, at.y, command == "click_in" ? 0 : 1);
        } else if (command == "press") {
            const ImVec2 at = center_of(rest_of(in));
            click(at.x, at.y);
        } else if (command == "row") {
            const WidgetBox box = box_of(rest_of(in));
            click(box.low.x + 40.0f, middle(box).y);
        } else if (command == "panel") {
            const ImVec2 at = tab_of(read<std::string>(in));
            click(at.x, at.y);
        } else if (command == "move_panel") {
            const ImVec2 from = tab_of(read<std::string>(in));
            drag(0, from, read_point(in, view()));
            return;
        } else if (command == "set") {
            const std::string text = rest_of(in);
            const size_t split = text.rfind(" = ");
            if (split == std::string::npos) throw std::runtime_error("use: set LABEL = VALUE");
            set_value(center_of(text.substr(0, split)), text.substr(split + 3));
        } else if (command == "wheel" || command == "fingers") {
            const float y = read<float>(in);
            float x = 0.0f;
            app_->handle(platform::Wheel{in >> x ? x : 0.0f, y, command == "fingers" ? platform::Wheel::Source::Fingers : platform::Wheel::Source::Unknown});
        } else if (command == "remember_view") {
            before_ = camera_frame(app_->camera(), 1.0f);
        } else if (command == "pinch") {
            app_->handle(platform::Pinch{read<float>(in)});
        } else if (command == "sign") {
            const platform::Key key = key_named(read<std::string>(in));
            host_.signs[key] = read<std::string>(in);
            app_->handle(platform::FocusChange{true});
        } else if (command == "key" || command == "chord") {
            chord(read<std::string>(in));
            return;
        } else if (command == "finish_export") {
            const auto start = std::chrono::steady_clock::now();
            while (app_->exporting() || app_->preparing_game() || app_->downloading()) {
                if (std::chrono::steady_clock::now() - start > std::chrono::minutes(5)) throw std::runtime_error("the export takes too long");
                draw();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        } else if (command == "hold" || command == "release") {
            app_->handle(platform::KeyChange{key_named(read<std::string>(in)), command == "hold"});
        } else if (command == "type") {
            type(rest_of(in));
        } else if (command == "frames") {
            for (int i = read<int>(in); i > 1; --i) draw();
        } else if (command == "shot") {
            draw();
            std::vector<std::byte> pixels = device_.read_back(target_);
            for (size_t i = 0; i < pixels.size(); i += 4) std::swap(pixels[i], pixels[i + 2]);
            write_file(read<std::string>(in), png_bytes(target_->desc().size.x, target_->desc().size.y, pixels));
            return;
        } else if (command == "expect") {
            const std::string what = read<std::string>(in);
            const std::string wanted = rest_of(in);
            const std::string got = value_of(what);
            if (got != wanted) throw std::runtime_error("expected " + what + " " + wanted + ", got " + got + (app_->error().empty() ? "" : "\n     " + app_->error()));
            return;
        } else {
            throw std::runtime_error("unknown command " + command);
        }
        draw();
    }

private:
    template <typename T>
    static T read(std::istringstream& in) {
        T value{};
        if (!(in >> value)) throw std::runtime_error("missing argument");
        return value;
    }

    static std::string rest_of(std::istringstream& in) {
        std::string text;
        std::getline(in >> std::ws, text);
        return text;
    }

    WidgetBox view() const {
        const ImVec2 origin = app_->view_origin(), size = app_->view_size();
        return {origin, {origin.x + size.x, origin.y + size.y}};
    }
    // Two numbers in window units, or two percentages of the area.
    // Widgets are found in the units of the interface, which differ from the window's when its size is changed.
    platform::PointerMove pointer_at(ImVec2 at) const {
        const float size = info_.width / ImGui::GetIO().DisplaySize.x;
        return {at.x * size, at.y * size};
    }
    static ImVec2 read_point(std::istringstream& in, const WidgetBox& area) {
        const auto along = [&](float low, float high) {
            const std::string text = read<std::string>(in);
            const float value = std::stof(text);
            return text.back() == '%' ? low + (high - low) * value / 100.0f : value;
        };
        const float x = along(area.low.x, area.high.x);
        return {x, along(area.low.y, area.high.y)};
    }

    void click(float x, float y, int button = 0) {
        for (const platform::Event& e : {platform::Event{pointer_at({x, y})}, platform::Event{platform::PointerButton{button, true}}, platform::Event{platform::PointerButton{button, false}}}) {
            app_->handle(e);
            draw();
        }
    }
    void type(const std::string& text) {
        for (const char c : text) app_->handle(platform::TextInput{static_cast<uint32_t>(static_cast<unsigned char>(c))});
        draw();
    }
    WidgetBox box_of(const std::string& label) {
        forget_widgets();
        draw();
        const auto box = find_widget(label);
        const ImVec2 size = ImGui::GetIO().DisplaySize;
        if (!box || middle(*box).x > size.x || middle(*box).y > size.y) throw std::runtime_error("nothing on screen is called " + label);
        return *box;
    }
    static ImVec2 middle(const WidgetBox& box) { return {(box.low.x + box.high.x) * 0.5f, (box.low.y + box.high.y) * 0.5f}; }
    ImVec2 center_of(const std::string& label) { return middle(box_of(label)); }
    static ImVec2 tab_of(const std::string& panel) {
        const auto tab = find_panel_tab(panel);
        if (!tab) throw std::runtime_error("no docked panel is called " + panel);
        return middle(*tab);
    }
    void set_value(ImVec2 at, const std::string& value) {
        app_->handle(platform::KeyChange{key_named("Command"), true});
        click(at.x, at.y);
        app_->handle(platform::KeyChange{key_named("Command"), false});
        draw();
        chord("Command+A");
        type(value);
        chord("Enter");
    }

    void start() {
        app_.emplace(device_, host_);
        track_widgets(true);
        // Docked panels take a few frames to appear.
        for (int i = 0; i < 3; ++i) draw();
    }
    void draw_after(double seconds) {
        platform::FrameInfo later = info_;
        later.seconds = seconds;
        app_->frame(target_, later);
        device_.submit();
    }

    void resize(int w, int h, float scale) {
        info_ = {static_cast<float>(w), static_cast<float>(h), scale, 1.0 / 60.0};
        const auto pixels = [&](int units) { return static_cast<int>(static_cast<float>(units) * scale); };
        target_ = device_.create_texture({{pixels(w), pixels(h), 1}, device_.backbuffer_format(), false, true});
    }
    void draw() {
        const int before = device_.passes();
        wants_more_ = app_->frame(target_, info_);
        drew_view_ = device_.passes() > before;
        ++frames_;
        device_.submit();
    }

    void drag(std::istringstream& in) {
        const int button = read<int>(in);
        const ImVec2 from = read_point(in, view()), to = read_point(in, view());
        drag(button, from, to);
    }
    void drag(int button, ImVec2 from, ImVec2 to) {
        const auto step = [&](const platform::Event& e) {
            app_->handle(e);
            draw();
        };
        step(pointer_at(from));
        step(platform::PointerButton{button, true});
        for (int i = 1; i <= 8; ++i) {
            const float t = static_cast<float>(i) / 8.0f;
            step(pointer_at({from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t}));
        }
        step(platform::PointerButton{button, false});
        draw();
    }

    static platform::Key key_named(const std::string& name) {
#ifdef __APPLE__
        constexpr const char* kCommand = "LeftSuper";
#else
        constexpr const char* kCommand = "LeftCtrl";
#endif
        const auto it = key_names().find(name == "Command" ? kCommand : name);
        if (it == key_names().end()) throw std::runtime_error("unknown key " + name);
        return it->second;
    }

    void chord(const std::string& text) {
        std::vector<platform::Key> keys;
        std::istringstream parts(text);
        for (std::string part; std::getline(parts, part, '+');) {
            keys.push_back(key_named(part));
        }
        for (const platform::Key k : keys) app_->handle(platform::KeyChange{k, true});
        draw();
        for (const platform::Key k : keys) app_->handle(platform::KeyChange{k, false});
        draw();
    }

    std::string value_of(const std::string& what) const {
        const Editor& e = app_->editor();
        if (what == "voxels") {
            int n = 0;
            if (e.active_node() >= 0) for_each_voxel(e.model(), [&](Vec3i, uint8_t) { ++n; });
            return std::to_string(n);
        }
        if (what == "models") return std::to_string(e.document().models.size());
        if (what == "instances") return std::to_string(flatten(e.document(), e.frame()).size());
        if (what == "selected") return std::to_string(e.selected_count());
        if (what == "nodes") return std::to_string(e.selected_nodes().size());
        if (what == "undo") return e.can_undo() ? "yes" : "no";
        if (what == "tool") return e.brush.tool == Tool::Object ? "object" : (is_brush(e.brush.tool) ? "brush" : "selector");
        if (what == "clipboard") return host_.clipboard_text;
        if (what == "page") return host_.page;
        if (what == "holding") {
            constexpr std::array kNames{"voxel", "box", "line", "face", "region", "stamp", "area", "linked", "same_color", "move", "pick", "object"};
            return kNames.at(static_cast<size_t>(e.brush.tool));
        }
        if (what == "moved") {
            const CameraFrame now = camera_frame(app_->camera(), 1.0f);
            if (length(now.forward - before_.forward) > 1e-3f) return "turned";
            const Vec3f by = now.eye - before_.eye;
            const float ahead = dot(by, now.forward);
            if (length(by) < 1e-3f) return "no";
            if (std::abs(ahead) < 0.05f * length(by)) return "aside";
            return ahead > 0.0f ? "closer" : "away";
        }
        if (what == "mode") return e.mode == Mode::Sculpt ? "sculpt" : "render";
        if (what == "title") return host_.title;
        const auto text = [](Vec3i v) { return std::to_string(v.x) + " " + std::to_string(v.y) + " " + std::to_string(v.z); };
        if (what == "color") return std::to_string(e.brush.color);
        if (what == "size") return text(e.size());
        if (what == "view") return text({static_cast<int>(app_->view_origin().x), static_cast<int>(app_->view_origin().y), 0}) + "  " + text({static_cast<int>(app_->view_size().x), static_cast<int>(app_->view_size().y), 0});
        if (what == "bounds") return e.selected_bounds() ? text(e.selected_bounds()->lo) + " " + text(e.selected_bounds()->hi) : "none";
        if (what == "error") return app_->error().empty() ? "no" : "yes";
        if (what == "stamp") return std::to_string(std::accumulate(e.brush.flat.cells.begin(), e.brush.flat.cells.end(), 0));
        if (what == "solid") return e.brush.solid ? text(e.brush.solid->size()) : "none";
        if (what == "frames") return std::to_string(last_frame(e.document()) + 1);
        if (what == "frame") return std::to_string(e.frame());
        if (what == "name") return node_name(e.document(), e.selected_nodes().front());
        if (what == "tags") {
            std::string all;
            for (const std::string& tag : tags_of(e.document(), e.selected_nodes().front())) all += (all.empty() ? "" : " ") + tag;
            return all.empty() ? "none" : all;
        }
        if (what == "shown") {
            const std::vector<Instance> all = flatten(e.document(), e.frame());
            return std::to_string(std::count_if(all.begin(), all.end(), [](const Instance& i) { return i.visible; }));
        }
        if (what == "alone") return e.alone() ? "yes" : "no";
        if (what == "resting") return wants_more_ ? "no" : "yes";
        if (what == "drawing") return drew_view_ ? "yes" : "no";
        if (what == "exporting") return app_->exporting() ? "yes" : "no";
        if (what == "swatch") {
            const Rgba c = e.document().palette[e.brush.color];
            return std::to_string(c.r) + " " + std::to_string(c.g) + " " + std::to_string(c.b);
        }
        if (what == "samples") return std::to_string(app_->render_samples());
        throw std::runtime_error("unknown value " + what);
    }

    ScriptedHost host_;
    FragileDevice device_;
    std::optional<App> app_;
    gpu::TexturePtr target_;
    platform::FrameInfo info_;
    CameraFrame before_{};
    int frames_ = 0;
    bool wants_more_ = false, drew_view_ = false;
};

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: voxeler_replay <script>...\n");
        return 2;
    }
    int failures = 0;
    for (int i = 1; i < argc; ++i) {
        std::ifstream script(argv[i]);
        std::string line;
        int number = 0;
        try {
            if (!script) throw std::runtime_error("cannot open the script");
            Replay replay;
            while (std::getline(script, line)) {
                ++number;
                if (const size_t at = line.find(" @/"); at != std::string::npos) line.replace(at + 1, 1, to_utf8(std::filesystem::path(argv[i]).parent_path()));
                replay.run(line);
            }
            std::printf("ok   %s\n", argv[i]);
        } catch (const std::exception& e) {
            std::printf("FAIL %s:%d: %s\n     %s\n", argv[i], number, e.what(), line.c_str());
            ++failures;
        }
    }
    return failures == 0 ? 0 : 1;
}
