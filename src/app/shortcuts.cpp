#include "shortcuts.hpp"

#include <algorithm>
#include <sstream>

#include "core/errors.hpp"

namespace vxl {
namespace {

constexpr ImGuiKeyChord kCtrl = ImGuiMod_Ctrl, kShift = ImGuiMod_Shift;
constexpr size_t kCount = static_cast<size_t>(Command::Count);

// In the order of Command.
constexpr std::array<CommandInfo, kCount> kCommands{{
    {"File", "New", kCtrl | ImGuiKey_N, Reach::Everywhere},
    {"File", "Open", kCtrl | ImGuiKey_O, Reach::Everywhere},
    {"File", "Save", kCtrl | ImGuiKey_S, Reach::Everywhere},
    {"File", "Save as", kCtrl | kShift | ImGuiKey_S, Reach::Everywhere},
    {"Edit", "Undo", kCtrl | ImGuiKey_Z, Reach::Everywhere},
    {"Edit", "Redo", kCtrl | kShift | ImGuiKey_Z, Reach::Everywhere},
    {"Edit", "Redo, second keys", kCtrl | ImGuiKey_Y, Reach::Everywhere},
    {"Edit", "Cut", kCtrl | ImGuiKey_X, Reach::Voxels},
    {"Edit", "Copy", kCtrl | ImGuiKey_C, Reach::Voxels},
    {"Edit", "Paste", kCtrl | ImGuiKey_V, Reach::Voxels},
    {"Edit", "Select all", kCtrl | ImGuiKey_A, Reach::Voxels},
    {"Edit", "Deselect", kCtrl | ImGuiKey_D, Reach::Voxels},
    {"Edit", "Invert selection", kCtrl | ImGuiKey_I, Reach::AnObject},
    {"View", "Frame all", ImGuiKey_Home, Reach::Everywhere},
    {"View", "Frame the object", ImGuiKey_Period, Reach::Everywhere},
    {"View", "Only this object", ImGuiKey_Tab, Reach::AnObject},
    {"View", "Orthographic", ImGuiKey_O, Reach::Everywhere},
    {"Tools", "Add", ImGuiKey_T, Reach::SculptPage},
    {"Tools", "Erase", ImGuiKey_R, Reach::SculptPage},
    {"Tools", "Paint", ImGuiKey_G, Reach::SculptPage},
    {"Tools", "Script", ImGuiKey_C, Reach::SculptPage},
    {"Tools", "Voxel", ImGuiKey_V, Reach::SculptPage},
    {"Tools", "Box", ImGuiKey_B, Reach::SculptPage},
    {"Tools", "Line", ImGuiKey_L, Reach::SculptPage},
    {"Tools", "Face", ImGuiKey_F, Reach::SculptPage},
    {"Tools", "Region", ImGuiKey_H, Reach::SculptPage},
    {"Tools", "Stamp", ImGuiKey_P, Reach::SculptPage},
    {"Tools", "Select an area", ImGuiKey_S, Reach::SculptPage},
    {"Tools", "Select linked", ImGuiKey_W, Reach::SculptPage},
    {"Tools", "Select by color", ImGuiKey_E, Reach::SculptPage},
    {"Tools", "Move the selection", ImGuiKey_M, Reach::SculptPage},
    {"Tools", "Pick a color", ImGuiKey_I, Reach::SculptPage},
    {"Tools", "Smaller brush", ImGuiKey_LeftBracket, Reach::SculptPage, true},
    {"Tools", "Larger brush", ImGuiKey_RightBracket, Reach::SculptPage, true},
    {"Objects", "Move objects", ImGuiKey_Q, Reach::SculptPage},
    {"Objects", "Duplicate", kCtrl | ImGuiKey_D, Reach::Objects},
    {"Objects", "Group", kCtrl | ImGuiKey_G, Reach::Objects},
    {"Objects", "Hide or show", kShift | ImGuiKey_H, Reach::AnObject},
    {"Objects", "Turn around X", kShift | ImGuiKey_X, Reach::AnObject},
    {"Objects", "Turn around Y", kShift | ImGuiKey_Y, Reach::AnObject},
    {"Objects", "Turn around Z", kShift | ImGuiKey_Z, Reach::AnObject},
    {"Objects", "Union", kCtrl | ImGuiKey_E, Reach::AnObject},
}};
static_assert(kCommands.back().name != nullptr);

struct Modifier {
    ImGuiKeyChord flag;
    const char *saved, *shown;
};
// Dear ImGui swaps Cmd and Ctrl on Apple systems.
#ifdef __APPLE__
constexpr std::array<Modifier, 4> kModifiers{{{ImGuiMod_Ctrl, "Ctrl", "Cmd"}, {ImGuiMod_Shift, "Shift", "Shift"}, {ImGuiMod_Alt, "Alt", "Option"}, {ImGuiMod_Super, "Super", "Ctrl"}}};
#else
constexpr std::array<Modifier, 4> kModifiers{{{ImGuiMod_Ctrl, "Ctrl", "Ctrl"}, {ImGuiMod_Shift, "Shift", "Shift"}, {ImGuiMod_Alt, "Alt", "Alt"}, {ImGuiMod_Super, "Super", "Super"}}};
#endif

ImGuiKey key_in(ImGuiKeyChord chord) { return static_cast<ImGuiKey>(chord & ~ImGuiMod_Mask_); }

const char* sign_of(ImGuiKey key) {
    switch (key) {
        case ImGuiKey_LeftBracket: return "[";
        case ImGuiKey_RightBracket: return "]";
        case ImGuiKey_Period: return ".";
        case ImGuiKey_Comma: return ",";
        case ImGuiKey_Slash: return "/";
        case ImGuiKey_Backslash: return "\\";
        case ImGuiKey_Semicolon: return ";";
        case ImGuiKey_Apostrophe: return "'";
        case ImGuiKey_GraveAccent: return "`";
        case ImGuiKey_Minus: return "-";
        case ImGuiKey_Equal: return "=";
        default: return ImGui::GetKeyName(key);
    }
}

std::string name_of(ImGuiKeyChord chord) {
    if (chord == ImGuiKey_None) return {};
    std::string out;
    for (const Modifier& m : kModifiers)
        if (chord & m.flag) out += std::string(m.saved) + "+";
    return out + ImGui::GetKeyName(key_in(chord));
}

ImGuiKeyChord chord_named(const std::string& name) {
    if (name.empty()) return ImGuiKey_None;
    ImGuiKeyChord chord = ImGuiKey_None;
    std::istringstream parts(name);
    for (std::string part; std::getline(parts, part, '+');) {
        if (key_in(chord) != ImGuiKey_None) throw InvalidArgument("two keys in one shortcut: " + name);
        const auto modifier = std::find_if(kModifiers.begin(), kModifiers.end(), [&](const Modifier& m) { return part == m.saved; });
        if (modifier != kModifiers.end()) {
            chord |= modifier->flag;
            continue;
        }
        for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END; ++k)
            if (is_free_key(static_cast<ImGuiKey>(k)) && part == ImGui::GetKeyName(static_cast<ImGuiKey>(k))) chord |= k;
    }
    if (key_in(chord) == ImGuiKey_None) throw InvalidArgument("not a key for a shortcut: " + name);
    return chord;
}

bool can_clash(Reach a, Reach b) { return !((a == Reach::Voxels && b == Reach::Objects) || (a == Reach::Objects && b == Reach::Voxels)); }

}  // namespace

