#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <cstdlib>
#include <thread>

#include "core/errors.hpp"
#include "desktop.hpp"

extern char** environ;

namespace vxl::platform {
namespace {

// Runs zenity with an argument list. No shell, so file names cannot be interpreted.
std::optional<std::filesystem::path> run_zenity(std::vector<std::string> arguments) {
    std::array<int, 2> pipe_ends{};
    if (pipe(pipe_ends.data()) != 0) throw FileError("cannot start the file dialog");
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, pipe_ends[1], STDOUT_FILENO);
    posix_spawn_file_actions_addclose(&actions, pipe_ends[0]);
    posix_spawn_file_actions_addclose(&actions, pipe_ends[1]);
    std::vector<char*> argv;
    for (std::string& a : arguments) argv.push_back(a.data());
    argv.push_back(nullptr);
    pid_t child = 0;
    const int failed = posix_spawnp(&child, "zenity", &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    close(pipe_ends[1]);
    if (failed) {
        close(pipe_ends[0]);
        throw FileError("file dialogs need zenity to be installed");
    }
    std::string output;
    std::array<char, 512> chunk{};
    for (ssize_t n = 0; (n = read(pipe_ends[0], chunk.data(), chunk.size())) > 0;) output.append(chunk.data(), static_cast<size_t>(n));
    close(pipe_ends[0]);
    int status = 0;
    waitpid(child, &status, 0);
    while (!output.empty() && output.back() == '\n') output.pop_back();
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0 || output.empty()) return std::nullopt;
    return std::filesystem::path(output);
}

std::string filter(const FileType& type, std::span<const std::string> extensions) {
    std::string text = "--file-filter=" + type.label + " |";
    for (const std::string& e : extensions) text += " *." + e;
    return text;
}

}  // namespace

std::optional<std::filesystem::path> show_open_dialog(const FileType& type) { return run_zenity({"zenity", "--file-selection", filter(type, extensions_of(type))}); }
std::optional<std::filesystem::path> show_folder_dialog() { return run_zenity({"zenity", "--file-selection", "--directory"}); }

std::optional<std::filesystem::path> show_save_dialog(const FileType& type, const std::string& suggested_name) {
    auto path = run_zenity({"zenity", "--file-selection", "--save", "--confirm-overwrite", "--filename=" + suggested_name, filter(type, {&type.extension, 1})});
    if (path && !path->has_extension()) path->replace_extension(type.extension);
    return path;
}

void show_page(const std::string& address) {
    std::string program = "xdg-open", page = address;
    std::array<char*, 3> argv{program.data(), page.data(), nullptr};
    pid_t child = 0;
    if (posix_spawnp(&child, "xdg-open", nullptr, nullptr, argv.data(), environ) != 0) throw FileError("cannot open " + address);
    // It may run for as long as the browser does.
    std::thread([child] { waitpid(child, nullptr, 0); }).detach();
}

std::filesystem::path settings_folder() {
    if (const char* folder = std::getenv("XDG_CONFIG_HOME"); folder && *folder) return folder;
    if (const char* home = std::getenv("HOME"); home && *home) return std::filesystem::path(home) / ".config";
    throw FileError("cannot find the settings folder");
}

std::filesystem::path program_folder() { return std::filesystem::read_symlink("/proc/self/exe").parent_path(); }
std::filesystem::path bundled_renderers() { return program_folder() / "renderers"; }

}  // namespace vxl::platform
