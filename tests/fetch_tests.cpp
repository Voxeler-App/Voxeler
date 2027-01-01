#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <algorithm>
#include <chrono>
#include <iostream>
#include <map>
#include <thread>

#include "app/windows_fetch.hpp"
#include "core/errors.hpp"
#include "core/paths.hpp"
#include "core/sha256.hpp"
#include "core/vox_io.hpp"
#include "platform/program.hpp"

using namespace vxl;

namespace {

using Clock = std::chrono::steady_clock;
using Arguments = std::vector<std::string>;

class Finished final : public platform::Program {
public:
    explicit Finished(int code, std::string output = {}) : code_(code), output_(std::move(output)) {}
    std::string take_output() override { return std::exchange(output_, {}); }
    std::optional<int> exit_code() const override { return code_; }

private:
    std::optional<int> code_;
    std::string output_;
};

class Endless final : public platform::Program {
public:
    std::string take_output() override { return {}; }
    std::optional<int> exit_code() const override { return {}; }
};

std::string after(const Arguments& arguments, const std::string& option) { return *std::next(std::find(arguments.begin(), arguments.end(), option)); }

void put(const std::filesystem::path& file) {
    std::filesystem::create_directories(file.parent_path());
    write_text(file, "x");
}

std::string checksum_of(std::string_view text) {
    Sha256 sum;
    sum.add(std::as_bytes(std::span(text)));
    return sum.finish();
}

// Stands in for the internet and the programs of Windows.
struct Stage {
    Stage() {
        std::filesystem::remove_all(folder);
        std::filesystem::create_directories(folder);
    }
    ~Stage() { std::filesystem::remove_all(folder); }
    Stage(const Stage&) = delete;
    Stage& operator=(const Stage&) = delete;

    RendererPart part(const std::string& name, const std::vector<std::string>& files) {
        std::string list;
        for (const std::string& file : files) {
            served[file] = "what is in " + file;
            list += name + " " + std::to_string(served[file].size()) + " " + checksum_of(served[file]) + " https://files.example/a/" + file + "\n";
        }
        return parts_in(list).front();
    }

    std::unique_ptr<platform::Program> start(const Arguments& arguments) {
        commands.push_back(arguments);
        if (arguments.front() == "curl.exe") {
            const std::string& address = arguments.back();
            write_text(from_utf8(after(arguments, "--output")), served.at(address.substr(address.rfind('/') + 1)));
            return std::make_unique<Finished>(0);
        }
        if (arguments.front() == "tar.exe") {
            const std::filesystem::path made = from_utf8(after(arguments, "-C"));
            for (const char* file : {"python.exe", "Lib/os.py", "Lib/idlelib/idle.py", "Lib/site-packages/pip/main.py", "tcl/init.tcl", "DLLs/tk86t.dll", "DLLs/_ssl.pyd"}) put(made / file);
            return std::make_unique<Finished>(0);
        }
        if (!std::filesystem::exists(from_utf8(arguments.front()))) return std::make_unique<Finished>(1, "no Python");
        if (after(arguments, "-m") == "zipfile")
            for (const char* file : {"bpy/__init__.pyd", "bpy/5.3/datafiles/fonts/a.ttf", "bpy/5.3/datafiles/assets/b.blend", "bpy/5.3/python/lib/site-packages/pxr/c.py", "pyluxcoretest/d.py"}) put(from_utf8(arguments.back()) / file);
        return std::make_unique<Finished>(0);
    }

