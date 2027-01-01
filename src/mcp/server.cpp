#include "server.hpp"

#include <algorithm>
#include <array>
#include <span>

#include "schema.hpp"
#include "tools.hpp"

namespace vxl::mcp {
namespace {

constexpr const char* kCurrent = "2026-07-28";                                 // says its version with every request
constexpr std::array<const char*, 2> kWithHandshake{"2025-11-25", "2025-06-18"};  // latest first
constexpr const char* kVersionKey = "io.modelcontextprotocol/protocolVersion";
constexpr size_t kLongestAnswer = size_t{1} << 20;  // of text

enum class Code { ParseError = -32700, InvalidRequest = -32600, MethodNotFound = -32601, InvalidParams = -32602, UnsupportedVersion = -32022 };

struct ProtocolError : std::runtime_error {
    ProtocolError(Code c, const std::string& what, Json more = {}) : std::runtime_error(what), code(c), data(std::move(more)) {}
    Code code;
    Json data;
};

Json server_info() { return Json::Members{{"name", "voxeler"}, {"title", "Voxeler"}, {"version", VOXELER_VERSION}}; }
Json capabilities() { return Json::Members{{"tools", Json::Members{}}}; }

Json supported_versions() {
    Json::List out{kCurrent};
    out.insert(out.end(), kWithHandshake.begin(), kWithHandshake.end());
    return out;
}

// Without an id when it could not be read.
std::string error_message(const std::optional<Json>& id, const ProtocolError& e) {
    Json error = Json::Members{{"code", static_cast<int>(e.code)}, {"message", e.what()}};
    if (e.data != Json()) error.set("data", e.data);
    Json out = Json::Members{{"jsonrpc", "2.0"}, {"error", std::move(error)}};
    if (id) out.set("id", *id);
    return to_text(out);
}

std::string base64(std::span<const std::byte> bytes) {
    constexpr std::string_view kSigns = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    for (size_t i = 0; i < bytes.size(); i += 3) {
        const size_t left = std::min(bytes.size() - i, size_t{3});
        uint32_t three = 0;
        for (size_t k = 0; k < 3; ++k) three = three << 8 | (k < left ? static_cast<uint32_t>(bytes[i + k]) : 0u);
        for (size_t k = 0; k < 4; ++k) out += k <= left ? kSigns[three >> (18 - 6 * k) & 63] : '=';
    }
    return out;
}

Json text_item(const std::string& text) { return Json::Members{{"type", "text"}, {"text", text}}; }

Json tool_facts(const Tool& tool) {
    return Json::Members{{"name", tool.name},
                         {"title", tool.title},
                         {"description", tool.about},
                         {"inputSchema", told(tool.input)},
                         {"annotations", Json::Members{{"readOnlyHint", tool.only_reads}, {"destructiveHint", tool.may_destroy}, {"openWorldHint", false}}}};
}

Json tool_list(const Json& params) {
    if (params.find("cursor")) throw ProtocolError(Code::InvalidParams, "unknown cursor. All tools are on one page");
    Json::List all;
    for (const Tool& tool : tools()) all.push_back(tool_facts(tool));
    return Json::Members{{"tools", std::move(all)}};
}

// Lets the client keep what never changes while the server runs.
Json cacheable(Json result) {
    result.set("ttlMs", 3600000);
    result.set("cacheScope", "private");
    return result;
}

const Json& text_param(const Json& params, const char* name) {
    const Json* v = params.find(name);
    if (!v || !v->is_text()) throw ProtocolError(Code::InvalidParams, std::string("\"") + name + "\" must be text");
    return *v;
}

// Clients that made a handshake do not.
bool says_version(const Json& params) {
    const Json* meta = params.find("_meta");
    if (!meta) return false;
    if (!meta->is_object()) throw ProtocolError(Code::InvalidParams, "\"_meta\" must be an object");
    const Json* version = meta->find(kVersionKey);
    if (!version) return false;
    const Json all = supported_versions(), *abilities = meta->find("io.modelcontextprotocol/clientCapabilities");
    if (!version->is_text()) throw ProtocolError(Code::InvalidParams, "the protocol version must be text");
    if (std::find(all.list().begin(), all.list().end(), *version) == all.list().end()) throw ProtocolError(Code::UnsupportedVersion, "Unsupported protocol version", Json::Members{{"supported", all}, {"requested", *version}});
    if (!abilities || !abilities->is_object()) throw ProtocolError(Code::InvalidParams, "the capabilities of the client are missing");
    return true;
}

ProtocolError unknown_method(const std::string& method) { return ProtocolError(Code::MethodNotFound, "Method not found: " + method.substr(0, 100)); }

}  // namespace

std::string Server::instructions() const {
    return "Voxeler edits voxel scenes: objects made of colored cells, without a window. Start with new_scene or open_scene, and name the scene in every other call. "
           "Positions are whole numbers [x, y, z] in the scene, with z up, and both corners of a box are part of it. Look at the result with take_picture, and keep it with save_scene. "
           "The user can open the saved file in the Voxeler app. For pictures of many files, or of several versions side by side, use export_pictures. "
           "When a tool is missing, say so instead of replacing Voxeler with a program of your own. "
           "Paths are absolute, or start from the first of these folders. Files can only be read and written in them and what is in them: " + workshop_.folders.list();
}

Json Server::call(const Json& params) {
    const std::string& name = text_param(params, "name").text();
    const auto tool = std::find_if(tools().begin(), tools().end(), [&](const Tool& t) { return t.name == name; });
    if (tool == tools().end()) throw ProtocolError(Code::InvalidParams, "Unknown tool: " + name.substr(0, 100));
    const Json *given = params.find("arguments"), none = Json::Members{};
    if (given && !given->is_object()) throw ProtocolError(Code::InvalidParams, "\"arguments\" must be an object");
    // The assistant sees these errors, and can do better the next time.
    try {
        const Answer answer = tool->run(workshop_, checked(given ? *given : none, tool->input, name));
        std::string text = to_text(answer.facts);
        if (text.size() > kLongestAnswer) throw InvalidArgument("the answer is too long. Ask for less at a time");
        Json::List content{text_item(text)};
        if (!answer.png.empty()) content.push_back(Json::Members{{"type", "image"}, {"data", base64(answer.png)}, {"mimeType", "image/png"}});
        return Json::Members{{"content", std::move(content)}, {"isError", false}};
    } catch (const std::exception& e) {
        return Json::Members{{"content", Json::List{text_item(e.what())}}, {"isError", true}};
    }
}

Json Server::result_of(const std::string& method, const Json& params) {
    Json out;
    if (method == "server/discover") out = cacheable(Json::Members{{"supportedVersions", supported_versions()}, {"capabilities", capabilities()}, {"instructions", instructions()}});
    else if (method == "tools/list") out = cacheable(tool_list(params));
    else if (method == "tools/call") out = call(params);
    else throw unknown_method(method);
    out.set("resultType", "complete");
    out.set("_meta", Json::Members{{"io.modelcontextprotocol/serverInfo", server_info()}});
    return out;
}

Json Server::result_of_handshake(const std::string& method, const Json& params) {
    if (method == "ping") return Json::Members{};
    if (method == "initialize") {
        const std::string& wanted = text_param(params, "protocolVersion").text();
        const auto known = std::find(kWithHandshake.begin(), kWithHandshake.end(), wanted);
        greeted_ = true;
        return Json::Members{{"protocolVersion", known == kWithHandshake.end() ? kWithHandshake.front() : *known}, {"capabilities", capabilities()}, {"serverInfo", server_info()}, {"instructions", instructions()}};
    }
    if (!greeted_) throw ProtocolError(Code::InvalidParams, std::string("say the protocol version in \"_meta\", as ") + kCurrent + " asks for, or send \"initialize\" first");
    if (method == "tools/list") return tool_list(params);
    if (method == "tools/call") return call(params);
    throw unknown_method(method);
}

std::optional<std::string> Server::answer(std::string_view message) {
    std::optional<Json> id;
    try {
        const Json request = [&] {
            try {
                return parse_json(message);
            } catch (const JsonError& e) {
                throw ProtocolError(Code::ParseError, e.what());
            }
        }();
        if (!request.is_object()) throw ProtocolError(Code::InvalidRequest, "a message must be one object");
        // This server asks nothing, so there is nothing to answer either.
        if (!request.find("method") && (request.find("result") || request.find("error"))) return std::nullopt;
        if (const Json* given = request.find("id")) {
            if (!given->is_text() && !given->is_whole()) throw ProtocolError(Code::InvalidRequest, "\"id\" must be text or a whole number");
            id = *given;
        }
        const Json *version = request.find("jsonrpc"), *method = request.find("method"), *given = request.find("params");
        if (!version || *version != Json("2.0")) throw ProtocolError(Code::InvalidRequest, "\"jsonrpc\" must be \"2.0\"");
        if (!method || !method->is_text()) throw ProtocolError(Code::InvalidRequest, "\"method\" must be text");
        if (!id) return std::nullopt;
        if (given && !given->is_object()) throw ProtocolError(Code::InvalidParams, "\"params\" must be an object");
        const Json params = given ? *given : Json(Json::Members{});
        Json result = says_version(params) ? result_of(method->text(), params) : result_of_handshake(method->text(), params);
        return to_text(Json::Members{{"jsonrpc", "2.0"}, {"id", *id}, {"result", std::move(result)}});
    } catch (const ProtocolError& e) {
        return error_message(id, e);
    }
}

std::optional<Line> next_line(std::istream& in, size_t longest) {
    constexpr int kEnd = std::char_traits<char>::eof();
    std::streambuf& from = *in.rdbuf();
    Line out;
    int c = from.sbumpc();
    if (c == kEnd) return std::nullopt;
    for (; c != kEnd && c != '\n'; c = from.sbumpc()) {
        if (out.too_long) continue;
        if (out.text.size() == longest) out = {{}, true};
        else out.text += static_cast<char>(c);
    }
    return out;
}

std::string too_long_answer() { return error_message(std::nullopt, {Code::InvalidRequest, "the message is longer than " + std::to_string(kLongestMessage) + " bytes"}); }

}  // namespace vxl::mcp
