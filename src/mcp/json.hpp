#pragma once

#include <concepts>
#include <cstdint>
#include <functional>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace vxl::mcp {

struct JsonError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

inline constexpr int kMaxJsonDepth = 64;
inline constexpr int64_t kMaxExact = (int64_t{1} << 53) - 1;  // whole numbers up to here survive as double

// One JSON value. Reading it as another type than it has throws a JsonError.
class Json {
public:
    using List = std::vector<Json>;
    using Members = std::map<std::string, Json, std::less<>>;

    Json() = default;  // null
    Json(bool v) : value_(v) {}
    template <std::integral T>
        requires(!std::same_as<T, bool>)
    Json(T v) : value_(static_cast<double>(v)) {}
    Json(double v) : value_(v) {}
    Json(float v);  // in as few digits as the number needs
    Json(const char* v) : value_(std::string(v)) {}
    Json(std::string v) : value_(std::move(v)) {}
    Json(List v) : value_(std::move(v)) {}
    Json(Members v) : value_(std::move(v)) {}

    bool is_flag() const { return std::holds_alternative<bool>(value_); }
    bool is_number() const { return std::holds_alternative<double>(value_); }
    bool is_whole() const;
    bool is_text() const { return std::holds_alternative<std::string>(value_); }
    bool is_list() const { return std::holds_alternative<List>(value_); }
    bool is_object() const { return std::holds_alternative<Members>(value_); }

    bool flag() const { return as<bool>("true or false"); }
    double number() const { return as<double>("a number"); }
    int whole() const;
    const std::string& text() const { return as<std::string>("text"); }
    const List& list() const { return as<List>("a list"); }
    const Members& members() const { return as<Members>("an object"); }

    // A member of an object. Null when it is missing.
    const Json* find(std::string_view name) const;
    const Json& at(std::string_view name) const;
    void set(const std::string& name, Json value);

    std::string kind() const;  // for messages
    template <typename F>
    void visit(const F& f) const {
        std::visit(f, value_);
    }

    // Not defaulted here: that looks into Members while this type is incomplete, and libc++ 19 then moves it in memory byte by byte, which breaks a map.
    friend bool operator==(const Json& a, const Json& b);

private:
    template <typename T>
    const T& as(const char* wanted) const {
        const T* v = std::get_if<T>(&value_);
        if (!v) throw JsonError(std::string("expected ") + wanted + ", not " + kind());
        return *v;
    }

    std::variant<std::nullptr_t, bool, double, std::string, List, Members> value_;
};

// Strict: no comments, no commas at the end, no name twice in an object, only valid UTF-8.
Json parse_json(std::string_view text);
// On one line.
std::string to_text(const Json& value);

}  // namespace vxl::mcp
