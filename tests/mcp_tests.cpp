#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <fstream>
#include <random>
#include <set>
#include <sstream>

#include "core/edit_ops.hpp"
#include "core/errors.hpp"
#include "core/paths.hpp"
#include "core/readers.hpp"
#include "core/render_settings.hpp"
#include "core/tags.hpp"
#include "core/vox_io.hpp"
#include "format/vxlr_io.hpp"
#include "gif_reader.hpp"
#include "mcp/framing.hpp"
#include "mcp/scene_file.hpp"
#include "mcp/schema.hpp"
#include "mcp/server.hpp"
#include "mcp/tools.hpp"
#include "render/image_io.hpp"

using namespace vxl;
using namespace vxl::mcp;
using doctest::Approx;
using doctest::Contains;
namespace fs = std::filesystem;
using Object = Json::Members;
using List = Json::List;

namespace {

// An empty folder that is gone after the test.
struct TempFolder {
    TempFolder() : path(fs::canonical(fs::temp_directory_path()) / ("voxeler_mcp_" + std::to_string(std::random_device{}()))) { fs::create_directory(path); }
    ~TempFolder() { fs::remove_all(path); }
    TempFolder(const TempFolder&) = delete;
    TempFolder& operator=(const TempFolder&) = delete;
    fs::path path;
};

void put(const fs::path& place, const std::string& text) { std::ofstream(place, std::ios::binary) << text; }
std::string content(const fs::path& place) {
    std::ostringstream out;
    out << std::ifstream(place, std::ios::binary).rdbuf();
    return out.str();
}

std::vector<std::byte> from_base64(const std::string& text) {
    static const std::string kSigns = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::vector<std::byte> out;
    uint32_t bits = 0;
    int have = 0;
    for (const char c : text) {
        if (c == '=') break;
        bits = bits << 6 | static_cast<uint32_t>(kSigns.find(c));
        have += 6;
        if (have < 8) continue;
        have -= 8;
        out.push_back(static_cast<std::byte>(bits >> have & 0xff));
    }
    return out;
}

Json asked(Server& server, const Json& message) {
    const auto answer = server.answer(to_text(message));
    REQUIRE(answer);
    CHECK(answer->find('\n') == std::string::npos);
    return parse_json(*answer);
}
Json request(const std::string& method, Json params) { return Object{{"jsonrpc", "2.0"}, {"id", 7}, {"method", method}, {"params", std::move(params)}}; }
Json modern(const std::string& method, Object params = {}, const std::string& version = "2026-07-28") {
    params["_meta"] = Object{{"io.modelcontextprotocol/protocolVersion", version}, {"io.modelcontextprotocol/clientCapabilities", Object{}}};
    return request(method, std::move(params));
}
Json greeting(const std::string& version) { return request("initialize", Object{{"protocolVersion", version}, {"capabilities", Object{}}, {"clientInfo", Object{{"name", "test"}, {"version", "1"}}}}); }
int code_of(const Json& answer) { return answer.at("error").at("code").whole(); }

// An assistant with one folder.
struct Desk {
    TempFolder folder;
    Server server{Folders(std::array{folder.path})};
    std::string scene;

    Json result(const std::string& tool, Object arguments) { return asked(server, modern("tools/call", {{"name", tool}, {"arguments", std::move(arguments)}})).at("result"); }
    Json call(const std::string& tool, Object arguments = {}) {
        const Json r = result(tool, std::move(arguments));
        const std::string& text = r.at("content").list().front().at("text").text();
        INFO(tool, ": ", text);
        REQUIRE_FALSE(r.at("isError").flag());
        return parse_json(text);
    }
    std::string failure(const std::string& tool, Object arguments = {}) {
        const Json r = result(tool, std::move(arguments));
        const std::string& text = r.at("content").list().front().at("text").text();
        INFO(tool, ": ", text);
        CHECK(r.at("isError").flag());
        return text;
    }

    void begin() { scene = call("new_scene").at("scene").text(); }
    Json on(const std::string& tool, Object arguments = {}) {
        arguments["scene"] = scene;
        return call(tool, std::move(arguments));
    }
    std::string failure_on(const std::string& tool, Object arguments = {}) {
        arguments["scene"] = scene;
        return failure(tool, std::move(arguments));
    }
    int add(const std::string& name, Json low, Json size) { return on("add_object", {{"name", name}, {"low", std::move(low)}, {"size", std::move(size)}}).at("objects").list().front().at("id").whole(); }
    // One object of 4 x 3 x 2 voxels with a mark at its low corner.
    int add_block(const std::string& name, const Json& low) {
        const int node = add(name, low, List{4, 3, 2});
        on("run_script", {{"object", node}, {"script", "x + y + z == 0 ? 9 : color"}, {"color", 5}});
        return node;
    }
    Json objects() { return on("read_scene").at("objects"); }
};

Json at_cell(int x, int y, int z) { return List{x, y, z}; }
Json box_step(const std::string& action, Json from, Json to, std::optional<int> color) {
    Json out = Object{{"shape", "box"}, {"action", action}, {"from", std::move(from)}, {"to", std::move(to)}};
    if (color) out.set("color", *color);
    return out;
}

}  // namespace

TEST_CASE("JSON is read and written") {
    const Json v = parse_json(" {\"a\": [1, -2.5, 1e3, true, false, null], \"b\": {\"c\": \"x\\n\\u00e9\\ud83d\\ude00\\\"\"}} ");
    CHECK(v.at("a").list()[0].whole() == 1);
    CHECK(v.at("a").list()[1].number() == -2.5);
    CHECK(v.at("a").list()[2].whole() == 1000);
    CHECK(v.at("b").at("c").text() == "x\n\xc3\xa9\xf0\x9f\x98\x80\"");
    CHECK(parse_json(to_text(v)) == v);
    CHECK(to_text(v).find('\n') == std::string::npos);
    CHECK(to_text(Json(0.1f)) == "0.1");
    CHECK(to_text(Json(kMaxExact)) == "9007199254740991");
    CHECK(to_text(Json(1.0 / 3.0)) == "0.33333333333333331");
}

TEST_CASE("only strict JSON is accepted") {
    for (const char* bad : {"", " ", "{", "[1,]", "{\"a\":1,}", "{a:1}", "'a'", "01", "+1", "1.", ".5", "1e", "-", "NaN", "Infinity", "1e999", "tru", "nulll", "[1] 2", "\"", "\"\\x\"", "\"\\u12\"", "\"\\ud800\"", "\"\\udc00\"", "\"\\ud800\\u0041\"",
                            "\"\n\"", "\"\xff\"", "\"\xc0\x80\"", "\"\xed\xa0\x80\"", "{\"a\":1,\"a\":2}", "// x\n1", "[1 2]", "{\"a\" 1}"}) {
        INFO(bad);
        CHECK_THROWS_AS(parse_json(bad), JsonError);
    }
    CHECK_THROWS_AS(parse_json(std::string("1\0", 2)), JsonError);
    CHECK_THROWS_AS(parse_json(std::string(200, '1')), JsonError);
    CHECK_THROWS_WITH_AS(parse_json("[1, x]"), Contains("at byte 4"), JsonError);
}

TEST_CASE("nesting is limited") {
    const auto nested = [](size_t depth) { return std::string(depth, '[') + std::string(depth, ']'); };
    CHECK_NOTHROW(parse_json(nested(kMaxJsonDepth)));
    CHECK_THROWS_AS(parse_json(nested(kMaxJsonDepth + 2)), JsonError);
    CHECK_THROWS_AS(parse_json(std::string(1 << 20, '[')), JsonError);
}

TEST_CASE("reading JSON as another type is an error") {
    CHECK_THROWS_WITH_AS(Json("a").number(), "expected a number, not text", JsonError);
    CHECK_THROWS_AS(Json(1.5).whole(), JsonError);
    CHECK_THROWS_AS(Json(1e12).whole(), JsonError);
    CHECK_THROWS_AS(Json(List{}).find("a"), JsonError);
    CHECK_THROWS_WITH_AS(Json(Object{}).at("a"), "\"a\" is missing", JsonError);
    CHECK_THROWS_AS(to_text(Json(std::numeric_limits<double>::infinity())), JsonError);
}

TEST_CASE("arguments are checked with the schema") {
    const Json schema = object_schema({{"size", list_schema(whole_schema(1, 9), 2, 3, "")}, {"kind", with_default(choice_schema({"a", "b"}, ""), "a")}, {"name", text_schema(4, "")}, {"lines", lines_schema(9, "")}, {"share", number_schema(0.0, 1.0, "")}, {"on", flag_schema("")}}, {"size"});
    const auto check = [&](const char* text) { return checked(parse_json(text), schema, "tool"); };
    CHECK(check("{\"size\":[1,2]}").at("kind").text() == "a");
    CHECK(check("{\"size\":[1,2],\"kind\":\"b\",\"lines\":\"a\\n\\tb\",\"share\":0.5,\"on\":true}").at("kind").text() == "b");
    for (const auto& [text, message] : std::initializer_list<std::pair<const char*, const char*>>{
             {"{}", "tool needs \"size\""},
             {"{\"size\":[1]}", "tool.size must have 2 to 3 entries, not 1"},
             {"{\"size\":[1,10]}", "tool.size[1] must be from 1 to 9, not 10"},
             {"{\"size\":[1,1.5]}", "tool.size[1] must be a whole number, not 1.5"},
             {"{\"size\":[1,\"2\"]}", "tool.size[1] must be a whole number, not text"},
             {"{\"size\":[1,2],\"kind\":\"c\"}", "tool.kind must be one of: a, b"},
             {"{\"size\":[1,2],\"name\":\"\"}", "tool.name must not be empty"},
             {"{\"size\":[1,2],\"name\":\"abcde\"}", "tool.name is too long. At most 4 bytes"},
             {"{\"size\":[1,2],\"name\":\"a\\nb\"}", "tool.name must not contain control characters"},
             {"{\"size\":[1,2],\"lines\":\"a\\u0000b\"}", "tool.lines must not contain control characters"},
             {"{\"size\":[1,2],\"share\":1.01}", "tool.share must be from 0 to 1, not 1.01"},
             {"{\"size\":[1,2],\"on\":1}", "tool.on must be true or false, not 1"},
             {"{\"size\":[1,2],\"more\":1}", "tool has no \"more\""},
             {"[]", "tool must be an object, not a list"}}) {
        INFO(text);
        CHECK_THROWS_WITH_AS(check(text), message, InvalidArgument);
    }
}

TEST_CASE("clients read a shorter schema, without limits that do not matter to them") {
    const Json schema = object_schema({{"at", list_schema(whole_schema(-(1 << 24), 1 << 24), 3, 3, "[x, y, z]")}, {"steps", list_schema(object_schema({{"name", text_schema(4)}}, {}), 1, 9)}, {"share", with_default(number_schema(0.0, 1.0, "How much"), 1)}}, {"at"});
    CHECK(to_text(told(schema)) == to_text(parse_json(R"({"type":"object","required":["at"],"properties":{
        "at":{"type":"array","description":"[x, y, z]","items":{"type":"integer"}},
        "steps":{"type":"array","maxItems":9,"items":{"type":"object","properties":{"name":{"type":"string"}}}},
        "share":{"type":"number","description":"How much","minimum":0,"maximum":1,"default":1}}})")));
}

