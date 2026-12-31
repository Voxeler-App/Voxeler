#pragma once

#include <istream>
#include <optional>
#include <string>
#include <string_view>

#include "json.hpp"
#include "workshop.hpp"

namespace vxl::mcp {

inline constexpr size_t kLongestMessage = size_t{4} << 20;

// Speaks the Model Context Protocol: one JSON-RPC message in, at most one out.
// Serves clients that say their version with every request (2026-07-28), and those that begin with a handshake (before that).
class Server {
public:
    explicit Server(Folders folders) : workshop_(std::move(folders)) {}

    // What to send back, without the end of the line. Nothing for notifications.
    std::optional<std::string> answer(std::string_view message);

private:
    Json result_of(const std::string& method, const Json& params);
    Json result_of_handshake(const std::string& method, const Json& params);
    Json call(const Json& params);
    std::string instructions() const;

    Workshop workshop_;
    bool greeted_ = false;  // a handshake took place
};

struct Line {
    std::string text;
    bool too_long = false;  // the text is left out then
};
// Nothing at the end of the stream.
std::optional<Line> next_line(std::istream& in, size_t longest);
// The answer to a line that was too long.
std::string too_long_answer();

}  // namespace vxl::mcp
