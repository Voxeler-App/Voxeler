#pragma once

#include <string>
#include <vector>

#include "json.hpp"

// What the arguments of a tool must look like, as JSON Schema. The limits are written down only here: `checked` enforces them, and clients read those that matter to them.
namespace vxl::mcp {

Json whole_schema(int low, int high, const std::string& about = "");
Json number_schema(double low, double high, const std::string& about = "");
Json text_schema(size_t longest, const std::string& about = "");  // in bytes, not empty and without control characters
Json lines_schema(size_t longest, const std::string& about = "");  // the same, of several lines
Json flag_schema(const std::string& about = "");
Json choice_schema(const std::vector<std::string>& names, const std::string& about = "");
Json list_schema(Json items, size_t least, size_t most, const std::string& about = "");
Json object_schema(Json::Members properties, const std::vector<std::string>& required);
// For a property that may be left out.
Json with_default(Json schema, Json value);

// The value with what was left out filled in. Throws an InvalidArgument that says where something is wrong.
// Understands what the schemas above are made of.
Json checked(const Json& value, const Json& schema, const std::string& place);

// The schema as clients read it. Every conversation of an assistant carries all of it, so it leaves out limits that hardly any call comes near,
// and how long a list is when it can only have one length: its description says what is in it. `checked` explains what it refuses.
Json told(const Json& schema);

}  // namespace vxl::mcp
