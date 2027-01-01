#include "windows_fetch.hpp"

#include <array>
#include <chrono>
#include <thread>

#include "core/errors.hpp"
#include "core/paths.hpp"
#include "core/sha256.hpp"
#include "core/vox_io.hpp"

namespace vxl {
namespace {

// Both are part of Windows 10 and later.
constexpr const char *kCurl = "curl.exe", *kTar = "tar.exe";
constexpr std::chrono::milliseconds kPause{50};
constexpr int kMoves = 100;

// Nothing in these is used to make a picture.
constexpr std::array kUnusedInPython{"include", "libs", "tcl", "Scripts", "Lib/idlelib", "Lib/tkinter", "Lib/turtledemo", "Lib/ensurepip", "Lib/site-packages", "DLLs/_tkinter.pyd", "DLLs/tcl86t.dll", "DLLs/tk86t.dll"};
constexpr std::array kUnusedInLuxCore{"pyluxcoretest", "pyluxcoretools"};
constexpr std::array kUnusedInBlender{"python/lib/site-packages/pxr", "datafiles/assets", "datafiles/studiolights"};

std::string host_of(const std::string& address) {
    const size_t from = address.find("//") + 2;
    return address.substr(from, address.find('/', from) - from);
}

void drop_unused(const std::filesystem::path& made) {
    for (const char* name : kUnusedInLuxCore) std::filesystem::remove_all(made / name);
    if (!std::filesystem::exists(made / "bpy")) return;
    for (const auto& version : std::filesystem::directory_iterator(made / "bpy"))
        if (version.is_directory())
            for (const char* name : kUnusedInBlender) std::filesystem::remove_all(version.path() / name);
}

}  // namespace

WindowsFetch::WindowsFetch(Start start, RendererPart part, std::filesystem::path folder)
    : start_(std::move(start)), part_(std::move(part)), folder_(std::move(folder)), work_folder_(folder_ / (part_.name + ".part")), work_(std::async(std::launch::async, [this] { fetch(); })) {}

WindowsFetch::~WindowsFetch() {
    stop_ = true;
    if (work_.valid()) work_.wait();
    std::error_code ignored;
    std::filesystem::remove_all(work_folder_, ignored);
}

bool WindowsFetch::update() {
    if (!work_.valid()) return true;
    if (work_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
    work_.get();
    return true;
}

OfflineProgress WindowsFetch::progress() const {
    if (unpacking_) return {0.0f, "Unpacking"};
    return {static_cast<float>(static_cast<double>(got_) / static_cast<double>(part_.bytes)), {}};
}

void WindowsFetch::fetch() {
    const std::filesystem::path files = work_folder_ / "files", made = work_folder_ / "made";
    std::filesystem::remove_all(work_folder_);
    std::filesystem::create_directories(files);
    std::filesystem::create_directories(made);
    uint64_t before = 0;
    for (const RendererFile& file : files_in(part_)) {
        download(file, files / file.name(), before);
        before += file.bytes;
    }
    unpacking_ = true;
    unpack(files, made);
    write_text(made / kFilesList, part_.files);
    std::filesystem::remove_all(folder_ / part_.name);
    move_folder(made, folder_ / part_.name);
    std::filesystem::remove_all(work_folder_);
}

void WindowsFetch::download(const RendererFile& file, const std::filesystem::path& to, uint64_t before) {
    const std::string complaint = "The download from " + host_of(file.address) + " failed. Check the connection and try again.";
    const std::string words = run({kCurl, "-q", "--fail", "--silent", "--show-error", "--location", "--proto", "=https", "--tlsv1.2", "--retry", "2", "--connect-timeout", "20", "--speed-limit", "1000", "--speed-time", "60",
                                      "--max-filesize", std::to_string(file.bytes), "--output", to_utf8(to), file.address},
        complaint, [&] {
            std::error_code not_yet;
            const uint64_t size = std::filesystem::file_size(to, not_yet);
            got_ = before + (not_yet ? 0 : size);
        });
    // Some versions of curl report success after a failure when they may retry, so the size counts too.
    std::error_code missing;
    if (std::filesystem::file_size(to, missing) != file.bytes || missing) throw ProgramError(complaint + "\n" + words);
    got_ = before + file.bytes;
    if (sha256_of(to, stop_) != file.checksum) throw ProgramError(file.name() + " is not the file Voxeler was tested with, so it was thrown away.");
}

void WindowsFetch::unpack(const std::filesystem::path& files, const std::filesystem::path& made) {
    const std::string complaint = "What was downloaded could not be unpacked.";
    const bool is_python = part_.name == kPythonPart;
    std::filesystem::path library = made;
    if (is_python) {
        for (const RendererFile& file : files_in(part_))
            if (file.name().ends_with(".tar.gz")) run({kTar, "-xzf", to_utf8(files / file.name()), "-C", to_utf8(made), "--strip-components", "1"}, complaint);
        for (const char* name : kUnusedInPython) std::filesystem::remove_all(made / name);
        library = made / "Lib/site-packages";
        std::filesystem::create_directories(library);
    }
    const std::string python = to_utf8((is_python ? made : folder_ / kPythonPart) / "python.exe");
    for (const RendererFile& file : files_in(part_))
        if (file.name().ends_with(".whl")) run({python, "-E", "-s", "-B", "-m", "zipfile", "-e", to_utf8(files / file.name()), to_utf8(library)}, complaint);
    if (!is_python) drop_unused(made);
    std::filesystem::remove_all(files);
    // The renderers start without writing anything, so they would compile everything each time.
    run({python, "-E", "-s", "-m", "compileall", "-q", "--invalidation-mode", "unchecked-hash", to_utf8(is_python ? made / "Lib" : made)}, complaint);
}

std::string WindowsFetch::run(const std::vector<std::string>& arguments, const std::string& complaint, const std::function<void()>& meanwhile) {
    const std::unique_ptr<platform::Program> program = start_(arguments);
    std::string words;
    for (;;) {
        go_on_unless(stop_);
        // Asked first, so that everything written before the end is read.
        const std::optional<int> code = program->exit_code();
        words += program->take_output();
        if (code && *code != 0) throw ProgramError(complaint + "\n" + words);
        if (code) return words;
        if (meanwhile) meanwhile();
        std::this_thread::sleep_for(kPause);
    }
}

// Virus scanners hold new files open for a moment, and until then Windows refuses to move their folder.
void WindowsFetch::move_folder(const std::filesystem::path& from, const std::filesystem::path& to) {
    std::error_code error;
    for (int i = 0; i < kMoves; ++i) {
        go_on_unless(stop_);
        std::filesystem::rename(from, to, error);
        if (!error) return;
        std::this_thread::sleep_for(kPause * 2);
    }
    throw FileError("cannot move " + to_utf8(from) + " to " + to_utf8(to) + ": " + error.message());
}

}  // namespace vxl
