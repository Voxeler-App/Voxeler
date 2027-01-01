#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cstdio>
#include <map>
#include <span>
#include <utility>

#include "app/app.hpp"
#include "core/errors.hpp"
#include "core/paths.hpp"
#include "core/vox_io.hpp"
#include "desktop.hpp"
#ifdef __linux__
#include "generated/window_icon.hpp"
#endif
#include "platform/program.hpp"
#include "platform/video.hpp"

namespace {

using namespace vxl;
using platform::Key;

const std::map<int, Key>& key_map() {
    static const std::map<int, Key> keys = [] {
        std::map<int, Key> m{
            {GLFW_KEY_TAB, Key::kTab}, {GLFW_KEY_LEFT, Key::kLeftArrow}, {GLFW_KEY_RIGHT, Key::kRightArrow}, {GLFW_KEY_UP, Key::kUpArrow},
            {GLFW_KEY_DOWN, Key::kDownArrow}, {GLFW_KEY_PAGE_UP, Key::kPageUp}, {GLFW_KEY_PAGE_DOWN, Key::kPageDown}, {GLFW_KEY_HOME, Key::kHome},
            {GLFW_KEY_END, Key::kEnd}, {GLFW_KEY_INSERT, Key::kInsert}, {GLFW_KEY_DELETE, Key::kDelete}, {GLFW_KEY_BACKSPACE, Key::kBackspace},
            {GLFW_KEY_SPACE, Key::kSpace}, {GLFW_KEY_ENTER, Key::kEnter}, {GLFW_KEY_ESCAPE, Key::kEscape}, {GLFW_KEY_LEFT_CONTROL, Key::kLeftCtrl},
            {GLFW_KEY_LEFT_SHIFT, Key::kLeftShift}, {GLFW_KEY_LEFT_ALT, Key::kLeftAlt}, {GLFW_KEY_LEFT_SUPER, Key::kLeftSuper},
            {GLFW_KEY_RIGHT_CONTROL, Key::kRightCtrl}, {GLFW_KEY_RIGHT_SHIFT, Key::kRightShift}, {GLFW_KEY_RIGHT_ALT, Key::kRightAlt},
            {GLFW_KEY_RIGHT_SUPER, Key::kRightSuper}, {GLFW_KEY_APOSTROPHE, Key::kApostrophe}, {GLFW_KEY_COMMA, Key::kComma}, {GLFW_KEY_MINUS, Key::kMinus},
            {GLFW_KEY_PERIOD, Key::kPeriod}, {GLFW_KEY_SLASH, Key::kSlash}, {GLFW_KEY_SEMICOLON, Key::kSemicolon}, {GLFW_KEY_EQUAL, Key::kEqual},
            {GLFW_KEY_LEFT_BRACKET, Key::kLeftBracket}, {GLFW_KEY_BACKSLASH, Key::kBackslash}, {GLFW_KEY_RIGHT_BRACKET, Key::kRightBracket},
            {GLFW_KEY_GRAVE_ACCENT, Key::kGraveAccent}, {GLFW_KEY_KP_ENTER, Key::kKeypadEnter}};
        const auto offset = [](Key first, int i) { return static_cast<Key>(static_cast<int>(first) + i); };
        for (int i = 0; i < 10; ++i) m[GLFW_KEY_0 + i] = offset(Key::k0, i);
        for (int i = 0; i < 12; ++i) m[GLFW_KEY_F1 + i] = offset(Key::kF1, i);
        return m;
    }();
    return keys;
}

std::optional<Key> printed_letter(int key, int scancode) {
    const char* name = glfwGetKeyName(key, scancode);
    if (!name || name[0] < 'a' || name[0] > 'z' || name[1] != '\0') return std::nullopt;
    return static_cast<Key>(static_cast<int>(Key::kA) + (name[0] - 'a'));
}

bool is_printed(Key letter) {
    for (int key = GLFW_KEY_A; key <= GLFW_KEY_Z; ++key)
        if (printed_letter(key, 0) == letter) return true;
    return std::ranges::any_of(key_map(), [&](const auto& entry) { return printed_letter(entry.first, 0) == letter; });
}

// Letters follow the printed key, so shortcuts work on AZERTY and other layouts. One that no key prints, as on a Greek keyboard, stays in its usual place.
std::optional<Key> translated_key(int key, int scancode) {
    if (const auto letter = printed_letter(key, scancode)) return letter;
    if (key >= GLFW_KEY_A && key <= GLFW_KEY_Z) {
        const Key usual = static_cast<Key>(static_cast<int>(Key::kA) + key - GLFW_KEY_A);
        return is_printed(usual) ? std::nullopt : std::optional(usual);
    }
    const auto it = key_map().find(key);
    return it == key_map().end() ? std::nullopt : std::optional(it->second);
}

int standard_cursor(platform::Cursor cursor) {
    switch (cursor) {
        case platform::Cursor::Arrow: return GLFW_ARROW_CURSOR;
        case platform::Cursor::Text: return GLFW_IBEAM_CURSOR;
        case platform::Cursor::Hand: return GLFW_POINTING_HAND_CURSOR;
        case platform::Cursor::Move: return GLFW_RESIZE_ALL_CURSOR;
        case platform::Cursor::ResizeVertical: return GLFW_RESIZE_NS_CURSOR;
        case platform::Cursor::ResizeHorizontal: return GLFW_RESIZE_EW_CURSOR;
        case platform::Cursor::ResizeRising: return GLFW_RESIZE_NESW_CURSOR;
        case platform::Cursor::ResizeFalling: return GLFW_RESIZE_NWSE_CURSOR;
    }
    return GLFW_ARROW_CURSOR;
}

class DesktopHost final : public platform::Host {
public:
    explicit DesktopHost(GLFWwindow* window) : window_(window) {}
    std::optional<std::filesystem::path> choose_open(const platform::FileType& type) override { return platform::show_open_dialog(type); }
    std::optional<std::filesystem::path> choose_save(const platform::FileType& type, const std::string& name) override { return platform::show_save_dialog(type, name); }
    std::optional<std::filesystem::path> choose_folder() override { return platform::show_folder_dialog(); }
    void set_title(const std::string& title) override { glfwSetWindowTitle(window_, title.c_str()); }
    void set_clipboard(const std::string& text) override { glfwSetClipboardString(window_, text.c_str()); }
    std::string clipboard() override {
        const char* text = glfwGetClipboardString(window_);
        return text ? text : "";
    }
    void set_cursor(platform::Cursor cursor) override {
        GLFWcursor*& shape = cursors_[cursor];
        if (!shape) shape = glfwCreateStandardCursor(standard_cursor(cursor));
        glfwSetCursor(window_, shape);
    }
    void open_page(const std::string& address) override { platform::show_page(address); }
    std::string sign_on(platform::Key key) override {
        int position = GLFW_KEY_UNKNOWN;
        if (key >= Key::kA && key <= Key::kZ) position = GLFW_KEY_A + static_cast<int>(key) - static_cast<int>(Key::kA);
        for (const auto& [place, k] : key_map())
            if (k == key) position = place;
        const char* sign = position == GLFW_KEY_UNKNOWN ? nullptr : glfwGetKeyName(position, 0);
        return sign ? sign : "";
    }
    std::string load_setting(const std::string& name) override {
        const std::filesystem::path path = setting_path(name);
        if (!std::filesystem::exists(path)) return {};
        const std::vector<std::byte> bytes = read_file(path);
        return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
    }
    void save_setting(const std::string& name, const std::string& text) override {
        const std::filesystem::path path = setting_path(name);
        std::filesystem::create_directories(path.parent_path());
        write_file(path, std::as_bytes(std::span(text)));
    }
    std::filesystem::path own_folder() override { return platform::settings_folder() / "Voxeler"; }
    std::vector<std::filesystem::path> renderer_folders() override { return {own_folder() / "renderers", platform::bundled_renderers()}; }
    std::filesystem::path assistant_server() override {
#ifdef _WIN32
        return platform::assistant_server();
#else
        const std::filesystem::path server = platform::program_folder() / "voxeler_mcp";
        if (!std::filesystem::is_regular_file(server)) throw FileError("the server for assistants is missing: " + to_utf8(server));
        return server;
#endif
    }
    std::unique_ptr<platform::Program> start(const std::vector<std::string>& arguments, const std::filesystem::path& folder) override { return platform::start_program(arguments, folder, glfwPostEmptyEvent); }
    std::unique_ptr<platform::Video> start_video(const std::filesystem::path& path, const platform::VideoFormat& format) override { return platform::create_video(path, format); }

private:
    std::filesystem::path setting_path(const std::string& name) { return own_folder() / (name + ".ini"); }

