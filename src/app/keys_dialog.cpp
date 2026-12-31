#include "keys_dialog.hpp"

#include <algorithm>
#include <utility>

#include <imgui.h>

#include "widgets.hpp"

namespace vxl {

void KeysDialog::draw(Shortcuts& keys, platform::Host& host) {
    constexpr float kColumn = 300.0f, kKeys = 130.0f;
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    const bool waiting = chosen_.has_value(), escape = ImGui::IsKeyPressed(ImGuiKey_Escape);
    if (waiting) take_keys(keys, host);
    if (ImGui::BeginChild("commands", {std::min(3.0f * kColumn + 60.0f, screen.x * 0.9f), std::min(600.0f, screen.y * 0.75f)}) && begin_groups(kColumn)) {
        const char* section = "";
        for (int i = 0; i < static_cast<int>(Command::Count); ++i) {
            const Command command = static_cast<Command>(i);
            const CommandInfo& info = info_of(command);
            if (command == Command::New || command == Command::Add || command == Command::MoveObjects) next_group();
            if (std::string(section) != info.section) ImGui::SeparatorText(section = info.section);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(info.name);
            ImGui::SameLine();
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - kKeys);
            const bool chosen = chosen_ == command;
            if (choice(((chosen ? "Press keys" : keys.text(command)) + "##" + info.name).c_str(), chosen, {kKeys, 0.0f})) {
                chosen_ = command;
                note_.clear();
            }
        }
        end_groups();
    }
    ImGui::EndChild();
    ImGui::TextDisabled("%s", !note_.empty() ? note_.c_str() : (chosen_ ? "Backspace leaves it without keys, Escape cancels" : "Click one to change it"));
    if (ImGui::Button("Reset all", {120.0f, 0.0f})) {
        keys.reset();
        chosen_.reset();
        note_ = "All as they were at first";
        host.save_setting("shortcuts", keys.saved());
    }
    ImGui::SameLine();
    if (ImGui::Button("Close", {120.0f, 0.0f}) || (escape && !waiting)) {
        open_ = false;
        chosen_.reset();
        note_.clear();
        ImGui::CloseCurrentPopup();
    }
}

void KeysDialog::take_keys(Shortcuts& keys, platform::Host& host) {
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) return chosen_.reset();
    ImGuiKeyChord chord = ImGuiKey_None;
    for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END; ++k)
        if (is_free_key(static_cast<ImGuiKey>(k)) && ImGui::IsKeyPressed(static_cast<ImGuiKey>(k), false)) chord = k | ImGui::GetIO().KeyMods;
    if (chord == ImGuiKey_None && !ImGui::IsKeyPressed(ImGuiKey_Backspace)) return;
    const Command command = *chosen_;
    chosen_.reset();
    for (const Command lost : keys.set(command, chord)) note_ += (note_.empty() ? "Taken from: " : ", ") + std::string(info_of(lost).name);
    host.save_setting("shortcuts", keys.saved());
}

}  // namespace vxl
