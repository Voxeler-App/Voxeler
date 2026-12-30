// Runs the real app offscreen from a script of input events. One command per line:
//   size W H | open PATH | drop PATH | dialog PATH | move X Y | down B | up B | drag B X0 Y0 X1 Y1 | wheel Y
//   key NAME | chord NAME+NAME | type TEXT | frames N | shot PATH | time_drag B X0 Y0 X1 Y1
//   exists PATH | click X Y
//   expect voxels|models|instances|selected|nodes|undo|mode|title|samples|bounds|size|color|error VALUE
// "Command" in chords is Cmd on Apple systems and Ctrl elsewhere.
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <utility>

#include "app/app.hpp"
#include "core/vox_io.hpp"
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
    void set_title(const std::string& t) override { title = t; }
    void set_clipboard(const std::string& text) override { clipboard_text = text; }
    std::string clipboard() override { return clipboard_text; }

    std::optional<std::filesystem::path> next_path;
    std::string title, clipboard_text;
};

class Replay {
public:
    Replay() : device_(gpu::create_offscreen_device()), app_(*device_, host_) { resize(1280, 800); }

    void run(const std::string& line) {
        std::istringstream in(line);
        std::string command;
        if (!(in >> command) || command[0] == '#') return;
        if (command == "size") {
            const int w = read<int>(in), h = read<int>(in);
            resize(w, h);
        } else if (command == "open") {
            app_.open(read<std::string>(in));
        } else if (command == "drop") {
            app_.handle(platform::FileDrop{read<std::string>(in)});
        } else if (command == "dialog") {
            host_.next_path = read<std::string>(in);
        } else if (command == "move") {
            const float x = read<float>(in), y = read<float>(in);
            app_.handle(platform::PointerMove{x, y});
        } else if (command == "down" || command == "up") {
            app_.handle(platform::PointerButton{read<int>(in), command == "down"});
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
        } else if (command == "exists") {
            const std::string path = read<std::string>(in);
            if (!std::filesystem::exists(path) || std::filesystem::file_size(path) == 0) throw std::runtime_error("missing or empty " + path);
            return;
        } else if (command == "click") {
            const float x = read<float>(in), y = read<float>(in);
            for (const platform::Event& e : {platform::Event{platform::PointerMove{x, y}}, platform::Event{platform::PointerButton{0, true}}, platform::Event{platform::PointerButton{0, false}}}) {
                app_.handle(e);
                draw();
            }
        } else if (command == "wheel") {
            app_.handle(platform::Wheel{0.0f, read<float>(in)});
        } else if (command == "key" || command == "chord") {
            chord(read<std::string>(in));
            return;
        } else if (command == "type") {
            for (const char c : read<std::string>(in)) app_.handle(platform::TextInput{static_cast<uint32_t>(static_cast<unsigned char>(c))});
        } else if (command == "frames") {
            for (int i = read<int>(in); i > 1; --i) draw();
        } else if (command == "shot") {
            draw();
            std::vector<std::byte> pixels = device_->read_back(target_);
            for (size_t i = 0; i < pixels.size(); i += 4) std::swap(pixels[i], pixels[i + 2]);
            write_file(read<std::string>(in), png_bytes(target_->desc().size.x, target_->desc().size.y, pixels));
            return;
        } else if (command == "expect") {
            const std::string what = read<std::string>(in);
            std::string wanted;
            std::getline(in >> std::ws, wanted);
            const std::string got = value_of(what);
            if (got != wanted) throw std::runtime_error("expected " + what + " " + wanted + ", got " + got);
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

    void resize(int w, int h) {
        info_ = {static_cast<float>(w), static_cast<float>(h), 2.0f, 1.0 / 60.0};
        target_ = device_->create_texture({{w * 2, h * 2, 1}, device_->backbuffer_format(), false, true});
    }
    void draw() {
        app_.frame(target_, info_);
        ++frames_;
        device_->submit();
    }

    void drag(std::istringstream& in) {
        const int button = read<int>(in);
        const float x0 = read<float>(in), y0 = read<float>(in), x1 = read<float>(in), y1 = read<float>(in);
        const auto step = [&](const platform::Event& e) {
            app_.handle(e);
            draw();
        };
        step(platform::PointerMove{x0, y0});
        step(platform::PointerButton{button, true});
        for (int i = 1; i <= 8; ++i) {
            const float t = static_cast<float>(i) / 8.0f;
            step(platform::PointerMove{x0 + (x1 - x0) * t, y0 + (y1 - y0) * t});
        }
        step(platform::PointerButton{button, false});
        draw();
    }

    void chord(const std::string& text) {
        std::vector<platform::Key> keys;
        std::istringstream parts(text);
        for (std::string part; std::getline(parts, part, '+');) {
#ifdef __APPLE__
            if (part == "Command") part = "LeftSuper";
#else
            if (part == "Command") part = "LeftCtrl";
#endif
            const auto it = key_names().find(part);
            if (it == key_names().end()) throw std::runtime_error("unknown key " + part);
            keys.push_back(it->second);
        }
        for (const platform::Key k : keys) app_.handle(platform::KeyChange{k, true});
        draw();
        for (const platform::Key k : keys) app_.handle(platform::KeyChange{k, false});
        draw();
    }

    std::string value_of(const std::string& what) const {
        const Editor& e = app_.editor();
        if (what == "voxels") {
            int n = 0;
            if (e.active_node() >= 0) for_each_voxel(e.model(), [&](Vec3i, uint8_t) { ++n; });
            return std::to_string(n);
        }
        if (what == "models") return std::to_string(e.document().models.size());
        if (what == "instances") return std::to_string(flatten(e.document(), e.frame()).size());
        if (what == "selected") return std::to_string(e.selected_cells().size());
        if (what == "nodes") return std::to_string(e.selected_nodes().size());
        if (what == "undo") return e.can_undo() ? "yes" : "no";
        if (what == "mode") return e.mode == Mode::Sculpt ? "sculpt" : (e.mode == Mode::Stage ? "stage" : "render");
        if (what == "title") return host_.title;
        const auto text = [](Vec3i v) { return std::to_string(v.x) + " " + std::to_string(v.y) + " " + std::to_string(v.z); };
        if (what == "color") return std::to_string(e.brush.color);
        if (what == "size") return text(e.model().size());
        if (what == "bounds") return e.selected_bounds() ? text(e.selected_bounds()->lo) + " " + text(e.selected_bounds()->hi) : "none";
        if (what == "error") return app_.error().empty() ? "no" : "yes";
        if (what == "samples") return std::to_string(app_.render_samples());
        throw std::runtime_error("unknown value " + what);
    }

    ScriptedHost host_;
    std::unique_ptr<gpu::Device> device_;
    App app_;
    gpu::TexturePtr target_;
    platform::FrameInfo info_;
    int frames_ = 0;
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