    GLFWwindow* window_;
    std::map<platform::Cursor, GLFWcursor*> cursors_;
};

class Desktop {
public:
    explicit Desktop(GLFWwindow* window) : window_(window), host_(window), graphics_(platform::create_window_device(window)), app_(*graphics_.device, host_) {
        if (!graphics_.warning.empty()) app_.warn(graphics_.warning);
        glfwSetWindowUserPointer(window, this);
        glfwSetCursorPosCallback(window, [](GLFWwindow* w, double x, double y) { of(w).push(platform::PointerMove{static_cast<float>(x) * of(w).to_logical_, static_cast<float>(y) * of(w).to_logical_}); });
        glfwSetMouseButtonCallback(window, [](GLFWwindow* w, int button, int action, int) {
            if (button <= GLFW_MOUSE_BUTTON_MIDDLE) of(w).push(platform::PointerButton{button, action == GLFW_PRESS});
        });
        glfwSetScrollCallback(window, [](GLFWwindow* w, double x, double y) { of(w).push(platform::Wheel{static_cast<float>(x), static_cast<float>(y), platform::scroll_source()}); });
        platform::watch_trackpad([this](float scale) { push(platform::Pinch{scale}); });
        glfwSetKeyCallback(window, [](GLFWwindow* w, int key, int scancode, int action, int) {
            if (action == GLFW_REPEAT) return;
            if (const auto k = translated_key(key, scancode)) of(w).push(platform::KeyChange{*k, action == GLFW_PRESS});
        });
        glfwSetCharCallback(window, [](GLFWwindow* w, unsigned c) { of(w).push(platform::TextInput{c}); });
        glfwSetCursorEnterCallback(window, [](GLFWwindow* w, int entered) {
            bool held = false;
            for (int b = GLFW_MOUSE_BUTTON_LEFT; b <= GLFW_MOUSE_BUTTON_MIDDLE; ++b) held |= glfwGetMouseButton(w, b) == GLFW_PRESS;
            if (!entered && !held) of(w).push(platform::PointerLeave{});
        });
        glfwSetWindowFocusCallback(window, [](GLFWwindow* w, int focused) { of(w).push(platform::FocusChange{focused == GLFW_TRUE}); });
        glfwSetDropCallback(window, [](GLFWwindow* w, int count, const char** paths) {
            for (int i = 0; i < count; ++i) of(w).push(platform::FileDrop{from_utf8(paths[i])});
        });
        glfwSetWindowCloseCallback(window, [](GLFWwindow* w) {
            glfwSetWindowShouldClose(w, GLFW_FALSE);
            of(w).push(platform::QuitRequest{});
        });
        // The system blocks the main loop while a window is resized, so draw from here.
        glfwSetWindowRefreshCallback(window, [](GLFWwindow* w) {
            // A file dialog pumps window events from inside a frame.
            Desktop& desktop = of(w);
            if (desktop.drawing_ || desktop.failure_) return;
            // Exceptions must not cross the window system's code.
            try {
                desktop.draw();
            } catch (...) {
                desktop.failure_ = std::current_exception();
            }
        });
    }