TEST_CASE("files are only found inside of the folders") {
    TempFolder t;
    const fs::path in = t.path / "in", other = t.path / "other", out = t.path / "out", twin = t.path / "in side";
    for (const fs::path& p : {in, in / "deep", other, out, twin}) fs::create_directory(p);
    put(out / "secret.vox", "secret");
    fs::create_symlink(out / "secret.vox", in / "link.vox");
    fs::create_symlink(out / "missing.vox", in / "dangling.vox");
    fs::create_directory_symlink(out, in / "way");
    fs::create_symlink(other / "a.vox", in / "to_other.vox");
    fs::create_symlink(in / "loop.vox", in / "loop.vox");
    put(other / "a.vox", "a");
    const Folders folders(std::array{in, other});

    CHECK(folders.place_of("a.vox") == in / "a.vox");
    CHECK(folders.place_of("deep/a.vox") == in / "deep/a.vox");
    CHECK(folders.place_of("deep/../a.vox") == in / "a.vox");
    CHECK(folders.place_of((other / "new.vox").string()) == other / "new.vox");
    CHECK(folders.place_of("../other/a.vox") == other / "a.vox");
    CHECK(folders.place_of("to_other.vox") == other / "a.vox");
    for (const std::string& bad : {std::string("../out/secret.vox"), (out / "secret.vox").string(), std::string("link.vox"), std::string("dangling.vox"), std::string("loop.vox"), std::string("way/secret.vox"), std::string("way/new.vox"), std::string("way/../in/a.vox/../../out/secret.vox"),
                                   std::string("missing/a.vox"), (twin / "a.vox").string(), std::string("/etc/passwd"), std::string("~/a.vox")}) {
        INFO(bad);
        CHECK_THROWS_WITH_AS(folders.place_of(bad), Contains("is not in a folder that is there and may be used"), FileError);
    }
    for (const std::string& bad : {std::string(""), std::string("."), std::string(".."), std::string("deep/"), std::string("deep/.."), std::string("a.vox\0/../../out", 16)}) CHECK_THROWS_AS(folders.place_of(bad), FileError);

    CHECK_THROWS_AS(Folders({}), InvalidArgument);
    CHECK_THROWS_AS(Folders(std::array{t.path / "missing"}), FileError);
    CHECK_THROWS_AS(Folders(std::array{out / "secret.vox"}), FileError);
}

TEST_CASE("only plain files are read, and writing never follows a link") {
    TempFolder t;
    put(t.path / "a", "a");
    put(t.path / "b.tmp", "mine");
    put(t.path / "target", "t");
    fs::create_directory(t.path / "folder");
    fs::create_symlink(t.path / "target", t.path / "c.tmp");
    CHECK_NOTHROW(check_readable(t.path / "a"));
    CHECK_THROWS_AS(check_readable(t.path / "folder"), FileError);
    CHECK_THROWS_AS(check_readable(t.path / "missing"), FileError);

    const auto check = [&](const char* name, bool overwrite, const fs::path& own = {}) { check_writable(std::array{t.path / name}, overwrite, own); };
    CHECK_NOTHROW(check("new", false));
    CHECK_THROWS_WITH_AS(check("a", false), Contains("already there"), FileError);
    CHECK_NOTHROW(check("a", true));
    CHECK_NOTHROW(check("a", false, t.path / "a"));
    CHECK_THROWS_AS(check("b", false, t.path / "b"), FileError);
    CHECK_THROWS_AS(check("folder", true), FileError);
    CHECK_THROWS_WITH_AS(check("c", true), Contains("is a link"), FileError);
}

TEST_CASE("clients that say their version with every request are served without a handshake") {
    Desk d;
    const Json found = asked(d.server, modern("server/discover")).at("result");
    CHECK(found.at("resultType").text() == "complete");
    CHECK(found.at("supportedVersions") == Json(List{"2026-07-28", "2025-11-25", "2025-06-18"}));
    CHECK(found.at("capabilities").find("tools"));
    CHECK(found.at("instructions").text().find(d.folder.path.string()) != std::string::npos);
    CHECK(found.at("_meta").at("io.modelcontextprotocol/serverInfo").at("name").text() == "voxeler");

    const Json listed = asked(d.server, modern("tools/list")).at("result");
    CHECK(listed.at("tools").list().size() == tools().size());
    CHECK(listed.at("ttlMs").whole() > 0);
    CHECK(listed.at("cacheScope").text() == "private");

    const Json unknown = asked(d.server, modern("tools/list", {}, "2031-01-01"));
    CHECK(code_of(unknown) == -32022);
    CHECK(unknown.at("error").at("data").at("requested").text() == "2031-01-01");
    CHECK(unknown.at("error").at("data").at("supported").list().size() == 3);
    CHECK(code_of(asked(d.server, request("tools/list", Object{{"_meta", Object{{"io.modelcontextprotocol/protocolVersion", "2026-07-28"}}}}))) == -32602);
    CHECK(code_of(asked(d.server, modern("ping"))) == -32601);
    CHECK(code_of(asked(d.server, modern("initialize"))) == -32601);
}

TEST_CASE("older clients begin with a handshake") {
    Desk d;
    CHECK(code_of(asked(d.server, request("tools/list", Object{}))) == -32602);
    CHECK(asked(d.server, request("ping", Object{})).at("result") == Json(Object{}));
    CHECK(asked(d.server, greeting("2025-06-18")).at("result").at("protocolVersion").text() == "2025-06-18");
    CHECK(asked(d.server, greeting("2024-01-01")).at("result").at("protocolVersion").text() == "2025-11-25");
    CHECK_FALSE(d.server.answer("{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}"));
    const Json listed = asked(d.server, request("tools/list", Object{})).at("result");
    CHECK(listed.members().size() == 1);
    const Json called = asked(d.server, request("tools/call", Object{{"name", "new_scene"}})).at("result");
    CHECK_FALSE(called.at("isError").flag());
    CHECK_FALSE(called.find("resultType"));
    CHECK(code_of(asked(d.server, request("server/discover", Object{}))) == -32601);
}

TEST_CASE("bad messages are answered with the right error") {
    Desk d;
    const auto error_of = [&](const std::string& text) {
        const auto answer = d.server.answer(text);
        REQUIRE(answer);
        return parse_json(*answer);
    };
    CHECK(code_of(error_of("{")) == -32700);
    CHECK_FALSE(error_of("{").find("id"));
    CHECK(code_of(error_of("[]")) == -32600);
    CHECK(code_of(error_of("{\"jsonrpc\":\"2.0\",\"id\":null,\"method\":\"ping\"}")) == -32600);
    CHECK(code_of(error_of("{\"jsonrpc\":\"2.0\",\"id\":1.5,\"method\":\"ping\"}")) == -32600);
    CHECK(code_of(error_of("{\"jsonrpc\":\"1.0\",\"id\":1,\"method\":\"ping\"}")) == -32600);
    CHECK(code_of(error_of("{\"jsonrpc\":\"2.0\",\"id\":1}")) == -32600);
    CHECK(code_of(error_of("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"ping\",\"params\":[]}")) == -32602);
    CHECK(error_of("{\"jsonrpc\":\"2.0\",\"id\":\"x\",\"method\":\"no\"}").at("id").text() == "x");
    CHECK_FALSE(d.server.answer("{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{}}"));
    CHECK_FALSE(d.server.answer("{\"jsonrpc\":\"2.0\",\"method\":\"tools/call\"}"));

    CHECK(code_of(asked(d.server, modern("no/such"))) == -32601);
    const Json unknown = asked(d.server, modern("tools/call", {{"name", "format_disk"}}));
    CHECK(code_of(unknown) == -32602);
    CHECK(unknown.at("error").at("message").text() == "Unknown tool: format_disk");
    CHECK(code_of(asked(d.server, modern("tools/call", {{"name", 1}}))) == -32602);
    CHECK(code_of(asked(d.server, modern("tools/call", {{"name", "undo"}, {"arguments", 1}}))) == -32602);
    CHECK(code_of(asked(d.server, modern("tools/list", {{"cursor", "x"}}))) == -32602);
    CHECK(d.failure("undo") == "undo needs \"scene\"");
}

TEST_CASE("lines are read up to a limit, and the next one is not lost") {
    std::istringstream in("one\n" + std::string(11, 'x') + "\n0123456789\n\nlast");
    CHECK(next_line(in, 10)->text == "one");
    CHECK(next_line(in, 10)->too_long);
    const auto full = next_line(in, 10);
    CHECK_FALSE(full->too_long);
    CHECK(full->text == "0123456789");
    CHECK(next_line(in, 10)->text.empty());
    CHECK(next_line(in, 10)->text == "last");
    CHECK_FALSE(next_line(in, 10));
    CHECK(code_of(parse_json(too_long_answer())) == -32600);
}

TEST_CASE("tools describe themselves") {
    std::set<std::string> names;
    for (const mcp::Tool& t : tools()) {
        INFO(t.name);
        CHECK(names.insert(t.name).second);
        CHECK_FALSE(t.about.empty());
        CHECK(t.input.at("type").text() == "object");
        CHECK_FALSE(t.input.at("additionalProperties").flag());
        CHECK_FALSE((t.only_reads && t.may_destroy));
        for (const Json& name : t.input.at("required").list()) CHECK(t.input.at("properties").find(name.text()));
        // What is filled in must itself be allowed.
        for (const auto& [name, property] : t.input.at("properties").members())
            if (const Json* usual = property.find("default")) CHECK_NOTHROW(checked(*usual, property, name));
    }
    for (const char* name : {"read_scene", "read_palette", "read_voxels"}) CHECK(std::find_if(tools().begin(), tools().end(), [&](const mcp::Tool& t) { return t.name == name; })->only_reads);
}

TEST_CASE("the tools take little room in a conversation") {
    Server server{Folders(std::array{fs::temp_directory_path()})};
    const Json answer = asked(server, modern("tools/list"));
    size_t bytes = 0;
    for (const Json& tool : answer.at("result").at("tools").list()) bytes += tool.at("name").text().size() + tool.at("description").text().size() + to_text(tool.at("inputSchema")).size();
    CHECK(bytes < 20000);
}

