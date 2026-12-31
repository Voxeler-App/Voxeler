// Usage: mcp_fuzz <rounds> <seed>. Corrupts valid messages at random. The parser must either throw a JsonError or return what survives being written and read again.
// The server must answer each with at most one valid message, whatever it says.
#include <cstdio>
#include <cstdlib>
#include <random>

#include "mcp/server.hpp"

namespace {

using namespace vxl::mcp;

const std::string kMeta = R"("_meta":{"io.modelcontextprotocol/protocolVersion":"2026-07-28","io.modelcontextprotocol/clientCapabilities":{}})";

std::string call(const std::string& tool, const std::string& arguments) {
    return R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":")" + tool + R"(","arguments":)" + arguments + "," + kMeta + "}}";
}

std::vector<std::string> messages(const std::string& scene) {
    const std::string in = R"({"scene":")" + scene + "\",";
    return {R"({"jsonrpc":"2.0","id":"a\u00e9\ud83d\ude00","method":"server/discover","params":{)" + kMeta + "}}",
            R"({"jsonrpc":"2.0","id":-1.5e3,"method":"initialize","params":{"protocolVersion":"2025-11-25","capabilities":{},"clientInfo":{"name":"x","version":"1"}}})",
            R"({"jsonrpc":"2.0","method":"notifications/initialized"})",
            call("read_scene", in + R"("frame":0,"first":0})"),
            call("read_voxels", in + R"("from":[0,0,0],"to":[7,7,7]})"),
            call("edit_voxels", in + R"("object":2,"steps":[{"shape":"box","action":"place","color":3,"from":[0,0,0],"to":[3,3,3]},{"shape":"ball","action":"paint","color":4,"center":[2,2,2],"diameter":3},{"shape":"voxels","action":"erase","cells":[[1,1,1],[2,2,2]]}]})"),
            call("run_script", in + R"("object":2,"script":"a = noise(x / 4, y / 4)\nz < a * 4 ? color : old","color":7})"),
            call("add_object", in + R"("name":"New","low":[0,0,0],"size":[4,4,4]})"),
            call("change_objects", in + R"("objects":[2],"move":[1,0,-1],"turn":{"axis":"x","quarters":1},"name":"A","visible":true,"tags":["t"]})"),
            call("duplicate_objects", in + R"("objects":[2],"move":[5,0,0],"linked":false})"),
            call("set_colors", in + R"("colors":[{"color":3,"rgb":"#102030","material":"glass","roughness":0.5}]})"),
            call("set_look", in + R"("look":"night"})"),
            call("undo", in + R"("scene_":0})")};
}

std::string new_scene(Server& server) {
    const Json answer = parse_json(*server.answer(call("new_scene", "{}")));
    const std::string scene = parse_json(answer.at("result").at("content").list().front().at("text").text()).at("scene").text();
    server.answer(call("add_object", R"({"scene":")" + scene + R"(","name":"A","low":[0,0,0],"size":[8,8,8]})"));
    return scene;
}

void corrupt(std::string& text, std::mt19937& rng) {
    static const std::string kLikely = "{}[]\",:\\0123456789-+.eEtfnu/ \n\xff\xc3\xed";
    const size_t at = rng() % text.size();
    switch (rng() % 5) {
        case 0: text[at] = kLikely[rng() % kLikely.size()]; break;
        case 1: text[at] = static_cast<char>(rng()); break;
        case 2: text.erase(at, 1 + rng() % 8); break;
        case 3: text.insert(at, 1, kLikely[rng() % kLikely.size()]); break;
        default: text.insert(at, text.substr(rng() % text.size(), rng() % 40)); break;
    }
}

}  // namespace

int main(int argc, char** argv) {
    const int rounds = argc > 1 ? std::atoi(argv[1]) : 1000;
    std::mt19937 rng(argc > 2 ? static_cast<unsigned>(std::atoi(argv[2])) : 1u);
    // No message above reads or writes files, and corrupting one does not make it do so. The folder is only named.
    const Folders folders(std::array{std::filesystem::temp_directory_path()});
    int rejected = 0, accepted = 0, failed = 0;
    std::optional<Server> server;
    std::vector<std::string> seeds;
    for (int round = 0; round < rounds; ++round) {
        // Anew from time to time, before copies of copies fill the scene.
        if (round % 200 == 0) seeds = messages(new_scene(server.emplace(folders)));
        std::string text = seeds[rng() % seeds.size()];
        for (unsigned edits = rng() % 4; edits > 0 && !text.empty(); --edits) corrupt(text, rng);
        try {
            const Json value = parse_json(text);
            if (parse_json(to_text(value)) != value) {
                std::printf("round %d: accepted text does not round-trip\n", round);
                return 1;
            }
            ++accepted;
        } catch (const JsonError&) {
            ++rejected;
        }
        const auto answer = server->answer(text);
        if (!answer) continue;
        const Json said = parse_json(*answer);
        if (answer->find('\n') != std::string::npos || (said.find("result") == nullptr) == (said.find("error") == nullptr)) {
            std::printf("round %d: not one valid answer\n", round);
            return 1;
        }
        if (said.find("error") || (said.at("result").find("isError") && said.at("result").at("isError").flag())) ++failed;
    }
    std::printf("fuzz: %d rejected, %d accepted, %d answered with an error\n", rejected, accepted, failed);
    return 0;
}