const CommandInfo& info_of(Command c) { return kCommands[static_cast<size_t>(c)]; }

bool is_free_key(ImGuiKey key) {
    if (key >= ImGuiKey_A && key <= ImGuiKey_Z) return true;
    if (key >= ImGuiKey_F1 && key <= ImGuiKey_F12) return true;
    constexpr std::array kOthers{ImGuiKey_Tab, ImGuiKey_Home, ImGuiKey_End, ImGuiKey_Insert, ImGuiKey_Apostrophe, ImGuiKey_Comma, ImGuiKey_Minus, ImGuiKey_Period,
                                 ImGuiKey_Slash, ImGuiKey_Semicolon, ImGuiKey_Equal, ImGuiKey_LeftBracket, ImGuiKey_Backslash, ImGuiKey_RightBracket, ImGuiKey_GraveAccent};
    return std::find(kOthers.begin(), kOthers.end(), key) != kOthers.end();
}

std::string Shortcuts::text(Command c) const {
    const ImGuiKeyChord chord = of(c);
    if (chord == ImGuiKey_None) return {};
    std::string out;
    for (const Modifier& m : kModifiers)
        if (chord & m.flag) out += std::string(m.shown) + "+";
    const auto sign = signs_.find(key_in(chord));
    return out + (sign == signs_.end() ? sign_of(key_in(chord)) : sign->second);
}

std::string Shortcuts::help(const char* help, Command c) const {
    const std::string keys = text(c);
    return keys.empty() ? help : std::string(help) + " (" + keys + ")";
}

std::vector<Command> Shortcuts::set(Command c, ImGuiKeyChord chord) {
    std::vector<Command> lost;
    for (size_t i = 0; i < kCount; ++i) {
        const Command other = static_cast<Command>(i);
        if (chord == ImGuiKey_None || other == c || chords_[i] != chord || !can_clash(info_of(c).reach, info_of(other).reach)) continue;
        chords_[i] = ImGuiKey_None;
        lost.push_back(other);
    }
    chords_[static_cast<size_t>(c)] = chord;
    return lost;
}

void Shortcuts::reset() {
    for (size_t i = 0; i < kCount; ++i) chords_[i] = kCommands[i].usual;
}

std::string Shortcuts::saved() const {
    std::string out;
    for (size_t i = 0; i < kCount; ++i)
        if (chords_[i] != kCommands[i].usual) out += std::string(kCommands[i].name) + "=" + name_of(chords_[i]) + "\n";
    return out;
}

void Shortcuts::restore(const std::string& saved) {
    std::array<ImGuiKeyChord, kCount> next{};
    for (size_t i = 0; i < kCount; ++i) next[i] = kCommands[i].usual;
    std::istringstream lines(saved);
    for (std::string line; std::getline(lines, line);) {
        const size_t split = line.find('=');
        const auto command = std::find_if(kCommands.begin(), kCommands.end(), [&](const CommandInfo& c) { return line.substr(0, split) == c.name; });
        if (split == std::string::npos || command == kCommands.end()) throw InvalidArgument("unknown shortcut in the settings: " + line);
        next[static_cast<size_t>(command - kCommands.begin())] = chord_named(line.substr(split + 1));
    }
    chords_ = next;
}

}  // namespace vxl