TEST_CASE("a scene is made, saved, closed and opened again") {
    const std::string file = "a.vxlr";
    Desk d;
    d.begin();
    CHECK(d.objects().list().empty());
    const int node = d.add_block("Block", at_cell(-3, 2, 0));
    CHECK(d.on("read_scene").at("unsaved").flag());
    CHECK(d.failure_on("save_scene").find("has no file yet") != std::string::npos);
    for (const char* other : {"a.txt", "a.vox"}) CHECK(d.failure_on("save_scene", {{"path", other}}).find("saved as .vxlr") != std::string::npos);
    CHECK(d.on("save_scene", {{"path", file}}).at("file").text() == (d.folder.path / file).string());
    CHECK(content(d.folder.path / file).substr(0, 4) == "VXLR");
    const Json before = d.objects();
    CHECK_FALSE(d.on("read_scene").at("unsaved").flag());
    d.on("close_scene");
    CHECK(d.failure_on("read_scene").find("no scene") != std::string::npos);

    const std::string old = d.scene;
    d.scene = d.call("open_scene", {{"path", file}}).at("scene").text();
    CHECK(d.scene != old);
    CHECK(d.objects() == before);
    CHECK(read_scene(d.folder.path / file).nodes.contains(node));

    CHECK(d.failure("open_scene", {{"path", "missing.vox"}}).find("there is no file") != std::string::npos);
    put(d.folder.path / "bad.vox", "not a scene");
    d.failure("open_scene", {{"path", "bad.vox"}});
    put(d.folder.path / "bad.png", "not a scene");
    CHECK(d.failure("open_scene", {{"path", "bad.png"}}).find("must end in .vxlr or .vox") != std::string::npos);
    CHECK(d.failure("open_scene", {{"path", "/etc/hosts"}}).find("may be used") != std::string::npos);
}

TEST_CASE("a .vox file is imported and exported, and never saved to") {
    Desk d;
    d.begin();
    d.add_block("Block", at_cell(-3, 2, 0));
    const Json made = d.objects();
    CHECK(d.failure_on("export_vox", {{"path", "a.vxlr"}}).find("must end in .vox") != std::string::npos);
    const Json written = d.on("export_vox", {{"path", "a.vox"}});
    CHECK(written.at("file").text() == (d.folder.path / "a.vox").string());
    const std::string bytes = content(d.folder.path / "a.vox");
    CHECK(bytes.substr(0, 4) == "VOX ");
    CHECK(static_cast<size_t>(written.at("bytes").whole()) == bytes.size());
    CHECK(d.failure_on("export_vox", {{"path", "a.vox"}}).find("already there") != std::string::npos);
    // An export saves nothing, and does not become the file of the scene.
    CHECK(d.on("read_scene").at("unsaved").flag());
    CHECK(d.failure_on("save_scene").find("has no file yet") != std::string::npos);
    d.on("save_scene", {{"path", "a.vxlr"}});
    d.on("export_vox", {{"path", "a.vox"}, {"overwrite", true}});
    CHECK(d.on("save_scene").at("file").text() == (d.folder.path / "a.vxlr").string());

    d.scene = d.call("open_scene", {{"path", "a.vox"}}).at("scene").text();
    CHECK(d.objects() == made);
    CHECK_FALSE(d.on("read_scene").at("unsaved").flag());
    CHECK(d.failure_on("save_scene").find("has no file yet") != std::string::npos);
    CHECK(d.failure_on("save_scene", {{"path", "a.vox"}, {"overwrite", true}}).find("export_vox") != std::string::npos);
    CHECK(content(d.folder.path / "a.vox") == bytes);
}

TEST_CASE("a scene keeps its sky image when it is saved in another folder") {
    Desk d;
    std::filesystem::create_directory(d.folder.path / "deep");
    put(d.folder.path / "sky.hdr", "not opened, so it need not be an image");
    Document doc = new_document({1, 1, 1});
    doc.render_objects = with_sky_image(with_render_settings({}, {}), "sky.hdr");
    write_file(d.folder.path / "a.vxlr", write_vxlr(doc));
    d.scene = d.call("open_scene", {{"path", "a.vxlr"}}).at("scene").text();
    d.on("save_scene", {{"path", "deep/b.vxlr"}});
    CHECK(render_settings_from(read_vxlr(read_file(d.folder.path / "deep/b.vxlr")).render_objects).sky_image == "../sky.hdr");
}

TEST_CASE("saving replaces only what is known, unless told to") {
    Desk d;
    d.begin();
    put(d.folder.path / "other.vxlr", "precious");
    const auto paint = [&](int color) { d.on("set_colors", {{"colors", List{Object{{"color", color}, {"rgb", "#010203"}}}}}); };
    CHECK(d.failure_on("save_scene", {{"path", "other.vxlr"}}).find("already there") != std::string::npos);
    CHECK(content(d.folder.path / "other.vxlr") == "precious");
    d.on("save_scene", {{"path", "a.vxlr"}});
    paint(1);
    d.on("save_scene");
    paint(2);
    d.on("save_scene", {{"path", "a.vxlr"}});

    put(d.folder.path / "a.vxlr", "changed by someone else");
    paint(3);
    CHECK(d.failure_on("save_scene").find("changed by someone else") != std::string::npos);
    CHECK(content(d.folder.path / "a.vxlr") == "changed by someone else");
    d.on("save_scene", {{"overwrite", true}});
    CHECK_NOTHROW(read_scene(d.folder.path / "a.vxlr"));
    d.on("save_scene", {{"path", "other.vxlr"}, {"overwrite", true}});
    CHECK_NOTHROW(read_scene(d.folder.path / "other.vxlr"));
    // a.vxlr is not the file of the scene any more.
    paint(4);
    CHECK(d.failure_on("save_scene", {{"path", "a.vxlr"}}).find("already there") != std::string::npos);

    CHECK(d.failure_on("close_scene").find("not saved") != std::string::npos);
    d.on("close_scene", {{"discard_changes", true}});
}

TEST_CASE("only a few scenes can be open") {
    Desk d;
    std::set<std::string> names;
    for (size_t i = 0; i < kMaxScenes; ++i) names.insert(d.call("new_scene").at("scene").text());
    CHECK(names.size() == kMaxScenes);
    CHECK(d.failure("new_scene").find("open already") != std::string::npos);
    d.call("close_scene", {{"scene", *names.begin()}});
    d.call("new_scene");
}

TEST_CASE("voxels are placed, painted and erased where the scene has them") {
    Desk d;
    d.begin();
    const int node = d.add("A", at_cell(10, 20, 30), List{4, 4, 4});
    const Json grown = d.on("edit_voxels", {{"object", node},
                                            {"steps", List{box_step("place", at_cell(10, 20, 30), at_cell(13, 21, 30), 3), box_step("place", at_cell(14, 20, 30), at_cell(15, 20, 30), 4), box_step("paint", at_cell(0, 0, 0), at_cell(10, 90, 90), 7),
                                                           box_step("erase", at_cell(11, 21, 30), at_cell(11, 21, 30), std::nullopt)}}});
    const Json& facts = grown.at("objects").list().front();
    CHECK(facts.at("voxels").whole() == 9);
    CHECK(facts.at("size") == at_cell(6, 4, 4));
    CHECK(facts.at("low") == at_cell(10, 20, 30));
    CHECK(facts.at("filled_size") == at_cell(6, 2, 1));

    const Json read = d.on("read_voxels", {{"from", at_cell(16, 22, 31)}, {"to", at_cell(9, 20, 29)}});
    CHECK(read.at("low") == at_cell(9, 20, 29));
    REQUIRE(read.at("layers").list().size() == 1);
    CHECK(read.at("layers").list()[0].at("z").whole() == 30);
    CHECK(read.at("layers").list()[0].at("rows") == Json(List{".abbbcc.", ".a.bb...", "........"}));
    CHECK(read.at("colors") == Json(Object{{"a", 7}, {"b", 3}, {"c", 4}}));

    // All of it is one step.
    d.on("undo");
    CHECK(d.objects().list().front().at("voxels").whole() == 0);
    CHECK(d.objects().list().front().at("size") == at_cell(4, 4, 4));
    d.on("redo");
    CHECK(d.objects().list().front().at("voxels").whole() == 9);
    CHECK(d.failure_on("redo") == "there is nothing to redo");
}

TEST_CASE("placing replaces colors, and an object also grows down") {
    Desk d;
    d.begin();
    const int node = d.add_block("A", at_cell(0, 0, 0));
    const Json facts = d.on("edit_voxels", {{"object", node}, {"steps", List{box_step("place", at_cell(-2, 0, 0), at_cell(1, 0, 0), 8)}}}).at("objects").list().front();
    CHECK(facts.at("low") == at_cell(-2, 0, 0));
    CHECK(facts.at("size") == at_cell(6, 3, 2));
    CHECK(d.on("read_voxels", {{"from", at_cell(-2, 0, 0)}, {"to", at_cell(3, 1, 0)}}).at("layers").list()[0].at("rows") == Json(List{"aaaabb", "..bbbb"}));
}

TEST_CASE("every shape is drawn") {
    Desk d;
    d.begin();
    const int node = d.add("A", at_cell(0, 0, 0), List{1, 1, 1});
    const auto cells_after = [&](Json step) {
        step.set("action", "place");
        step.set("color", 1);
        d.on("edit_voxels", {{"object", node}, {"steps", List{std::move(step)}}});
        const Json facts = d.objects().list().front();
        d.on("undo");
        return std::pair(facts.at("voxels").whole(), std::pair(facts.at("low"), facts.at("size")));
    };
    CHECK(cells_after(Object{{"shape", "voxels"}, {"cells", List{at_cell(0, 0, 0), at_cell(3, 0, 0), at_cell(3, 0, 0)}}}).first == 2);
    CHECK(cells_after(Object{{"shape", "line"}, {"from", at_cell(0, 0, 0)}, {"to", at_cell(5, 5, 2)}, {"diameter", 1}}).first == 6);
    CHECK(cells_after(Object{{"shape", "line"}, {"from", at_cell(0, 0, 0)}, {"to", at_cell(9, 0, 0)}, {"diameter", 3}}).first == 12 * 9);
    const auto [voxels, box] = cells_after(Object{{"shape", "ball"}, {"center", at_cell(10, 10, 10)}, {"diameter", 2}});
    CHECK(voxels == 8);
    CHECK(box == std::pair(at_cell(0, 0, 0), at_cell(11, 11, 11)));
}

TEST_CASE("steps say what they miss") {
    Desk d;
    d.begin();
    const int node = d.add("A", at_cell(0, 0, 0), List{4, 4, 4});
    const auto failure = [&](Json step) { return d.failure_on("edit_voxels", {{"object", node}, {"steps", List{std::move(step)}}}); };
    CHECK(failure(Object{{"shape", "box"}, {"action", "place"}, {"color", 1}, {"from", at_cell(0, 0, 0)}}) == "a box step needs \"to\"");
    CHECK(failure(Object{{"shape", "ball"}, {"action", "place"}, {"color", 1}, {"center", at_cell(0, 0, 0)}, {"diameter", 2}, {"to", at_cell(0, 0, 0)}}) == "a ball step has no use for \"to\"");
    CHECK(failure(box_step("place", at_cell(0, 0, 0), at_cell(1, 1, 1), std::nullopt)) == "placing and painting need \"color\"");
    CHECK(failure(box_step("erase", at_cell(0, 0, 0), at_cell(1, 1, 1), 1)) == "erasing has no use for \"color\"");
    CHECK(failure(box_step("place", at_cell(0, 0, 0), at_cell(1, 1, 1), 256)).find("edit_voxels.steps[0].color") != std::string::npos);
    CHECK(failure(box_step("place", at_cell(0, 0, 0), at_cell(20000, 0, 0), 1)).find("too large") != std::string::npos);
    CHECK(failure(box_step("place", at_cell(0, 0, 0), at_cell(600, 600, 600), 1)).find("cells") != std::string::npos);
    CHECK(failure(Object{{"shape", "line"}, {"action", "erase"}, {"from", at_cell(0, 0, 0)}, {"to", at_cell(16384, 0, 0)}, {"diameter", 1}}).find("a line can be") != std::string::npos);
    CHECK(d.failure_on("edit_voxels", {{"object", 99}, {"steps", List{box_step("erase", at_cell(0, 0, 0), at_cell(1, 1, 1), std::nullopt)}}}) == "the scene has no object 99");
    CHECK_FALSE(d.on("undo").at("can_undo").flag());  // only the object was added
}

