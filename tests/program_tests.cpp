#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <unistd.h>

#include <atomic>
#include <chrono>
#include <thread>

#include "core/errors.hpp"
#include "core/vox_io.hpp"
#include "platform/program.hpp"

using namespace vxl;

namespace {

using Clock = std::chrono::steady_clock;

struct Finished {
    std::string output;
    int code = -1;
};
Finished run(const std::vector<std::string>& arguments, const std::filesystem::path& folder = {}) {
    const auto program = platform::start_program(arguments, folder, {});
    Finished out;
    while (!program->exit_code()) {
        out.output += program->take_output();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    out.output += program->take_output();
    out.code = *program->exit_code();
    return out;
}

}  // namespace

TEST_CASE("arguments arrive as they are, whatever they hold") {
    const Finished r = run({"/usr/bin/printf", "[%s]", "a b", "$HOME `date`", "\"quoted\" \\", "", "; rm x"});
    CHECK(r.output == "[a b][$HOME `date`][\"quoted\" \\][][; rm x]");
    CHECK(r.code == 0);
}

TEST_CASE("errors are part of the output, and the exit code is kept") {
    const Finished r = run({"/bin/sh", "-c", "echo one; echo two >&2; exit 7"});
    CHECK(r.output == "one\ntwo\n");
    CHECK(r.code == 7);
    CHECK(run({"/bin/sh", "-c", "kill -9 $$"}).code == 137);
}

TEST_CASE("a program runs in the folder it is given") {
    const std::filesystem::path folder = std::filesystem::canonical(std::filesystem::temp_directory_path()) / "voxeler \u0416\u0443\u043a";
    std::filesystem::create_directories(folder);
    CHECK(run({"/bin/pwd"}, folder).output == folder.string() + "\n");
    CHECK(run({"/bin/pwd"}).output == std::filesystem::current_path().string() + "\n");
    std::filesystem::remove(folder);
}

TEST_CASE("a program that cannot start is reported") {
    CHECK_THROWS_AS(platform::start_program({"/no/such/program"}, {}, {}), ProgramError);
    CHECK_THROWS_AS(platform::start_program({}, {}, {}), InvalidArgument);
}

TEST_CASE("a program may close its output long before its end") {
    CHECK(run({"/bin/sh", "-c", "exec >&- 2>&-; sleep 0.1; exit 3"}).code == 3);
    const auto start = Clock::now();
    {
        const auto program = platform::start_program({"/bin/sh", "-c", "exec >&- 2>&-; sleep 30"}, {}, {});
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    CHECK(Clock::now() - start < std::chrono::seconds(5));
}

TEST_CASE("dropping a program stops it and what it started") {
    // Some rounds hit the program while it starts another one.
    const auto start = Clock::now();
    for (int round = 0; round < 40; ++round) {
        const std::string mark = "3" + std::to_string(getpid() % 100000) + "." + std::to_string(round);
        std::atomic<int> news = 0;
        const auto program = platform::start_program({"/bin/sh", "-c", "echo ready; sleep " + mark + " & sleep " + mark}, {}, [&] { ++news; });
        std::string output;
        while (output != "ready\n") output += program->take_output();
        while (news == 0) std::this_thread::yield();
        CHECK_FALSE(program->exit_code().has_value());
        std::this_thread::sleep_for(std::chrono::microseconds(100 * round));
    }
    CHECK(run({"/bin/sh", "-c", "ps -axo args | grep \"^sleep 3" + std::to_string(getpid() % 100000) + "\\.\""}).output == "");
    CHECK(Clock::now() - start < std::chrono::seconds(5));
}

TEST_CASE("a download that goes wrong leaves nothing behind") {
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "voxeler_fetch_test";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    // Nobody listens there. The second address is not encrypted, so it is not even asked.
    write_text(folder / "list.txt", "python 10 aa https://127.0.0.1:1/p.tar.gz\ncycles 10 aa http://127.0.0.1:1/c.whl\n");
    // Tools of another kind come first in the path.
    write_text(folder / "wc", "#!/bin/sh\necho File: nonsense\n");
    std::filesystem::permissions(folder / "wc", std::filesystem::perms::owner_all);
    const std::string path = "PATH=" + folder.string() + ":/usr/bin:/bin";
    for (const auto& [part, reason] : {std::pair("python", "The download from 127.0.0.1:1 failed. Check the connection"), std::pair("cycles", "The download from 127.0.0.1:1 failed. Check the connection"), std::pair("unknown", "There is no part called unknown.")}) {
        CAPTURE(part);
        const Finished run_of_it = run({"/usr/bin/env", path, "/bin/sh", FETCH_SCRIPT, (folder / "list.txt").string(), part, (folder / part).string()});
        CHECK(run_of_it.code != 0);
        CHECK(run_of_it.output.find(reason) != std::string::npos);
        CHECK_FALSE(std::filesystem::exists(folder / part));
        CHECK_FALSE(std::filesystem::exists(folder / (std::string(part) + ".part")));
    }
    std::filesystem::remove_all(folder);
}
