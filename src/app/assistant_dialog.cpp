#include "assistant_dialog.hpp"

#include <imgui.h>

#include "core/errors.hpp"
#include "core/gltf.hpp"
#include "core/paths.hpp"

namespace vxl {
namespace {

// One word for the terminal, whatever is in the name.
std::string quoted(const std::filesystem::path& path) {
#ifdef _WIN32
    return '"' + to_utf8(path) + '"';
#else
    std::string out = "'";
    for (const char c : to_utf8(path)) out += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return out + "'";
#endif
}

std::string terminal_command(const std::filesystem::path& server, const std::filesystem::path& folder) { return "claude mcp add -s user voxeler -- " + quoted(server) + " " + quoted(folder); }

std::string settings_text(const std::filesystem::path& server, const std::filesystem::path& folder) {
    return "{\"mcpServers\": {\"voxeler\": {\"command\": " + json_text(to_utf8(server)) + ", \"args\": [" + json_text(to_utf8(folder)) + "]}}}";
}

}  // namespace

void AssistantDialog::open(platform::Host& host) {
    const std::filesystem::path server = host.assistant_server();
    if (!std::filesystem::is_regular_file(server)) throw FileError("the server for assistants is missing: " + to_utf8(server));
    server_ = server;
    folder_ = from_utf8(host.load_setting("assistant_folder"));
    if (std::error_code gone; !std::filesystem::is_directory(folder_, gone)) folder_.clear();
    note_.clear();
}

void AssistantDialog::draw(platform::Host& host) {
    constexpr float kWidth = 460.0f;
    ImGui::PushTextWrapPos(kWidth);
    ImGui::TextUnformatted("An assistant such as Claude can build and change scenes in one folder. It starts Voxeler's server by itself, so there is nothing to launch here. Open the files it saves with File > Open.");
    ImGui::Spacing();
    ImGui::TextUnformatted(folder_.empty() ? "No folder chosen yet" : to_utf8(folder_).c_str());
    ImGui::PopTextWrapPos();
    if (ImGui::Button("Choose folder...", {kWidth, 0.0f})) {
        if (const auto chosen = host.choose_folder()) {
            folder_ = *chosen;
            host.save_setting("assistant_folder", to_utf8(folder_));
            note_.clear();
        }
    }
    ImGui::SetItemTooltip("The assistant can read and replace scenes in it, but reaches nothing outside of it");
    ImGui::BeginDisabled(folder_.empty());
    if (ImGui::Button("Copy command for Claude Code", {kWidth, 0.0f})) {
        host.set_clipboard(terminal_command(server_, folder_));
        note_ = "Copied. Paste it into a terminal, then start a new session of Claude Code. If voxeler is there already, first run: claude mcp remove -s user voxeler";
    }
    if (ImGui::Button("Copy settings for other assistants", {kWidth, 0.0f})) {
        host.set_clipboard(settings_text(server_, folder_));
        note_ = "Copied. It belongs into the settings file of the assistant, beside the servers that are there already.";
    }
    ImGui::EndDisabled();
    ImGui::PushTextWrapPos(kWidth);
    if (!note_.empty()) ImGui::TextDisabled("%s", note_.c_str());
    ImGui::PopTextWrapPos();
    if (ImGui::Button("Close", {120.0f, 0.0f}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        server_.clear();
        ImGui::CloseCurrentPopup();
    }
}

}  // namespace vxl