TEST_CASE("a script fills an object or a part of it") {
    Desk d;
    d.begin();
    const int node = d.add("A", at_cell(5, 5, 5), List{4, 4, 4});
    CHECK(d.on("run_script", {{"object", node}, {"script", "half = sz / 2\nz < half ? color : 0"}, {"color", 6}}).at("objects").list().front().at("voxels").whole() == 32);
    CHECK(d.on("run_script", {{"object", node}, {"script", "0"}, {"from", at_cell(5, 5, 5)}, {"to", at_cell(5, 8, 5)}}).at("objects").list().front().at("voxels").whole() == 28);
    CHECK(d.on("read_voxels", {{"from", at_cell(5, 5, 5)}, {"to", at_cell(8, 5, 5)}}).at("layers").list()[0].at("rows") == Json(List{".aaa"}));
    CHECK(d.failure_on("run_script", {{"object", node}, {"script", "z <"}}).find("line 1") != std::string::npos);
    CHECK(d.failure_on("run_script", {{"object", node}, {"script", "0"}, {"from", at_cell(5, 5, 5)}}).find("both") != std::string::npos);
    CHECK(d.failure_on("run_script", {{"object", node}, {"script", "0"}, {"from", at_cell(0, 0, 0)}, {"to", at_cell(1, 1, 1)}}) == "the part is outside of the object");
}

TEST_CASE("objects are moved, turned, named, hidden and tagged in one step") {
    Desk d;
    d.begin();
    const int node = d.add_block("A", at_cell(0, 0, 0));
    const Json facts = d.on("change_objects", {{"objects", List{node}}, {"turn", Object{{"axis", "z"}, {"quarters", 1}}}, {"move", at_cell(0, 0, 7)}, {"name", "Wall"}, {"visible", false}, {"tags", List{"stone", "old"}}}).at("objects").list().front();
    CHECK(facts.at("name").text() == "Wall");
    CHECK_FALSE(facts.at("visible").flag());
    CHECK(facts.at("tags").list().size() == 2);
    CHECK(facts.at("size") == at_cell(3, 4, 2));
    CHECK(facts.at("low").list()[2].whole() == 7);
    // Counterclockwise from above: the mark was low in x and y, and is now high in x.
    const int x = facts.at("low").list()[0].whole(), y = facts.at("low").list()[1].whole();
    CHECK(d.on("read_voxels", {{"object", node}, {"from", at_cell(x, y, 7)}, {"to", at_cell(x + 2, y, 7)}}).at("layers").list()[0].at("rows") == Json(List{"aab"}));
    // Positions stay those of the scene.
    d.on("edit_voxels", {{"object", node}, {"steps", List{box_step("erase", at_cell(x + 2, y, 7), at_cell(x + 2, y, 7), std::nullopt)}}});
    CHECK(d.on("read_voxels", {{"object", node}, {"from", at_cell(x, y, 7)}, {"to", at_cell(x + 2, y, 7)}}).at("layers").list()[0].at("rows") == Json(List{"aa."}));
    d.on("undo");

    CHECK(d.on("change_objects", {{"objects", List{node}}, {"tags", List{"new"}}}).at("objects").list().front().at("tags") == Json(List{"new"}));
    CHECK_FALSE(d.on("change_objects", {{"objects", List{node}}, {"tags", List{}}}).at("objects").list().front().find("tags"));
    d.on("undo");
    d.on("undo");
    d.on("undo");
    const Json back = d.objects().list().front();
    CHECK(back.at("name").text() == "A");
    CHECK(back.at("low") == at_cell(0, 0, 0));
    CHECK(back.at("visible").flag());

    CHECK(d.failure_on("change_objects", {{"objects", List{node}}}).find("say what to change") != std::string::npos);
    CHECK(d.failure_on("change_objects", {{"objects", List{node, node}}, {"visible", true}}).find("named twice") != std::string::npos);
    CHECK(d.failure_on("change_objects", {{"objects", List{0}}, {"visible", true}}) == "the scene has no object 0");
}

TEST_CASE("objects are copied, grouped and deleted") {
    Desk d;
    d.begin();
    const int a = d.add_block("A", at_cell(0, 0, 0));
    const Json copy = d.on("duplicate_objects", {{"objects", List{a}}, {"move", at_cell(10, 0, 0)}}).at("objects").list().front();
    CHECK(copy.at("low") == at_cell(10, 0, 0));
    CHECK_FALSE(copy.find("linked"));
    const Json linked = d.on("duplicate_objects", {{"objects", List{a}}, {"move", at_cell(20, 0, 0)}, {"linked", true}}).at("objects").list().front();
    CHECK(linked.at("linked").flag());
    d.on("edit_voxels", {{"object", linked.at("id")}, {"steps", List{box_step("erase", at_cell(20, 0, 0), at_cell(20, 0, 0), std::nullopt)}}});
    CHECK(d.objects().list()[0].at("voxels").whole() == 23);
    CHECK(d.objects().list()[1].at("voxels").whole() == 24);

    const Json group = d.on("group_objects", {{"objects", List{a, copy.at("id")}}, {"name", "Pair"}}).at("objects").list().front();
    CHECK(group.at("kind").text() == "group");
    CHECK(group.at("size") == at_cell(14, 3, 2));
    const Json listed = d.objects();
    REQUIRE(listed.list().size() == 4);
    for (const Json& o : listed.list())
        if (o.at("id") == Json(a)) CHECK(o.at("in_group") == group.at("id"));
    CHECK(d.failure_on("delete_objects", {{"objects", List{group.at("id"), a}}}).find("already stands for it") != std::string::npos);
    CHECK(d.failure_on("edit_voxels", {{"object", group.at("id")}, {"steps", List{box_step("erase", at_cell(0, 0, 0), at_cell(0, 0, 0), std::nullopt)}}}).find("is a group") != std::string::npos);
    CHECK(d.on("delete_objects", {{"objects", List{group.at("id")}}}).at("objects_and_groups").whole() == 1);
    d.on("undo");
    CHECK(d.objects().list().size() == 4);
}

TEST_CASE("long lists come in parts") {
    Desk d;
    d.begin();
    const int a = d.add_block("A", at_cell(0, 0, 0));
    const auto copy_first = [&](int count) {
        const Json all = d.objects();
        List ids;
        for (int i = 0; i < count; ++i) ids.push_back(all.list()[static_cast<size_t>(i)].at("id"));
        d.on("duplicate_objects", {{"objects", std::move(ids)}, {"move", at_cell(0, 0, 4)}, {"linked", true}});
    };
    for (const int count : {1, 2, 4, 8, 16, 32, 36}) copy_first(count);
    const Json full = d.on("read_scene");
    CHECK(full.at("objects").list().size() == 100);
    CHECK_FALSE(full.find("next_first"));
    d.on("duplicate_objects", {{"objects", List{a}}, {"move", at_cell(9, 0, 0)}});
    const Json first = d.on("read_scene");
    CHECK(first.at("objects_and_groups").whole() == 101);
    CHECK(first.at("objects").list().size() == 100);
    CHECK(first.at("next_first").whole() == 100);
    CHECK(d.on("read_scene", {{"first", 100}}).at("objects").list().size() == 1);
    CHECK(d.on("read_scene", {{"first", 1000000}}).at("objects").list().empty());
}

TEST_CASE("colors and materials are set and read") {
    Desk d;
    d.begin();
    d.add_block("A", at_cell(0, 0, 0));
    d.on("set_colors", {{"colors", List{Object{{"color", 5}, {"rgb", "#C08040"}, {"material", "glass"}, {"roughness", 0.25}}, Object{{"color", 9}, {"material", "light"}}, Object{{"color", 200}, {"rgb", "#000001"}}}}});
    const Json palette = d.on("read_palette");
    REQUIRE(palette.at("rgb_from_color_1").list().size() == 255);
    CHECK(palette.at("rgb_from_color_1").list()[4].text() == "#c08040");
    CHECK(palette.at("rgb_from_color_1").list()[199].text() == "#000001");
    CHECK(palette.at("used") == Json(List{5, 9}));
    REQUIRE(palette.at("not_matte").list().size() == 2);
    const Json glass = palette.at("not_matte").list()[0];
    CHECK(glass.at("material").text() == "glass");
    CHECK(glass.at("roughness").number() == 0.25);
    CHECK_FALSE(glass.find("emission"));

    const auto failure = [&](Json change) { return d.failure_on("set_colors", {{"colors", List{std::move(change)}}}); };
    CHECK(failure(Object{{"color", 5}}) == "say what to change about color 5");
    CHECK(failure(Object{{"color", 5}, {"emission", 1}}) == "color 5 is glass, which has no emission");
    CHECK(failure(Object{{"color", 5}, {"rgb", "red"}}) == "rgb must look like #c08040, not red");
    CHECK(failure(Object{{"color", 5}, {"rgb", "#12345g"}}).find("rgb must look like") != std::string::npos);
    CHECK(failure(Object{{"color", 0}, {"rgb", "#123456"}}).find("must be from 1 to 255") != std::string::npos);
    CHECK(d.on("read_palette") == palette);
    d.on("undo");
    CHECK(d.on("read_palette").at("not_matte").list().empty());
}