    // Runs until the end. Throws what the download throws.
    void fetch(const RendererPart& part, const WindowsFetch::Start& start) const {
        WindowsFetch fetch(start, part, folder);
        while (!fetch.update()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    void fetch(const RendererPart& wanted) {
        fetch(wanted, [this](const Arguments& arguments) { return start(arguments); });
    }
    std::string complaint(const RendererPart& part, const WindowsFetch::Start& start) const {
        try {
            fetch(part, start);
        } catch (const ProgramError& e) {
            return e.what();
        }
        return {};
    }
    std::vector<std::string> left() const {
        std::vector<std::string> out;
        for (const auto& entry : std::filesystem::directory_iterator(folder)) out.push_back(to_utf8(entry.path().filename()));
        std::sort(out.begin(), out.end());
        return out;
    }

    const std::filesystem::path folder = std::filesystem::temp_directory_path() / from_utf8("voxeler fetch t\u00e9st");
    std::map<std::string, std::string> served;
    std::vector<Arguments> commands;
};

const std::vector<std::string> kNothing, kOnlyPython{"python"};

}  // namespace

TEST_CASE("a part is downloaded, unpacked and cleaned") {
    Stage stage;
    const RendererPart python = stage.part("python", {"cpython-3.13+1.tar.gz", "numpy.whl"}), cycles = stage.part("cycles", {"bpy.whl"});
    stage.fetch(python);
    CHECK(stage.commands.size() == 5);
    CHECK(has_part(stage.folder, python));
    CHECK(std::filesystem::exists(stage.folder / "python/python.exe"));
    CHECK(std::filesystem::exists(stage.folder / "python/Lib/os.py"));
    CHECK(std::filesystem::exists(stage.folder / "python/Lib/site-packages/bpy/__init__.pyd"));
    CHECK(std::filesystem::exists(stage.folder / "python/DLLs/_ssl.pyd"));
    for (const char* unused : {"Lib/idlelib", "Lib/site-packages/pip", "tcl", "DLLs/tk86t.dll"}) CHECK_FALSE(std::filesystem::exists(stage.folder / "python" / unused));

    stage.fetch(cycles);
    CHECK(has_part(stage.folder, cycles));
    CHECK(std::filesystem::exists(stage.folder / "cycles/bpy/5.3/datafiles/fonts/a.ttf"));
    for (const char* unused : {"bpy/5.3/datafiles/assets", "bpy/5.3/python/lib/site-packages/pxr", "pyluxcoretest"}) CHECK_FALSE(std::filesystem::exists(stage.folder / "cycles" / unused));
    CHECK(stage.left() == std::vector<std::string>{"cycles", "python"});
}

TEST_CASE("a file that is not the expected one is thrown away") {
    Stage stage;
    const RendererPart python = stage.part("python", {"cpython.tar.gz"});
    std::string& served = stage.served["cpython.tar.gz"];
    served.back() = '!';
    const auto start = [&](const Arguments& arguments) { return stage.start(arguments); };
    CHECK(stage.complaint(python, start) == "cpython.tar.gz is not the file Voxeler was tested with, so it was thrown away.");
    CHECK(stage.commands.size() == 1);
    served.pop_back();
    CHECK(stage.complaint(python, start).starts_with("The download from files.example failed."));
    CHECK(stage.left() == kNothing);
}

TEST_CASE("a failed download says why, and keeps what was there") {
    Stage stage;
    const RendererPart python = stage.part("python", {"cpython.tar.gz"}), newer = stage.part("python", {"cpython-2.tar.gz"});
    stage.fetch(python);
    CHECK(stage.complaint(newer, [](const Arguments&) { return std::make_unique<Finished>(7, "curl: (7) no route"); }) == "The download from files.example failed. Check the connection and try again.\ncurl: (7) no route");
    const std::string words = stage.complaint(newer, [&](const Arguments& arguments) -> std::unique_ptr<platform::Program> {
        if (arguments.front() == "tar.exe") return std::make_unique<Finished>(1, "disk full");
        return stage.start(arguments);
    });
    CHECK(words == "What was downloaded could not be unpacked.\ndisk full");
    CHECK(has_part(stage.folder, python));
    CHECK(stage.left() == kOnlyPython);
    stage.fetch(newer);
    CHECK(has_part(stage.folder, newer));
    CHECK(stage.left() == kOnlyPython);
}

TEST_CASE("a download tells how far it is, and can be stopped") {
    Stage stage;
    const RendererPart python = stage.part("python", {"cpython.tar.gz", "numpy.whl"});
    const auto begin = Clock::now();
    {
        // The second file never ends.
        WindowsFetch fetch([&](const Arguments& arguments) -> std::unique_ptr<platform::Program> {
            if (arguments.back().ends_with("numpy.whl")) return std::make_unique<Endless>();
            return stage.start(arguments); }, python, stage.folder);
        const float first = static_cast<float>(stage.served["cpython.tar.gz"].size()) / static_cast<float>(python.bytes);
        while (fetch.progress().done < first * 0.99f && Clock::now() - begin < std::chrono::seconds(5)) std::this_thread::yield();
        CHECK(fetch.progress().done == doctest::Approx(first));
        CHECK_FALSE(fetch.update());
        CHECK(stage.left() == std::vector<std::string>{"python.part"});
    }
    CHECK(Clock::now() - begin < std::chrono::seconds(5));
    CHECK(stage.left() == kNothing);
}

TEST_CASE("the real curl reports a server that does not answer, and refuses what is not encrypted") {
    const Stage stage;
    const auto start = [](Arguments arguments) {
#ifndef _WIN32
        arguments.front() = "/usr/bin/curl";
#endif
        return platform::start_program(arguments, {});
    };
    for (const std::string scheme : {"https", "http"}) {
        const RendererPart part = parts_in("python 10 aa " + scheme + "://127.0.0.1:1/p.tar.gz\n").front();
        const std::string words = stage.complaint(part, start);
        CAPTURE(words);
        CHECK(words.starts_with("The download from 127.0.0.1:1 failed. Check the connection and try again."));
        CHECK(words.find("curl: (") != std::string::npos);
        CHECK(stage.left() == kNothing);
    }
}

#ifdef _WIN32
TEST_CASE("the real files arrive and start" * doctest::skip()) {
    const std::filesystem::path folder = std::filesystem::current_path() / from_utf8("renderers of Zo\u00e9");
    const auto start = [](const Arguments& arguments) { return platform::start_program(arguments, {}); };
    for (const RendererPart& part : parts_in(renderer_lists()[2])) {
        CAPTURE(part.name);
        const auto begin = Clock::now();
        WindowsFetch fetch(start, part, folder);
        while (!fetch.update()) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        CHECK(has_part(folder, part));
        size_t longest = 0;
        uint64_t bytes = 0;
        for (const auto& entry : std::filesystem::recursive_directory_iterator(folder / part.name)) {
            longest = std::max(longest, entry.path().wstring().size() - folder.wstring().size());
            if (entry.is_regular_file()) bytes += entry.file_size();
        }
        std::cout << part.name << ": " << std::chrono::duration<double>(Clock::now() - begin).count() << " s, " << bytes / 1000000 << " MB, longest path below the folder " << longest << "\n";
    }
    for (const auto& [part, name] : {std::pair("python", "numpy"), std::pair("cycles", "bpy"), std::pair("luxcore", "pyluxcore")}) {
        const auto program = start({to_utf8(folder / "python/python.exe"), "-E", "-s", "-B", "-c", "import sys; sys.path.insert(0, sys.argv[1]); import " + std::string(name) + "; print('loaded', " + name + ".__name__)", to_utf8(folder / part)});
        std::string words;
        while (!program->exit_code()) {
            words += program->take_output();
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        words += program->take_output();
        std::cout << words;
        CHECK(*program->exit_code() == 0);
        CHECK(words.find("loaded " + std::string(name)) != std::string::npos);
    }
}
#endif
