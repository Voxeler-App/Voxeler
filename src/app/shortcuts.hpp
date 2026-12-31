#pragma once

#include <array>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include <imgui.h>

namespace vxl {

// What a key can do. The arrows, digits, Escape and Delete are fixed and not in here.
enum class Command {
    New, Open, Save, SaveAs,
    Undo, Redo, RedoToo, Cut, Copy, Paste, SelectAll, Deselect, Invert,
    FrameAll, FrameObject, OnlyThis, Orthographic,
    Add, Erase, Paint, Script, Voxel, Box, Line, Face, Region, Stamp, Area, Linked, SameColor, Move, Pick, Smaller, Larger,
    MoveObjects, Duplicate, Group, Hide, TurnX, TurnY, TurnZ, Union,
    Count
};

// Where a command works. Two of them can only share keys when they never work at once.
enum class Reach { Everywhere, SculptPage, AnObject, Voxels, Objects };

struct CommandInfo {
    const char* section;
    const char* name;  // also in the settings, so it must stay
    ImGuiKeyChord usual;
    Reach reach;
    bool repeats = false;  // while the key is held
};
const CommandInfo& info_of(Command c);

class Shortcuts {
public:
    Shortcuts() { reset(); }

    // ImGuiKey_None when it has no keys.
    ImGuiKeyChord of(Command c) const { return chords_[static_cast<size_t>(c)]; }
    // "Cmd+Z", or empty.
    std::string text(Command c) const;
    // The help with the keys behind it.
    std::string help(const char* text, Command c) const;
    // Takes the keys away from commands that would clash, and returns those.
    std::vector<Command> set(Command c, ImGuiKeyChord chord);
    void reset();
    // Those that differ from the usual ones, one per line.
    std::string saved() const;
    void restore(const std::string& saved);
    // What the user's keyboard has on keys other than letters.
    void set_signs(std::map<ImGuiKey, std::string> signs) { signs_ = std::move(signs); }

private:
    std::array<ImGuiKeyChord, static_cast<size_t>(Command::Count)> chords_{};
    std::map<ImGuiKey, std::string> signs_;
};

// Keys with a fixed meaning cannot be chosen.
bool is_free_key(ImGuiKey key);

}  // namespace vxl