TEST_CASE("a picture shows the scene the right way round") {
    Desk d;
    d.begin();
    const int node = d.add("A", at_cell(0, 0, 0), List{8, 8, 8});
    d.on("set_colors", {{"colors", List{Object{{"color", 1}, {"rgb", "#ff0000"}}, Object{{"color", 2}, {"rgb", "#00ff00"}}, Object{{"color", 3}, {"rgb", "#0000ff"}}}}});
    // Red at low x, green at high x, blue above.
    d.on("run_script", {{"object", node}, {"script", "z >= 4 ? 3 : x < 4 ? 1 : 2"}});
    const auto colors = [&](Object arguments) {
        arguments["width"] = 64;
        arguments["height"] = 64;
        arguments["scene"] = d.scene;
        const Json result = d.result("take_picture", std::move(arguments));
        REQUIRE(result.at("content").list().size() == 2);
        const Json& item = result.at("content").list()[1];
        CHECK(item.at("type").text() == "image");
        CHECK(item.at("mimeType").text() == "image/png");
        write_file(d.folder.path / "shown.png", from_base64(item.at("data").text()));
        const Image image = read_image(d.folder.path / "shown.png");
        REQUIRE(image.width == 64);
        REQUIRE(image.height == 64);
        const auto strongest = [&](size_t x, size_t y) {
            const Rgba c = image.pixels[y * 64 + x];
            return c.r > c.g && c.r > c.b ? 'r' : c.g > c.b ? 'g' : 'b';
        };
        return std::string{strongest(24, 40), strongest(40, 40), strongest(24, 24), strongest(40, 24)};
    };
    CHECK(colors({{"yaw", -90}, {"pitch", 0}}) == "rgbb");
    CHECK(colors({{"yaw", 90}, {"pitch", 0}}) == "grbb");
    CHECK(colors({{"yaw", -90}, {"pitch", 0}, {"style", "rendered"}, {"samples", 8}}) == "rgbb");
    CHECK(colors({{"yaw", -90}, {"pitch", 0}, {"object", node}}) == "rgbb");

    CHECK(d.failure_on("take_picture", {{"width", 5000}}).find("must be from 64 to 2048") != std::string::npos);
    CHECK(d.failure_on("take_picture", {{"samples", 5000}}).find("samples") != std::string::npos);
    d.on("change_objects", {{"objects", List{node}}, {"visible", false}});
    CHECK(d.failure_on("take_picture", {{"object", node}}) == "the object is hidden or has no voxels");
}

TEST_CASE("the camera is as close as all voxels fit") {
    VoxelModel voxels({40, 21, 30});
    std::mt19937 random(5);
    for (int i = 0; i < 60; ++i) voxels.set({static_cast<int>(random() % 40), static_cast<int>(random() % 21), static_cast<int>(random() % 30)}, 3);
    const Added two = add_instance(new_document({1, 1, 1}), voxels, {-30, 12, 7});
    const Document doc = turned_nodes(two.doc, std::array{two.node}, 0, quarter_turn(1), {0, 0, 0});
    const std::vector<Instance> instances = flatten(doc, 0);
    const Subject subject = subject_of(doc, instances, std::nullopt);
    REQUIRE(subject.instances.size() == 1);
    // How far the voxels reach from the middle of the picture, where 1 is its edge.
    const auto reach = [&](const Camera& camera, float aspect) {
        const CameraFrame frame = camera_frame(camera, aspect);
        std::array<float, 4> out{};
        bool behind = false;
        const Instance& i = subject.instances.front();
        const VoxelModel& m = model_at(doc, i.model);
        for_each_cell(m.size(), [&](Vec3i p) {
            if (m.at(p) == 0) return;
            for_each_cell({2, 2, 2}, [&](Vec3i corner) {
                const ScreenPoint s = project(frame, to_float(world_cell(i, m.size(), p) + corner));
                behind |= !s.in_front;
                out = {std::max(out[0], s.x), std::max(out[1], -s.x), std::max(out[2], s.y), std::max(out[3], -s.y)};
            });
        });
        CHECK_FALSE(behind);
        return out;
    };
    const auto most = [](const std::array<float, 4>& r) { return *std::max_element(r.begin(), r.end()); };
    for (const float aspect : {0.3f, 1.0f, 2.5f})
        for (const float yaw : {-2.0f, 0.0f, 0.7f})
            for (const float pitch : {-kSteepest, 0.0f, 0.4f, kSteepest}) {
                Camera camera;
                camera.yaw = yaw;
                camera.pitch = pitch;
                INFO(aspect, " ", yaw, " ", pitch);
                const std::array<float, 4> r = reach(close_to({&subject, 1}, camera, aspect), aspect);
                CHECK(most(r) == Approx(0.9).epsilon(0.001));
                // It touches both sides where it is tight.
                CHECK(std::max(std::min(r[0], r[1]), std::min(r[2], r[3])) == Approx(0.9).epsilon(0.001));

                const Vec3f middle = (to_float(subject.box.lo) + to_float(subject.box.hi)) * 0.5f;
                for (const int views : {5, 100}) {
                    const Camera first = close_to({&subject, 1}, camera, aspect, views);
                    float widest = 0.0f;
                    for (int v = 0; v < views; ++v) widest = std::max(widest, most(reach(turned_to(first, middle, first.yaw + 6.2831853f * static_cast<float>(v) / static_cast<float>(views), pitch), aspect)));
                    CHECK(widest == Approx(0.9).epsilon(0.01));
                }
            }
}

TEST_CASE("a picture can show one object only, and be zoomed") {
    Desk d;
    d.begin();
    const int node = d.add_block("A", at_cell(0, 0, 0));
    const auto picture = [&](const std::string& scene, Object more) {
        more.insert({{"scene", scene}, {"width", 64}, {"height", 64}});
        return from_base64(d.result("take_picture", std::move(more)).at("content").list().at(1).at("data").text());
    };
    const auto alone = picture(d.scene, {});
    const int other = d.add_block("B", at_cell(4, 0, 0));
    CHECK(picture(d.scene, {}) != alone);
    CHECK(picture(d.scene, {{"object", node}}) != alone);
    CHECK(picture(d.scene, {{"object", node}, {"only", true}}) == alone);
    d.on("group_objects", {{"objects", List{node, other}}, {"name", "Both"}});
    d.on("change_objects", {{"objects", List{node}}, {"visible", false}});
    const Json before = d.objects();
    CHECK(picture(d.scene, {{"object", node}, {"only", true}}) == alone);
    CHECK(d.objects() == before);
    CHECK(d.failure_on("take_picture", {{"only", true}}) == "\"only\" needs an \"object\"");
    CHECK(d.failure_on("take_picture", {{"zoom", 0}}).find("zoom") != std::string::npos);

    // The middle of a picture twice as large that shows twice as much.
    const auto image = [&](Object more) {
        write_file(d.folder.path / "shown.png", picture(d.scene, std::move(more)));
        return read_image(d.folder.path / "shown.png");
    };
    const Image close = image({}), distant = image({{"width", 128}, {"height", 128}, {"zoom", 0.5}});
    REQUIRE(distant.width == 128);
    int off = 0;
    for (size_t y = 0; y < 64; ++y)
        for (size_t x = 0; x < 64; ++x) off = std::max(off, std::abs(close.pixels[y * 64 + x].r - distant.pixels[(y + 32) * 128 + x + 32].r));
    CHECK(off <= 2);
}

TEST_CASE("a picture is written to a file as well") {
    Desk d;
    d.begin();
    d.add_block("A", at_cell(0, 0, 0));
    const Object small{{"scene", d.scene}, {"width", 64}, {"height", 64}, {"path", "a.png"}};
    const Json result = d.result("take_picture", small);
    REQUIRE(result.at("content").list().size() == 2);
    const std::vector<std::byte> shown = from_base64(result.at("content").list()[1].at("data").text());
    CHECK(read_file(d.folder.path / "a.png") == shown);
    const Json file = parse_json(result.at("content").list()[0].at("text").text()).at("files").list().front();
    CHECK(file.at("file").text() == (d.folder.path / "a.png").string());
    CHECK(file.at("bytes").whole() == static_cast<int>(shown.size()));

    const auto refused = [&](const char* name, const Json& value) {
        Object arguments = small;
        arguments[name] = value;
        return d.failure("take_picture", std::move(arguments));
    };
    CHECK(refused("yaw", 0).find("already there") != std::string::npos);
    CHECK(refused("path", "a.jpg").find("must end in .png") != std::string::npos);
    CHECK(refused("path", "../a.png").find("may be used") != std::string::npos);
    CHECK(read_file(d.folder.path / "a.png") == shown);
    Object again = small;
    again["yaw"] = 0;
    again["overwrite"] = true;
    d.call("take_picture", std::move(again));
    CHECK(read_file(d.folder.path / "a.png") != shown);

    Object quiet = small;
    quiet["show"] = false;
    CHECK(d.failure("take_picture", quiet).find("already there") != std::string::npos);
    quiet["path"] = "b.png";
    CHECK(d.result("take_picture", quiet).at("content").list().size() == 1);
    CHECK(read_file(d.folder.path / "b.png") == shown);
    quiet.erase("path");
    CHECK(d.failure("take_picture", quiet) == "without \"show\" it needs a \"path\"");
}

