#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "mcp/json.hpp"

using namespace vxl::mcp;
namespace fs = std::filesystem;

namespace {

struct TempFolder {
    TempFolder() : path(fs::canonical(fs::temp_directory_path()) / ("voxeler_mcp_run_" + std::to_string(::getpid()))) { fs::create_directory(path); }
    ~TempFolder() { fs::remove_all(path); }
    TempFolder(const TempFolder&) = delete;
    TempFolder& operator=(const TempFolder&) = delete;
    fs::path path;
};

// The real program, with its three streams as pipes.
class Process {
public:
    explicit Process(std::vector<std::string> arguments) {
        std::array<std::array<int, 2>, 3> pipes{};
        for (auto& p : pipes) REQUIRE(::pipe(p.data()) == 0);
        arguments.insert(arguments.begin(), MCP_PROGRAM);
        std::vector<char*> argv;
        for (std::string& a : arguments) argv.push_back(a.data());
        argv.push_back(nullptr);
        child_ = ::fork();
        REQUIRE(child_ >= 0);
        if (child_ == 0) {
            ::dup2(pipes[0][0], 0);
            ::dup2(pipes[1][1], 1);
            ::dup2(pipes[2][1], 2);
            for (const auto& p : pipes)
                for (const int end : p) ::close(end);
            ::execv(argv[0], argv.data());
            ::_exit(127);
        }
        ::close(pipes[0][0]);
        ::close(pipes[1][1]);
        ::close(pipes[2][1]);
        in_ = pipes[0][1];
        out_ = pipes[1][0];
        errors_ = pipes[2][0];
    }
    ~Process() {
        if (child_ > 0) {
            ::kill(child_, SIGKILL);
            ::waitpid(child_, nullptr, 0);
        }
        if (in_ >= 0) ::close(in_);
        ::close(out_);
        ::close(errors_);
    }
    Process(const Process&) = delete;
    Process& operator=(const Process&) = delete;

    void send(const std::string& line) {
        for (size_t at = 0; at < line.size();) {
            const ssize_t n = ::write(in_, line.data() + at, line.size() - at);
            REQUIRE(n > 0);
            at += static_cast<size_t>(n);
        }
    }
    std::string next_line() {
        std::string line;
        for (char c = 0; ::read(out_, &c, 1) == 1 && c != '\n';) line += c;
        return line;
    }
    Json ask(const std::string& message) {
        send(message + "\n");
        return parse_json(next_line());
    }
    // What is left on stdout and stderr, and the exit code.
    struct End {
        std::string out, errors;
        int code = -1;
    };
    End finish() {
        ::close(in_);
        in_ = -1;
        End end{rest(out_), rest(errors_)};
        int status = 0;
        ::waitpid(child_, &status, 0);
        child_ = -1;
        if (WIFEXITED(status)) end.code = WEXITSTATUS(status);
        return end;
    }

private:
    static std::string rest(int from) {
        std::string out;
        std::array<char, 4096> part{};
        for (ssize_t n = 0; (n = ::read(from, part.data(), part.size())) > 0;) out.append(part.data(), static_cast<size_t>(n));
        return out;
    }

    pid_t child_ = -1;
    int in_ = -1, out_ = -1, errors_ = -1;
};

Json call(Process& p, const std::string& tool, Json::Members arguments) {
    return p.ask(to_text(Json::Members{{"jsonrpc", "2.0"}, {"id", tool}, {"method", "tools/call"}, {"params", Json::Members{{"name", tool}, {"arguments", std::move(arguments)}}}})).at("result");
}
Json facts(const Json& result) { return parse_json(result.at("content").list().front().at("text").text()); }

}  // namespace

TEST_CASE("without folders it says how to use it and stops") {
    for (const std::vector<std::string>& arguments : {std::vector<std::string>{}, {"/no/such/folder"}}) {
        Process p(arguments);
        const auto end = p.finish();
        CHECK(end.code == 2);
        CHECK(end.out.empty());
        CHECK(end.errors.find("usage: voxeler_mcp <folder>") != std::string::npos);
    }
}

TEST_CASE("an assistant builds, looks at and saves a scene over pipes") {
    TempFolder t;
    Process p({t.path.string()});
    const Json hello = p.ask(R"({"jsonrpc":"2.0","id":0,"method":"initialize","params":{"protocolVersion":"2025-11-25","capabilities":{},"clientInfo":{"name":"test","version":"1"}}})");
    CHECK(hello.at("result").at("protocolVersion").text() == "2025-11-25");
    // Neither of these is answered.
    p.send("{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}\r\n\n");
    CHECK(p.ask(R"({"jsonrpc":"2.0","id":1,"method":"tools/list"})").at("result").at("tools").list().size() > 10);

    const std::string scene = facts(call(p, "new_scene", {})).at("scene").text();
    const Json object = facts(call(p, "add_object", {{"scene", scene}, {"name", "A"}, {"low", Json::List{0, 0, 0}}, {"size", Json::List{8, 8, 8}}})).at("objects").list().front().at("id");
    call(p, "run_script", {{"scene", scene}, {"object", object}, {"script", "length(x - 4, y - 4, z - 4) < 4 ? color : 0"}});
    const Json picture = call(p, "take_picture", {{"scene", scene}, {"width", 64}, {"height", 64}});
    CHECK(picture.at("content").list().at(1).at("data").text().starts_with("iVBORw0KGgo"));
    CHECK_FALSE(call(p, "save_scene", {{"scene", scene}, {"path", "ball.vxlr"}}).at("isError").flag());
    CHECK(fs::file_size(t.path / "ball.vxlr") > 0);
    CHECK(call(p, "save_scene", {{"scene", scene}, {"path", "../ball.vxlr"}}).at("isError").flag());

    // Work in the background does not hold up the end.
    CHECK_FALSE(call(p, "export_turntable", {{"scene", scene}, {"path", "turn"}, {"pictures", 1000}}).at("isError").flag());
    const auto end = p.finish();
    CHECK(end.code == 0);
    CHECK(end.out.empty());
    INFO(end.errors);
    CHECK_FALSE(fs::exists(t.path / "turn/0999.png"));
    CHECK(end.errors.find("error") == std::string::npos);
}

TEST_CASE("a message that is too long does not end the conversation") {
    TempFolder t;
    Process p({t.path.string()});
    p.send(std::string(5 << 20, ' ') + "\n");
    CHECK(parse_json(p.next_line()).at("error").at("code").whole() == -32600);
    CHECK(p.ask(R"({"jsonrpc":"2.0","id":1,"method":"ping"})").at("id").whole() == 1);
    CHECK(p.finish().code == 0);
}
