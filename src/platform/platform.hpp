#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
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
    float x = 0.0f, y = 0.0f;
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
using Event = std::variant<PointerMove, PointerButton, PointerLeave, Wheel, KeyChange, TextInput, FocusChange, FileDrop, QuitRequest>;

struct FileType {
    std::string label;      // "Voxel model"
    std::string extension;  // "vox"
};

enum class Cursor { Arrow, Text, Hand, Move, ResizeVertical, ResizeHorizontal, ResizeRising, ResizeFalling };

class Host {
public:
    Host() = default;
    virtual ~Host() = default;
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;

    virtual std::optional<std::filesystem::path> choose_open(const FileType& type) = 0;
    virtual std::optional<std::filesystem::path> choose_save(const FileType& type, const std::string& suggested_name) = 0;
    virtual void set_title(const std::string& title) = 0;
    virtual void set_clipboard(const std::string& text) = 0;
    virtual std::string clipboard() = 0;
    virtual void set_cursor(Cursor cursor) = 0;
    // Where the user put the panels. Empty before the first save.
    virtual std::string load_layout() = 0;
    virtual void save_layout(const std::string& layout) = 0;
};

struct FrameInfo {
    float width = 0.0f, height = 0.0f;  // logical units
    float scale = 1.0f;                 // pixels per logical unit
    double seconds = 0.0;               // since the previous frame
};

}  // namespace vxl::platform