TEST_CASE("pictures are taken of all files in a folder, and of versions side by side") {
    Desk d;
    for (const char* name : {"before", "before/deep", "before/.hidden", "after", "after/deep"}) fs::create_directory(d.folder.path / name);
    // A red block, and above it a green one that only some have.
    const auto save = [&](const std::string& path, bool taller, const char* look = "studio") {
        d.begin();
        d.on("set_colors", {{"colors", List{Object{{"color", 1}, {"rgb", "#ff0000"}}, Object{{"color", 2}, {"rgb", "#00ff00"}}}}});
        d.on("run_script", {{"object", d.add("A", at_cell(0, 0, 0), List{4, 4, 12})}, {"script", taller ? "z < 4 ? 1 : 2" : "z < 4 ? 1 : 0"}});
        d.on("set_look", {{"look", look}});
        d.on(path.ends_with(".vox") ? "export_vox" : "save_scene", {{"path", path}});
        d.call("close_scene", {{"scene", d.scene}, {"discard_changes", true}});
    };
    save("before/a.vox", false);
    save("before/deep/b.vxlr", false, "night");
    save("before/.hidden/c.vox", false);
    const auto with = [](Object more) {
        more.insert({{"to", "out"}, {"width", 96}, {"height", 64}, {"samples", 4}, {"style", "plain"}});
        return more;
    };
    const auto ended = [&] {
        Json result = d.result("export_progress", {});
        while (parse_json(result.at("content").list().front().at("text").text()).find("seconds_left")) result = d.result("export_progress", {});
        return result;
    };
    const auto facts_of = [](const Json& result) { return parse_json(result.at("content").list().front().at("text").text()); };
    const auto picture = [&](const char* name) { return read_image(d.folder.path / "out" / name); };
    // Left, right, top and bottom of what has this color, in a part of the picture.
    const auto reach = [](const Image& image, int from, int to, const auto& wanted) {
        std::array<int, 4> out{to, -1, image.height, -1};
        for (int y = 0; y < image.height; ++y)
            for (int x = from; x < to; ++x)
                if (wanted(image.at(x, y))) out = {std::min(out[0], x - from), std::max(out[1], x - from), std::min(out[2], y), std::max(out[3], y)};
        return out;
    };
    const auto red = [](Rgba c) { return c.r > 100 && c.g < c.r / 2 && c.b < c.r / 2; };
    const auto green = [](Rgba c) { return c.g > 100 && c.r < c.g / 2 && c.b < c.g / 2; };

    SUBCASE("one folder") {
        d.call("export_pictures", with({{"from", List{"before"}}}));
        const Json result = ended(), facts = facts_of(result);
        CHECK(facts.at("state").text() == "finished");
        CHECK(facts.at("pictures").whole() == 2);
        CHECK(facts.at("done").whole() == 2);
        CHECK(facts.at("files") == Json(List{"a.png", "deep/b.png"}));
        CHECK(picture("a.png").width == 96);
        CHECK(picture("deep/b.png").height == 64);
        CHECK_FALSE(fs::exists(d.folder.path / "out/.hidden"));
        // Small enough to be shown as it is.
        CHECK(from_base64(result.at("content").list().at(1).at("data").text()) == read_file(d.folder.path / "out/_all.png"));
        const int columns = facts.at("sheet_columns").whole();
        CHECK(picture("_all.png").width == 8 + columns * (96 + 8));
        CHECK(d.failure("export_pictures", with({{"from", List{"before"}}})).find("already there") != std::string::npos);
        d.call("export_pictures", with({{"from", List{"before"}}, {"overwrite", true}}));
        CHECK(facts_of(ended()).at("state").text() == "finished");
    }
    SUBCASE("versions side by side, from the same place") {
        save("after/a.vox", true);
        CHECK(d.failure("export_pictures", with({{"from", List{"before", "after"}}})).find("deep/b.vxlr") != std::string::npos);
        CHECK_FALSE(fs::exists(d.folder.path / "out"));
        save("after/deep/b.vxlr", true);
        d.call("export_pictures", with({{"from", List{"before", "after"}}}));
        CHECK(facts_of(ended()).at("pictures").whole() == 4);
        const Image both = picture("a.png");
        REQUIRE(both.width == 192);
        CHECK(reach(both, 0, 96, green)[1] == -1);
        CHECK(reach(both, 96, 192, green)[1] > 0);
        const std::array<int, 4> left = reach(both, 0, 96, red), right = reach(both, 96, 192, red);
        CHECK(left[1] > left[0]);
        // Nothing covers the lower edge and the sides.
        for (const size_t side : {size_t{0}, size_t{1}, size_t{3}}) CHECK(std::abs(left[side] - right[side]) <= 1);
    }
    SUBCASE("in the light of each file, or in the same") {
        const auto corners = [&](Object more) {
            more.insert({{"from", List{"before"}}, {"style", "rendered"}, {"overwrite", true}});
            d.call("export_pictures", with(std::move(more)));
            ended();
            return std::pair(picture("a.png").at(0, 0), picture("deep/b.png").at(0, 0));
        };
        const auto [own_a, own_b] = corners({});
        CHECK(own_a != own_b);
        const auto [same_a, same_b] = corners({{"look", "daylight"}});
        CHECK(std::abs(same_a.b - same_b.b) <= 2);
        CHECK(same_a != own_a);
    }
    SUBCASE("two files of one name") {
        save("before/a.vxlr", true);
        d.call("export_pictures", with({{"from", List{"before"}}}));
        CHECK(facts_of(ended()).at("files") == Json(List{"a.vox.png", "a.vxlr.png", "deep/b.png"}));
    }
    SUBCASE("a file that cannot be read is named, and what was made before stays") {
        put(d.folder.path / "before/b.vox", "nothing");
        d.result("export_pictures", with({{"from", List{"before"}}}));
        CHECK(d.failure("export_progress").find("b.vox") != std::string::npos);
        CHECK(fs::exists(d.folder.path / "out/a.png"));
        CHECK_FALSE(fs::exists(d.folder.path / "out/_all.png"));
    }
    SUBCASE("stopped before the end, with one at a time") {
        Object slow = with({{"from", List{"before"}}, {"style", "rendered"}});
        slow["samples"] = 1024;
        slow["width"] = slow["height"] = 2048;
        d.call("export_pictures", slow);
        CHECK(d.failure("export_pictures", slow).find("being made already") != std::string::npos);
        const Json result = d.result("stop_export", {});
        CHECK(facts_of(result).at("state").text() == "stopped");
        CHECK(result.at("content").list().size() == 1);
        CHECK_FALSE(fs::exists(d.folder.path / "out/_all.png"));
    }
    SUBCASE("what cannot be made is refused at once") {
        CHECK(d.failure("export_pictures", with({{"from", List{"missing"}}})).find("not a folder") != std::string::npos);
        CHECK(d.failure("export_pictures", with({{"from", List{".."}}})).find("not a folder") != std::string::npos);
        CHECK(d.failure("export_pictures", with({{"from", List{"before/a.vox"}}})).find("not a folder") != std::string::npos);
        CHECK(d.failure("export_pictures", with({{"from", List{"after"}}})).find("no .vxlr or .vox files") != std::string::npos);
        CHECK(d.failure("export_pictures", with({{"from", List{}}})).find("1 to 4 entries") != std::string::npos);
        // The folder itself can be named, and a link in the way of the pictures is not followed.
        TempFolder other;
        fs::create_directory(d.folder.path / "out");
        fs::create_directory_symlink(other.path, d.folder.path / "out/before");
        CHECK(d.failure("export_pictures", with({{"from", List{"."}}})).find("may be used") != std::string::npos);
        fs::remove(d.folder.path / "out/before");
        put(d.folder.path / "out/before", "x");
        CHECK(d.failure("export_pictures", with({{"from", List{d.folder.path.string()}}})).find("is a file") != std::string::npos);
        CHECK(fs::is_empty(other.path));
    }
}

TEST_CASE("a turntable shows the scene from all around, while other tools go on") {
    Desk d;
    d.begin();
    CHECK(d.failure("export_progress").find("no export was started") != std::string::npos);
    const int node = d.add_block("A", at_cell(0, 0, 0));
    const Object small{{"scene", d.scene}, {"width", 64}, {"height", 64}, {"samples", 4}, {"yaw", 10}};
    const auto with = [&](Object more) {
        more.insert(small.begin(), small.end());
        return more;
    };
    const auto ended = [&] {
        Json facts = d.call("export_progress");
        while (facts.at("state").text() == "working") facts = d.call("export_progress");
        return facts;
    };

    SUBCASE("as numbered pictures") {
        // As wide from each of the four sides, so that single pictures are as close.
        d.on("delete_objects", {{"objects", List{node}}});
        d.on("run_script", {{"object", d.add("Tower", at_cell(0, 0, 0), List{4, 4, 5})}, {"script", "x == 0 ? 9 : y == 0 ? 20 : 5"}});
        d.call("export_turntable", with({{"path", "turn"}, {"pictures", 4}}));
        const Json facts = ended();
        CHECK(facts.at("state").text() == "finished");
        CHECK(facts.at("done").whole() == 4);
        CHECK(facts.at("folder").text() == (d.folder.path / "turn").string());
        CHECK(std::distance(fs::directory_iterator(d.folder.path / "turn"), {}) == 4);
        for (int i = 0; i < 4; ++i) {
            Object same = with({{"path", "one.png"}, {"style", "rendered"}, {"overwrite", true}});
            same["yaw"] = 10 + 90 * i;
            d.call("take_picture", std::move(same));
            const Image turned = read_image(d.folder.path / "turn" / ("000" + std::to_string(i) + ".png")), wanted = read_image(d.folder.path / "one.png");
            int off = 0;
            for (size_t p = 0; p < wanted.pixels.size(); ++p) off = std::max(off, std::abs(turned.pixels[p].g - wanted.pixels[p].g));
            CHECK(off <= 2);
        }
        // The next one does not replace them by accident.
        CHECK(d.failure("export_turntable", with({{"path", "turn"}, {"pictures", 8}})).find("0000.png") != std::string::npos);
        d.call("export_turntable", with({{"path", "turn"}, {"pictures", 5}, {"overwrite", true}}));
        CHECK(ended().at("done").whole() == 5);
    }
    SUBCASE("while the animation plays") {
        CHECK(d.failure("export_turntable", with({{"path", "turn"}, {"animated", true}})) == "nothing is animated there");
        d.on("set_colors", {{"colors", List{Object{{"color", 1}, {"rgb", "#ff0000"}}, Object{{"color", 2}, {"rgb", "#00ff00"}}}}});
        const int tower = d.add("Tower", at_cell(0, 0, 0), List{4, 4, 4});
        d.on("run_script", {{"object", tower}, {"script", "frame + 1"}, {"frames", 2}});
        // Two frames at 8 in a second take 7.5 pictures.
        d.call("export_turntable", with({{"path", "turn"}, {"animated", true}, {"pictures", 5}, {"object", tower}, {"only", true}}));
        const Json facts = ended();
        CHECK(facts.at("state").text() == "finished");
        REQUIRE(facts.at("done").whole() == 7);
        std::string colors;
        for (int i = 0; i < 7; ++i) {
            const Rgba c = read_image(d.folder.path / "turn" / ("000" + std::to_string(i) + ".png")).pixels[32 * 64 + 32];
            colors += c.r > c.g ? 'r' : 'g';
        }
        CHECK(colors == "rrrrggg");
        d.on("animate_objects", {{"objects", List{tower}}, {"keys", List{Object{{"frame", 400}, {"move", at_cell(1, 0, 0)}}}}});
        CHECK(d.failure("export_turntable", with({{"path", "long"}, {"animated", true}})).find("takes 1503 pictures") != std::string::npos);
    }
    SUBCASE("stopped before the end, with one at a time") {
        d.call("export_turntable", with({{"path", "turn"}, {"pictures", 1000}}));
        CHECK(d.failure("export_turntable", with({{"path", "other"}})).find("being made already") != std::string::npos);
        CHECK_FALSE(fs::exists(d.folder.path / "other"));
        d.on("delete_objects", {{"objects", List{node}}});
        CHECK(d.call("export_progress", {{"wait", 0}}).at("state").text() == "working");
        const Json facts = d.call("stop_export");
        CHECK(facts.at("state").text() == "stopped");
        const int done = facts.at("done").whole();
        CHECK(done < 1000);
        CHECK(std::distance(fs::directory_iterator(d.folder.path / "turn"), {}) == done);
        CHECK(d.call("export_progress").at("state").text() == "stopped");
    }
    SUBCASE("the server ends before the work does") { d.call("export_turntable", with({{"path", "turn"}, {"pictures", 1000}})); }
    SUBCASE("as a video") {
        d.call("export_turntable", with({{"path", "turn.mp4"}, {"pictures", 6}}));
        CHECK(ended().at("file").text() == (d.folder.path / "turn.mp4").string());
        CHECK(content(d.folder.path / "turn.mp4").substr(4, 4) == "ftyp");
        CHECK(d.failure("export_turntable", with({{"path", "turn.mp4"}})).find("already there") != std::string::npos);
        d.call("export_turntable", with({{"path", "half.mp4"}, {"pictures", 1000}}));
        d.call("stop_export");
        CHECK(std::distance(fs::directory_iterator(d.folder.path), {}) == 1);
    }
    SUBCASE("as a GIF") {
        d.call("export_turntable", with({{"path", "turn.gif"}, {"pictures", 6}, {"width", 65}}));
        CHECK(ended().at("file").text() == (d.folder.path / "turn.gif").string());
        const ReadGif gif = GifReader(read_file(d.folder.path / "turn.gif")).read();
        CHECK(gif.width == 65);
        CHECK(gif.pictures.size() == 6);
        CHECK(gif.delays == std::vector{3, 4, 3, 3, 4, 3});
        CHECK(gif.pictures[0] != gif.pictures[1]);
        d.call("export_turntable", with({{"path", "half.gif"}, {"pictures", 1000}}));
        d.call("stop_export");
        CHECK(std::distance(fs::directory_iterator(d.folder.path), {}) == 1);
    }
    SUBCASE("what cannot be made is refused at once") {
        CHECK(d.failure("export_turntable", with({{"path", "../turn"}})).find("may be used") != std::string::npos);
        CHECK(d.failure("export_turntable", with({{"path", "turn.webp"}})).find("must end in .mp4 or .gif") != std::string::npos);
        CHECK(d.failure("export_turntable", with({{"path", "missing/turn"}})).find("missing") != std::string::npos);
        put(d.folder.path / "file", "x");
        CHECK(d.failure("export_turntable", with({{"path", "file"}})).find("is a file") != std::string::npos);
        put(d.folder.path / "a.mp4.part", "x");
        CHECK(d.failure("export_turntable", with({{"path", "a.mp4"}})).find("already there") != std::string::npos);
        Object odd = with({{"path", "b.mp4"}});
        odd["width"] = 65;
        CHECK(d.failure("export_turntable", std::move(odd)).find("even") != std::string::npos);
        d.on("change_objects", {{"objects", List{node}}, {"visible", false}});
        CHECK(d.failure("export_turntable", with({{"path", "hidden"}, {"object", node}})) == "the object is hidden or has no voxels");
        // A failure is not in the way of the next one.
        d.call("export_turntable", with({{"path", "next"}, {"pictures", 2}}));
        CHECK(ended().at("state").text() == "finished");
    }
}

