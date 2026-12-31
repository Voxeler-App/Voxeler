#include "script_panel.hpp"

#include <memory>
#include <utility>
#include <vector>

#include <imgui.h>

#include "core/errors.hpp"
#include "core/paths.hpp"
#include "core/vox_io.hpp"
#include "widgets.hpp"

namespace vxl {
namespace {

constexpr ImVec4 kProblem{0.98f, 0.55f, 0.45f, 1.0f};

bool edit_text(const char* label, std::string& text, ImVec2 size) {
    const auto grow = [](ImGuiInputTextCallbackData* data) {
        if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
            auto& target = *static_cast<std::string*>(data->UserData);
            target.resize(static_cast<size_t>(data->BufTextLen));
            data->Buf = target.data();
        }
        return 0;
    };
    return ImGui::InputTextMultiline(label, text.data(), text.capacity() + 1, size, ImGuiInputTextFlags_CallbackResize | ImGuiInputTextFlags_AllowTabInput, grow, &text);
}

}  // namespace

void ScriptPanel::use(Editor& editor, const std::string& name, const std::string& source) {
    name_ = name;
    source_ = source;
    compile(editor);
}

void ScriptPanel::compile(Editor& editor) {
    try {
        auto script = std::make_shared<Script>(compile_script(source_));
        std::vector<float> values;
        for (const ScriptArgument& a : script->arguments) {
            values.push_back(a.value);
            if (!editor.brush.script) continue;
            const auto& old = editor.brush.script->arguments;
            for (size_t i = 0; i < old.size(); ++i)
                if (old[i].name == a.name && old[i].low == a.low && old[i].high == a.high && old[i].value == a.value) values.back() = editor.brush.script_values[i];
        }
        editor.brush.script = std::move(script);
        editor.brush.script_values = std::move(values);
        error_.clear();
    } catch (const ScriptError& e) {
        error_ = e.what();
    }
}

void ScriptPanel::save(platform::Host& host) {
    if (const auto path = host.choose_save({"Voxeler script", "vxscript"}, name_ + ".vxscript")) {
        write_text(*path, source_);
        name_ = to_utf8(path->stem());
    }
}

bool ScriptPanel::controls(Editor& editor) {
    BrushSettings& b = editor.brush;
    ImGui::SeparatorText("Script");
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::BeginCombo("##script", name_.c_str())) {
        for (const NamedScript& s : script_library())
            if (ImGui::Selectable(s.name.c_str(), s.name == name_)) use(editor, s.name, s.source);
        ImGui::EndCombo();
    }
    const float half = column_width(2);
    if (ImGui::Button("Edit##script", {half, 0.0f})) open_ = !open_;
    ImGui::SameLine();
    const bool open_file = ImGui::Button("Open...##script", {half, 0.0f});
    if (!error_.empty()) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextColored(kProblem, "%s", error_.c_str());
        ImGui::PopTextWrapPos();
    }
    if (!b.script) return open_file;
    for (size_t i = 0; i < b.script->arguments.size(); ++i) {
        const ScriptArgument& a = b.script->arguments[i];
        ImGui::SetNextItemWidth(-60.0f);
        ImGui::SliderFloat(a.name.c_str(), &b.script_values[i], a.low, a.high, a.whole ? "%.0f" : "%.2f", ImGuiSliderFlags_AlwaysClamp);
    }
    ImGui::BeginDisabled(editor.active_node() < 0 || !error_.empty());
    if (ImGui::Button(editor.has_selection() ? "Run on selection" : "Run on object", {-1.0f, 0.0f})) editor.run_script_on_model();
    ImGui::SetNextItemWidth(half);
    ImGui::DragInt("##frames", &frames_, 0.2f, 1, 240, "%d frames", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SameLine();
    if (ImGui::Button("Animate", {half, 0.0f})) editor.run_script_on_frames(frames_);
    ImGui::SetItemTooltip("Runs once per frame and stores each result as a voxel key");
    ImGui::EndDisabled();
    return open_file;
}

void ScriptPanel::window(Editor& editor, platform::Host& host) {
    if (!open_ || editor.mode != Mode::Sculpt) return;
    const ImVec2 size = ImGui::GetMainViewport()->Size;
    ImGui::SetNextWindowPos({size.x * 0.5f - 280.0f, 60.0f}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize({520.0f, 420.0f}, ImGuiCond_FirstUseEver);
    if (ImGui::Begin(("Script: " + name_ + "###script window").c_str(), &open_, ImGuiWindowFlags_NoCollapse)) {
        const float below = ImGui::GetFrameHeightWithSpacing() + ImGui::GetTextLineHeightWithSpacing() * 5.0f;
        if (edit_text("##source", source_, {-1.0f, -below})) compile(editor);
        if (error_.empty()) ImGui::TextDisabled("Ready");
        else ImGui::TextColored(kProblem, "%s", error_.c_str());
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("x y z  sx sy sz  color old frame pi  |  %s", script_functions().c_str());
        ImGui::PopTextWrapPos();
        if (ImGui::Button("Save as...##script")) save(host);
    }
    ImGui::End();
}

}  // namespace vxl
