#include "schema.hpp"

#include <algorithm>

#include "core/errors.hpp"

namespace vxl::mcp {
namespace {

Json typed(const char* type, const std::string& about) {
    Json out = Json::Members{{"type", type}};
    if (!about.empty()) out.set("description", about);
    return out;
}

[[noreturn]] void refuse(const std::string& place, const std::string& what) { throw InvalidArgument(place + " " + what); }

void check_number(const Json& value, const Json& schema, const std::string& place) {
    const Json &low = schema.at("minimum"), &high = schema.at("maximum");
    if (value.number() < low.number() || value.number() > high.number()) refuse(place, "must be from " + low.kind() + " to " + high.kind() + ", not " + value.kind());
}

void check_text(const Json& value, const Json& schema, const std::string& place) {
    const std::string& text = value.text();
    if (const Json* names = schema.find("enum")) {
        if (std::find(names->list().begin(), names->list().end(), value) != names->list().end()) return;
        std::string all;
        for (const Json& name : names->list()) all += (all.empty() ? "" : ", ") + name.text();
        refuse(place, "must be one of: " + all);
    }
    const auto longest = static_cast<size_t>(schema.at("maxLength").whole());
    if (text.empty()) refuse(place, "must not be empty");
    if (text.size() > longest) refuse(place, "is too long. At most " + std::to_string(longest) + " bytes");
    const bool lines = schema.find("pattern") == nullptr;
    if (std::any_of(text.begin(), text.end(), [&](char c) { return (static_cast<unsigned char>(c) < 0x20 && !(lines && (c == '\n' || c == '\r' || c == '\t'))) || c == 0x7f; })) refuse(place, "must not contain control characters");
}

Json checked_list(const Json& value, const Json& schema, const std::string& place) {
    const size_t count = value.list().size(), least = static_cast<size_t>(schema.at("minItems").whole()), most = static_cast<size_t>(schema.at("maxItems").whole());
    if (count < least || count > most) refuse(place, "must have " + (least == most ? "" : std::to_string(least) + " to ") + std::to_string(most) + " entries, not " + std::to_string(count));
    Json::List out;
    for (size_t i = 0; i < count; ++i) out.push_back(checked(value.list()[i], schema.at("items"), place + "[" + std::to_string(i) + "]"));
    return out;
}

Json checked_object(const Json& value, const Json& schema, const std::string& place) {
    const Json& properties = schema.at("properties");
    for (const Json& name : schema.at("required").list())
        if (!value.find(name.text())) refuse(place, "needs \"" + name.text() + "\"");
    Json::Members out;
    for (const auto& [name, member] : value.members()) {
        const Json* own = properties.find(name);
        if (!own) refuse(place, "has no \"" + name.substr(0, 100) + "\"");
        out[name] = checked(member, *own, place + "." + name);
    }
    for (const auto& [name, property] : properties.members())
        if (const Json* usual = property.find("default")) out.try_emplace(name, *usual);
    return out;
}

}  // namespace

Json whole_schema(int low, int high, const std::string& about) {
    Json out = number_schema(low, high, about);
    out.set("type", "integer");
    return out;
}
Json number_schema(double low, double high, const std::string& about) {
    Json out = typed("number", about);
    out.set("minimum", low);
    out.set("maximum", high);
    return out;
}
Json lines_schema(size_t longest, const std::string& about) {
    Json out = typed("string", about);
    out.set("minLength", 1);
    out.set("maxLength", longest);
    return out;
}
Json text_schema(size_t longest, const std::string& about) {
    Json out = lines_schema(longest, about);
    out.set("pattern", "^[^\\u0000-\\u001f\\u007f]+$");
    return out;
}
Json flag_schema(const std::string& about) { return typed("boolean", about); }
Json choice_schema(const std::vector<std::string>& names, const std::string& about) {
    Json out = typed("string", about);
    out.set("enum", Json::List(names.begin(), names.end()));
    return out;
}
Json list_schema(Json items, size_t least, size_t most, const std::string& about) {
    Json out = typed("array", about);
    out.set("items", std::move(items));
    out.set("minItems", least);
    out.set("maxItems", most);
    return out;
}
Json object_schema(Json::Members properties, const std::vector<std::string>& required) {
    return Json::Members{{"type", "object"}, {"properties", std::move(properties)}, {"required", Json::List(required.begin(), required.end())}, {"additionalProperties", false}};
}
Json with_default(Json schema, Json value) {
    schema.set("default", std::move(value));
    return schema;
}

Json checked(const Json& value, const Json& schema, const std::string& place) {
    const std::string& type = schema.at("type").text();
    const auto require = [&](bool fits, const char* wanted) {
        if (!fits) refuse(place, std::string("must be ") + wanted + ", not " + value.kind());
    };
    if (type == "object") {
        require(value.is_object(), "an object");
        return checked_object(value, schema, place);
    }
    if (type == "array") {
        require(value.is_list(), "a list");
        return checked_list(value, schema, place);
    }
    if (type == "boolean") {
        require(value.is_flag(), "true or false");
    } else if (type == "string") {
        require(value.is_text(), "text");
        check_text(value, schema, place);
    } else {
        require(type == "integer" ? value.is_whole() : value.is_number(), type == "integer" ? "a whole number" : "a number");
        check_number(value, schema, place);
    }
    return value;
}

Json told(const Json& schema) {
    constexpr double kFar = 1 << 20;
    const auto& all = schema.members();
    const auto matters = [&](const std::string& name) {
        if (name == "minimum" || name == "maximum") return all.at("maximum").number() < kFar;
        if (name == "maxItems") return all.at("minItems") != all.at("maxItems");
        if (name == "required") return !all.at("required").list().empty();
        return name != "minItems" && name != "minLength" && name != "maxLength" && name != "pattern" && name != "additionalProperties";
    };
    Json::Members out;
    for (const auto& [name, value] : all)
        if (matters(name)) out.emplace(name, name == "items" ? told(value) : value);
    if (const Json* properties = schema.find("properties")) {
        Json::Members inner;
        for (const auto& [name, property] : properties->members()) inner.emplace(name, told(property));
        out["properties"] = std::move(inner);
    }
    return out;
}

}  // namespace vxl::mcp