TEST_CASE("a look changes the light, and is saved with the scene") {
    Desk d;
    d.begin();
    d.add_block("A", at_cell(0, 0, 0));
    const auto saved = [&] {
        d.on("save_scene", {{"path", "a.vxlr"}});
        return render_settings_from(read_vxlr(read_file(d.folder.path / "a.vxlr")).render_objects);
    };
    const RenderSettings before = saved();
    CHECK(before == usual_settings());
    for (const auto& [name, look] : {std::pair{"studio", Look::Studio}, std::pair{"daylight", Look::Daylight}, std::pair{"sunset", Look::Sunset}, std::pair{"night", Look::Night}}) {
        CHECK(d.on("set_look", {{"look", name}}).at("look").text() == name);
        CHECK(saved() == with_look(before, look));
        d.on("undo");
        CHECK(saved() == before);
    }
    CHECK(d.failure_on("set_look", {{"look", "fog"}}).find("look") != std::string::npos);
}

TEST_CASE("frames that a scene does not have are refused, and nothing changes") {
    Desk d;
    d.begin();
    const int still = d.add_block("A", at_cell(0, 0, 0));
    const Json before = d.on("read_scene");
    CHECK(d.failure_on("change_objects", {{"objects", List{still}}, {"move", at_cell(0, 0, 40)}, {"frame", 10}}) == "the scene has no frame 10. Its last one is 0");
    for (const auto& [tool, arguments] : {std::pair<const char*, Object>{"run_script", {{"object", still}, {"script", "0"}}}, {"edit_voxels", {{"object", still}, {"steps", List{box_step("erase", at_cell(0, 0, 0), at_cell(1, 1, 1), {})}}}},
                                          {"add_object", {{"name", "B"}, {"low", at_cell(0, 0, 0)}, {"size", at_cell(1, 1, 1)}}}, {"duplicate_objects", {{"objects", List{still}}, {"move", at_cell(1, 0, 0)}}},
                                          {"read_scene", {}}, {"take_picture", {}}, {"export_mesh", {{"path", "a.glb"}}}}) {
        Object late = arguments;
        late["frame"] = 1;
        CHECK(d.failure_on(tool, std::move(late)).find("no frame 1.") != std::string::npos);
    }
    CHECK(d.on("read_scene") == before);

    const Added block = add_instance(new_document({1, 1, 1}), VoxelModel({2, 2, 2}), {0, 0, 0});
    write_file(d.folder.path / "moving.vxlr", write_vxlr(with_transform_key(block.doc, block.node, 5)));
    const Json opened = d.call("open_scene", {{"path", "moving.vxlr"}});
    CHECK(opened.at("last_frame").whole() == 5);
    d.scene = opened.at("scene").text();
    const auto low = [&](int frame) {
        const Json listed = d.on("read_scene", {{"frame", frame}}).at("objects");
        return std::find_if(listed.list().begin(), listed.list().end(), [&](const Json& o) { return o.at("id").whole() == block.node; })->at("low");
    };
    const Json start = low(0);
    d.on("change_objects", {{"objects", List{block.node}}, {"move", at_cell(0, 0, 40)}, {"frame", 5}});
    CHECK(low(0) == start);
    CHECK(low(5) != start);
    CHECK(d.failure_on("change_objects", {{"objects", List{block.node}}, {"move", at_cell(0, 0, 1)}, {"frame", 6}}).find("last one is 5") != std::string::npos);
}

TEST_CASE("objects move and turn over time") {
    Desk d;
    d.begin();
    const int block = d.add_block("Block", at_cell(2, 0, 0)), other = d.add_block("Other", at_cell(0, 9, 0));
    const auto low = [&](int node, int frame) {
        const Json listed = d.on("read_scene", {{"frame", frame}}).at("objects");
        return std::find_if(listed.list().begin(), listed.list().end(), [&](const Json& o) { return o.at("id").whole() == node; })->at("low");
    };
    const auto key = [](int frame, Object more) {
        more["frame"] = frame;
        return Json(std::move(more));
    };
    const Json moved = d.on("animate_objects", {{"objects", List{block, other}}, {"keys", List{key(8, {{"move", at_cell(0, 0, 10)}}), key(4, {{"move", at_cell(0, 0, 5)}})}}});
    CHECK(moved.at("last_frame").whole() == 8);
    CHECK(moved.at("objects").list()[0].at("position_keys") == Json(List{0, 4, 8}));
    // Counted from frame 0, not from the key before.
    CHECK(low(block, 3) == at_cell(2, 0, 0));
    CHECK(low(block, 4) == at_cell(2, 0, 5));
    CHECK(low(block, 8) == at_cell(2, 0, 10));
    CHECK(low(other, 8) == at_cell(0, 9, 10));
    CHECK(d.failure_on("animate_objects", {{"objects", List{block}}, {"keys", List{key(4, {}), key(4, {})}}}) == "frame 4 has two keys");
    CHECK(d.failure_on("animate_objects", {{"objects", List{block}}, {"keys", List{key(0, {})}}}).find("frame") != std::string::npos);

    // Other keys take the place of these.
    d.on("animate_objects", {{"objects", List{block}}, {"keys", List{key(2, {{"turn", Object{{"axis", "z"}, {"quarters", 2}}}})}}});
    CHECK(d.on("read_scene").at("last_frame").whole() == 8);
    CHECK(low(block, 8) == at_cell(2, 0, 0));
    d.on("undo");
    CHECK(low(block, 8) == at_cell(2, 0, 10));

    // One more, past the end. The frames before stay.
    d.on("change_objects", {{"objects", List{block}}, {"move", at_cell(1, 0, 0)}, {"frame", 12}, {"new_key", true}});
    CHECK(low(block, 11) == at_cell(2, 0, 10));
    CHECK(low(block, 12) == at_cell(3, 0, 10));
    CHECK(d.failure_on("change_objects", {{"objects", List{block}}, {"name", "X"}, {"frame", 13}, {"new_key", true}}).find("needs a move or a turn") != std::string::npos);
    CHECK(d.failure_on("change_objects", {{"objects", List{block}}, {"move", at_cell(1, 0, 0)}, {"frame", 10000}, {"new_key", true}}).find("no frame 10000") != std::string::npos);
    CHECK(d.on("read_scene").at("last_frame").whole() == 12);

    d.on("delete_keys", {{"objects", List{block}}, {"frame", 12}});
    CHECK(d.on("read_scene").at("last_frame").whole() == 8);
    CHECK(d.failure_on("delete_keys", {{"objects", List{block}}, {"frame", 5}}).find("none of them has a key at frame 5") != std::string::npos);
    d.on("animate_objects", {{"objects", List{block, other}}, {"keys", List{}}});
    CHECK(d.on("read_scene").at("last_frame").whole() == 0);
    CHECK(d.failure_on("delete_keys", {{"objects", List{block}}, {"frame", 0}}).find("the last one of an object stays") != std::string::npos);

    CHECK(d.on("read_scene").at("frames_per_second").whole() == 8);
    CHECK(d.on("set_frame_rate", {{"frames_per_second", 24}}).at("frames_per_second").whole() == 24);
    d.on("save_scene", {{"path", "a.vxlr"}});
    CHECK(d.call("read_scene", {{"scene", d.call("open_scene", {{"path", "a.vxlr"}}).at("scene")}}).at("frames_per_second").whole() == 24);
}

TEST_CASE("parts of a group move with it over time") {
    Desk d;
    d.begin();
    const int body = d.add_block("Body", at_cell(0, 0, 0)), wheel = d.add_block("Wheel", at_cell(10, 0, 0));
    const int car = d.on("group_objects", {{"objects", List{body, wheel}}, {"name", "Car"}}).at("objects").list().front().at("id").whole();
    d.on("animate_objects", {{"objects", List{car}}, {"keys", List{Object{{"frame", 1}, {"move", at_cell(0, 7, 0)}}}}});
    d.on("animate_objects", {{"objects", List{wheel}}, {"keys", List{Object{{"frame", 1}, {"move", at_cell(0, 0, 3)}}}}});
    const Json later = d.on("read_scene", {{"frame", 1}});
    for (const Json& o : later.at("objects").list()) {
        if (o.at("id").whole() == wheel) CHECK(o.at("low") == at_cell(10, 7, 3));
        if (o.at("id").whole() == body) CHECK(o.at("low") == at_cell(0, 7, 0));
    }
}

TEST_CASE("a turn keeps the middle where it is, or a voxel it is given") {
    Desk d;
    d.begin();
    const int rotor = d.add("Rotor", at_cell(3, 4, 5), List{5, 5, 1}), plank = d.add("Plank", at_cell(20, 0, 0), List{4, 3, 1});
    const int rotors = d.on("group_objects", {{"objects", List{rotor}}, {"name", "Rotors"}}).at("objects").list().front().at("id").whole();
    const auto place = [&](int node) {
        const Json listed = d.objects();
        const Json& o = *std::find_if(listed.list().begin(), listed.list().end(), [&](const Json& found) { return found.at("id").whole() == node; });
        return std::pair{o.at("low"), o.at("size")};
    };
    const auto turn = [&](int node, Object how) {
        how.insert({{"axis", "z"}, {"quarters", 1}});
        d.on("change_objects", {{"objects", List{node}}, {"turn", std::move(how)}});
    };
    for (const int node : {rotor, rotors}) {
        const auto before = place(node);
        for (int i = 0; i < 3; ++i) {
            turn(node, {});
            CHECK(place(node) == before);
        }
    }
    const auto before = place(plank);
    turn(plank, {{"quarters", 2}});
    CHECK(place(plank) == before);
    for (int i = 0; i < 4; ++i) turn(plank, {});
    CHECK(place(plank) == before);
    turn(plank, {{"around", at_cell(20, 0, 0)}});
    CHECK(place(plank) == std::pair{at_cell(18, 0, 0), at_cell(3, 4, 1)});
}