    void open(const std::string& path) { app_.open(from_utf8(path)); }

    void run() {
        while (!app_.finished()) {
            if (frames_due_ == 0) glfwWaitEvents();
            if (failure_) std::rethrow_exception(failure_);
            // Waiting for the display comes first, so the frame shows the newest input.
            next_target();
            glfwPollEvents();
            draw();
        }
    }

private:
    static Desktop& of(GLFWwindow* w) { return *static_cast<Desktop*>(glfwGetWindowUserPointer(w)); }

    void push(platform::Event event) {
        events_.push_back(std::move(event));
        // Close requests and file drops can arrive without ending the wait.
        glfwPostEmptyEvent();
        frames_due_ = kSettleFrames;
    }

    static Vec3i pixels_of(GLFWwindow* window) {
        Vec3i size{0, 0, 1};
        glfwGetFramebufferSize(window, &size.x, &size.y);
        return size;
    }

    void next_target() {
        if (!target_) target_ = graphics_.device->acquire_backbuffer(pixels_of(window_));
    }

    void draw() {
        next_target();
        drawing_ = true;
        // Windows are measured in pixels on some systems and in logical units on others.
        float scale = 1.0f, scale_y = 1.0f;
        glfwGetWindowContentScale(window_, &scale, &scale_y);
        int width = 0, height = 0;
        glfwGetWindowSize(window_, &width, &height);
        const Vec3i pixels = pixels_of(window_);
        if (width > 0) to_logical_ = static_cast<float>(pixels.x) / (static_cast<float>(width) * scale);
        for (const platform::Event& e : std::exchange(events_, {})) app_.handle(e);
        const double now = glfwGetTime();
        if (const gpu::TexturePtr target = std::exchange(target_, nullptr)) {
            const Vec3i size = target->desc().size;
            const bool more = app_.frame(target, {static_cast<float>(size.x) / scale, static_cast<float>(size.y) / scale, scale, now - last_frame_, gpu_time_});
            frames_due_ = more || size != pixels ? 1 : std::max(0, frames_due_ - 1);
            graphics_.device->present();
        } else if (pixels.x == 0 || pixels.y == 0) {
            frames_due_ = 0;
        }
        last_frame_ = now;
        drawing_ = false;
    }

