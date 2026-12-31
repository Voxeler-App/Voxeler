#pragma once

#include <string>
#include <vector>

#include "json.hpp"
#include "workshop.hpp"

namespace vxl::mcp {

struct Answer {
    Json facts;
    std::vector<std::byte> png = {};  // empty without a picture
};

struct Tool {
    std::string name, title, about;
    Json input;  // schema
    bool only_reads = false;
    bool may_destroy = false;  // what undo cannot bring back
    Answer (*run)(Workshop& workshop, const Json& arguments) = nullptr;  // arguments that were checked with the schema
};

const std::vector<Tool>& tools();

}  // namespace vxl::mcp
