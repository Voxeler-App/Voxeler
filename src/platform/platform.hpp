#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

// The only contact between the app and windowing code. No native types here.
namespace vxl::platform {

// Names match Dear ImGui's key names.
#define VOXELER_KEYS(X)                                                                                                  \
    X(Tab) X(LeftArrow) X(RightArrow) X(UpArrow) X(DownArrow) X(PageUp) X(PageDown) X(Home) X(End) X(Insert) X(Delete)    \
    X(Backspace) X(Space) X(Enter) X(Escape) X(LeftCtrl) X(LeftShift) X(LeftAlt) X(LeftSuper) X(RightCtrl) X(RightShift)  \
    X(RightAlt) X(RightSuper) X(0) X(1) X(2) X(3) X(4) X(5) X(6) X(7) X(8) X(9) X(A) X(B) X(C) X(D) X(E) X(F) X(G) X(H)   \
    X(I) X(J) X(K) X(L) X(M) X(N) X(O) X(P) X(Q) X(R) X(S) X(T) X(U) X(V) X(W) X(X) X(Y) X(Z) X(F1) X(F2) X(F3) X(F4)     \
    X(F5) X(F6) X(F7) X(F8) X(F9) X(F10) X(F11) X(F12) X(Apostrophe) X(Comma) X(Minus) X(Period) X(Slash) X(Semicolon)    \
    X(Equal) X(LeftBracket) X(Backslash) X(RightBracket) X(GraveAccent) X(KeypadEnter)

enum class Key {
#define X(name) k##name,
    VOXELER_KEYS(X)
#undef X
};

struct PointerMove {
    float x = 0.0f, y = 0.0f;  // logical units, top left origin
};
struct PointerButton {
    int button = 0;  // 0 left, 1 right, 2 middle
    bool down = false;
};
struct PointerLeave {};
struct Wheel {
    enum class Source { Unknown, Wheel, Fingers };
    float x = 0.0f, y = 0.0f;
    Source source = Source::Unknown;
};
// Two fingers moving apart, above 1, or together.
struct Pinch {
    float scale = 1.0f;
};
struct KeyChange {
    Key key{};
    bool down = false;
};
struct TextInput {
    uint32_t codepoint = 0;
};
struct FocusChange {
    bool focused = false;
};
struct FileDrop {
    std::filesystem::path path;
};
struct QuitRequest {};
using Event = std::variant<PointerMove, PointerButton, PointerLeave, Wheel, Pinch, KeyChange, TextInput, FocusChange, FileDrop, QuitRequest>;

struct FileType {
    std::string label;      // "Voxel scene"
    std::string extension;  // "vxlr"
    std::vector<std::string> others{};  // can be opened too
};

enum class Cursor { Arrow, Text, Hand, Move, ResizeVertical, ResizeHorizontal, ResizeRising, ResizeFalling };

// Another program at work. Destroying this stops it.
class Program {
public:
    Program() = default;
    virtual ~Program() = default;
    Program(const Program&) = delete;
    Program& operator=(const Program&) = delete;

    // What it has written since the last call, errors included.
    virtual std::string take_output() = 0;
    // Empty while it runs.
    virtual std::optional<int> exit_code() const = 0;
};

struct VideoFormat {
    int width = 0, height = 0;  // even for an MP4 file
    int images_per_second = 0;
    bool see_through = false;  // only in a GIF
};

inline constexpr int kVideoRate = 30;  // of what Voxeler writes, in images per second

// A video being written. Destroying this before the end leaves no file.
class Video {
public:
    Video() = default;
    virtual ~Video() = default;
    Video(const Video&) = delete;
    Video& operator=(const Video&) = delete;

    // The next image: red, green, blue and alpha of each pixel, top row first. An MP4 file has no alpha.
    virtual void add(std::span<const std::byte> rgba) = 0;
    virtual void finish() = 0;
};

class Host {
public:
    Host() = default;
    virtual ~Host() = default;
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;

    virtual std::optional<std::filesystem::path> choose_open(const FileType& type) = 0;
    virtual std::optional<std::filesystem::path> choose_save(const FileType& type, const std::string& suggested_name) = 0;
    virtual std::optional<std::filesystem::path> choose_folder() = 0;
    virtual void set_title(const std::string& title) = 0;
    virtual void set_clipboard(const std::string& text) = 0;
    virtual std::string clipboard() = 0;
    virtual void set_cursor(Cursor cursor) = 0;
    // Shows a web page in the user's browser.
    virtual void open_page(const std::string& address) = 0;
    // What the user's keyboard has where this key is on an American one. Empty when unknown.
    virtual std::string sign_on(Key key) = 0;
    // Small texts kept between runs, such as where the user put the panels. Empty before the first save.
    virtual std::string load_setting(const std::string& name) = 0;
    virtual void save_setting(const std::string& name, const std::string& text) = 0;
    // Where files are kept between runs. It may not exist yet.
    virtual std::filesystem::path own_folder() = 0;
    // Folders that may have the other renderers. The first is the user's own, for downloads.
    virtual std::vector<std::filesystem::path> renderer_folders() = 0;
    // The program voxeler_mcp, which assistants start. Throws when it is missing.
    virtual std::filesystem::path assistant_server() = 0;
    // See start_program. A new frame follows whenever the program has news.
    virtual std::unique_ptr<Program> start(const std::vector<std::string>& arguments, const std::filesystem::path& folder) = 0;
    // A GIF when the name ends in .gif, else an MP4 file.
    virtual std::unique_ptr<Video> start_video(const std::filesystem::path& path, const VideoFormat& format) = 0;
};

struct FrameInfo {
    float width = 0.0f, height = 0.0f;  // logical units
    float scale = 1.0f;                 // pixels per logical unit
    double seconds = 0.0;               // since the previous frame
    double gpu_time = 0.0;              // the GPU has per frame. 0 when no display sets the pace
};

}  // namespace vxl::platform