TEST_CASE("voxels change over time") {
    Desk d;
    d.begin();
    const int node = d.add("Bar", at_cell(0, 0, 0), List{5, 1, 1});
    const auto row = [&](int frame) { return d.on("read_voxels", {{"from", at_cell(0, 0, 0)}, {"to", at_cell(4, 0, 0)}, {"frame", frame}}).at("layers"); };
    const Json made = d.on("run_script", {{"object", node}, {"script", "x <= frame ? 7 : 0"}, {"frames", 5}});
    CHECK(made.at("last_frame").whole() == 4);
    CHECK(made.at("objects").list()[0].at("voxel_keys") == Json(List{0, 1, 2, 3, 4}));
    const auto text = [&](int frame) { return row(frame).list().at(0).at("rows").list().at(0).text(); };
    CHECK(text(0) == "a....");
    CHECK(text(2) == "aaa..");
    CHECK(text(4) == "aaaaa");
    CHECK(d.failure_on("edit_voxels", {{"object", node}, {"steps", List{box_step("place", at_cell(5, 0, 0), at_cell(5, 0, 0), 3)}}}).find("cannot grow") != std::string::npos);

    d.on("edit_voxels", {{"object", node}, {"steps", List{box_step("erase", at_cell(4, 0, 0), at_cell(4, 0, 0), {})}}, {"frame", 9}, {"new_key", true}});
    CHECK(text(8) == "aaaaa");
    CHECK(text(9) == "aaaa.");
    // A key that is there already is only changed.
    d.on("run_script", {{"object", node}, {"script", "old && x > 0 ? old : 0"}, {"frame", 9}, {"new_key", true}});
    CHECK(text(9) == ".aaa.");
    CHECK(d.on("read_scene").at("objects").list()[0].at("voxel_keys").list().size() == 6);
    d.on("delete_keys", {{"objects", List{node}}, {"frame", 9}});
    CHECK(d.on("read_scene").at("last_frame").whole() == 4);

    CHECK(d.failure_on("run_script", {{"object", node}, {"script", "1"}, {"frames", 2}, {"new_key", true}}).find("leave out new_key") != std::string::npos);
    // Fewer frames leave nothing of the longer animation.
    d.on("run_script", {{"object", node}, {"script", "old"}, {"frames", 1}, {"frame", 2}});
    CHECK(d.on("read_scene").at("last_frame").whole() == 0);
    CHECK(text(0) == "aaa..");
    const int large = d.add("Large", at_cell(0, 0, 0), List{500, 500, 10});
    CHECK(d.failure_on("run_script", {{"object", large}, {"script", "1"}, {"frames", 100}}).find("too many cells for 100 frames") != std::string::npos);
}

TEST_CASE("meshes are exported") {
    Desk d;
    d.begin();
    CHECK(d.failure_on("export_mesh", {{"path", "empty.glb"}}).find("nothing") != std::string::npos);
    d.add_block("A", at_cell(0, 0, 0));
    const auto names = [](const Json& answer) {
        std::vector<std::string> out;
        for (const Json& f : answer.at("files").list()) {
            out.push_back(fs::path(f.at("file").text()).filename().string());
            CHECK(fs::file_size(f.at("file").text()) == static_cast<uintmax_t>(f.at("bytes").whole()));
        }
        return out;
    };
    CHECK(names(d.on("export_mesh", {{"path", "a.glb"}})) == std::vector<std::string>{"a.glb"});
    CHECK(content(d.folder.path / "a.glb").starts_with("glTF"));
    CHECK(names(d.on("export_mesh", {{"path", "a.ply"}})) == std::vector<std::string>{"a.ply"});
    // One object of the scene, also when it is hidden.
    const std::string all = content(d.folder.path / "a.ply");
    const int other = d.add("Other", at_cell(20, 0, 0), List{2, 9, 2});
    d.on("run_script", {{"object", other}, {"script", "7"}});
    d.on("export_mesh", {{"path", "two.ply"}});
    CHECK(content(d.folder.path / "two.ply").size() > all.size());
    d.on("change_objects", {{"objects", List{other}}, {"visible", false}});
    for (const char* tool : {"export_mesh", "export_game"}) {
        const auto made = [&](const char* name, Object more) {
            more["path"] = name;
            d.on(tool, std::move(more));
            return content(d.folder.path / name);
        };
        const std::string shown = made((std::string(tool) + "1.glb").c_str(), {}), hidden = made((std::string(tool) + "2.glb").c_str(), {{"object", other}});
        CHECK(shown != hidden);
    }
    d.on("export_vox", {{"path", "other.vox"}, {"object", other}});
    const Json opened = d.call("open_scene", {{"path", "other.vox"}});
    const Json only = d.call("read_scene", {{"scene", opened.at("scene").text()}}).at("objects");
    REQUIRE(only.list().size() == 1);
    CHECK(only.list().front().at("name").text() == "Other");
    CHECK(only.list().front().at("visible").flag());
    d.on("delete_objects", {{"objects", List{other}}});
    d.on("export_mesh", {{"path", "a.ply"}, {"overwrite", true}});
    CHECK(content(d.folder.path / "a.ply") == all);
    CHECK(names(d.on("export_mesh", {{"path", "a.obj"}})) == std::vector<std::string>{"a.obj", "a.mtl", "a_palette.png"});
    CHECK(content(d.folder.path / "a.obj").find("mtllib a.mtl") != std::string::npos);
    CHECK(names(d.on("export_mesh", {{"path", "round.obj"}, {"rounded", true}})).size() == 3);
    CHECK(d.failure_on("export_mesh", {{"path", "round.glb"}, {"rounded", true}}) == "only .obj files can be rounded");
    CHECK(d.failure_on("export_mesh", {{"path", "a.fbx"}}).find("must end in") != std::string::npos);
    CHECK(d.failure_on("export_mesh", {{"path", "../a.glb"}}).find("may be used") != std::string::npos);

    // Also the files beside it are not replaced.
    fs::remove(d.folder.path / "a.obj");
    CHECK(d.failure_on("export_mesh", {{"path", "a.obj"}}).find("a.mtl") != std::string::npos);
    CHECK_FALSE(fs::exists(d.folder.path / "a.obj"));
    d.on("export_mesh", {{"path", "a.obj"}, {"overwrite", true}});
}

TEST_CASE("models for games are exported") {
    Desk d;
    d.begin();
    d.add_block("A", at_cell(0, 0, 0));
    d.on("set_colors", {{"colors", List{Object{{"color", 9}, {"material", "light"}}}}});
    const Json made = d.on("export_game", {{"path", "a.glb"}, {"levels", 2}});
    CHECK(made.at("files").list().size() == 1);
    REQUIRE(made.at("triangles").list().size() == 2);
    CHECK(made.at("triangles").list()[0].whole() == 12);
    CHECK(d.on("export_game", {{"path", "b.obj"}, {"pivot", "center"}, {"separate_objects", true}}).at("files").list().size() == 4);
    CHECK(fs::exists(d.folder.path / "b_glow.png"));

    CHECK(made.at("frames").whole() == 1);
    d.on("animate_objects", {{"objects", List{d.objects().list()[0].at("id")}}, {"keys", List{Object{{"frame", 3}, {"move", at_cell(0, 0, 4)}}}}});
    for (const bool separate : {false, true}) {
        const Json animated = d.on("export_game", {{"path", "moving.glb"}, {"animated", true}, {"separate_objects", separate}, {"overwrite", true}});
        CHECK(animated.at("frames").whole() == 4);
        CHECK(content(d.folder.path / "moving.glb").find("\"animations\"") != std::string::npos);
    }
    CHECK(d.failure_on("export_game", {{"path", "c.obj"}, {"animated", true}}) == "only .glb files can hold an animation");
    CHECK(d.failure_on("export_game", {{"path", "a.glb"}}).find("already there") != std::string::npos);
    CHECK(d.failure_on("export_game", {{"path", "a.ply"}}).find("must end in") != std::string::npos);
}

TEST_CASE("work that would exhaust the computer is refused") {
    Desk d;
    d.begin();
    const int node = d.add("A", at_cell(0, 0, 0), List{150, 150, 150});
    CHECK(d.failure_on("read_voxels", {{"from", at_cell(0, 0, 0)}, {"to", at_cell(99, 99, 99)}}).find("smaller parts") != std::string::npos);
    CHECK(d.failure_on("read_voxels", {{"from", at_cell(-16777216, -16777216, -16777216)}, {"to", at_cell(16777216, 16777216, 16777216)}}).find("smaller parts") != std::string::npos);
    d.on("run_script", {{"object", node}, {"script", "(x + y + z) % 2 == 0 ? color : 0"}});
    CHECK(d.failure_on("export_mesh", {{"path", "a.glb"}}).find("open sides") != std::string::npos);
    CHECK(d.failure_on("export_game", {{"path", "a.glb"}}).find("open sides") != std::string::npos);
    CHECK_FALSE(fs::exists(d.folder.path / "a.glb"));
}

TEST_CASE("all open scenes together have a limit, and what is refused changes nothing") {
    TempFolder t;
    Workshop workshop(Folders(std::array{t.path}), size_t{1} << 20);
    const auto noise = [](uint8_t color) {
        VoxelModel m({88, 88, 88});
        for_each_cell(m.size(), [&](Vec3i p) { m.set(p, static_cast<uint8_t>(color + p.x % 2)); });
        return m;
    };
    const auto document_of = [](VoxelModel m) { return with_model(new_document(m.size()), 0, std::move(m)); };
    OpenScene& first = workshop.scene(workshop.add(document_of(noise(1)), std::nullopt));
    const Document before = first.editor.document();
    // The same voxels count once.
    const std::string copy = workshop.add(before, std::nullopt);
    CHECK_THROWS_WITH_AS(workshop.add(document_of(noise(3)), std::nullopt), "the scenes together would take more than 1 MB of voxels", InvalidArgument);
    CHECK_THROWS_AS(workshop.apply(first, document_of(noise(3))), InvalidArgument);
    CHECK(same_content(first.editor.document(), before));
    CHECK_FALSE(first.editor.can_undo());
    CHECK_FALSE(first.editor.can_redo());
    workshop.close(copy);
    workshop.apply(first, document_of(noise(3)));
    CHECK(first.editor.can_undo());
}