    // Leaves time for the panels, and for other programs.
    static double gpu_time_per_frame() {
        const GLFWvidmode* mode = glfwGetVideoMode(glfwGetPrimaryMonitor());
        return 0.7 / (mode && mode->refreshRate > 0 ? mode->refreshRate : 60);
    }

    // Hover and layout changes take a few frames to settle after input.
    static constexpr int kSettleFrames = 3;

    GLFWwindow* window_;
    DesktopHost host_;
    platform::WindowDevice graphics_;
    App app_;
    gpu::TexturePtr target_;  // waits for the next frame
    std::vector<platform::Event> events_;
    int frames_due_ = kSettleFrames;
    double last_frame_ = 0.0;
    bool drawing_ = false;
    float to_logical_ = 1.0f;  // for pointer positions
    double gpu_time_ = gpu_time_per_frame();
    std::exception_ptr failure_;
};

#ifdef __linux__
// The other systems find the icon in the program, and Wayland wants none from a window.
void show_icon(GLFWwindow* window) {
    if (glfwGetPlatform() != GLFW_PLATFORM_X11) return;
    constexpr int kSide = 64;
    static_assert(window_icon.size() == kSide * kSide * 4);
    auto pixels = window_icon;
    const GLFWimage image{kSide, kSide, pixels.data()};
    glfwSetWindowIcon(window, 1, &image);
}
#endif

}  // namespace

int main(int argc, char** argv) {
    glfwSetErrorCallback([](int, const char* text) { std::fprintf(stderr, "window system: %s\n", text); });
    if (!glfwInit()) return 1;
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    glfwWindowHint(GLFW_SCALE_TO_MONITOR, GLFW_TRUE);
    int result = 1;
#ifdef _WIN32
    if (argc == 2 && argv[1] == platform::kTryVulkan) {
        try {
            platform::try_vulkan();
            result = 0;
        } catch (const std::exception& e) {
            std::fprintf(stderr, "%s", e.what());
        }
        glfwTerminate();
        return result;
    }
    platform::report_crashes();
#endif
    if (GLFWwindow* window = glfwCreateWindow(1440, 900, "Voxeler", nullptr, nullptr)) {
        try {
#ifdef __linux__
            show_icon(window);
#endif
            Desktop desktop(window);
#ifdef _WIN32
            if (argc > 1) desktop.open(platform::command_line().at(1));
#else
            if (argc > 1) desktop.open(argv[1]);
#endif
            desktop.run();
            result = 0;
        } catch (const std::exception& e) {
            std::fprintf(stderr, "Voxeler: %s\n", e.what());
#ifdef _WIN32
            platform::show_failure(e.what());
#endif
        }
        glfwDestroyWindow(window);
    }
    glfwTerminate();
    return result;
}
