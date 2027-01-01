#include "json.hpp"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

#include "core/gltf.hpp"
#include "core/material.hpp"

namespace vxl::mcp {
namespace {

constexpr size_t kLongestNumber = 100;  // reading one of millions of digits can take very long

class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) {}

    Json document() {
        Json out = value(0);
        skip_spaces();
        if (at_ != text_.size()) fail("something follows after the end");
        return out;
    }

private:
    [[noreturn]] void fail(const std::string& what) const { throw JsonError("not valid JSON at byte " + std::to_string(at_) + ": " + what); }

    // 0 at the end. That character is not valid anywhere, so the two need no distinction.
    char peek() const { return at_ < text_.size() ? text_[at_] : '\0'; }
    bool take(char c) {
        if (peek() != c) return false;
        ++at_;
        return true;
    }
    void expect(char c) {
        if (!take(c)) fail(std::string("expected '") + c + "'");
    }
    void skip_spaces() {
        while (peek() == ' ' || peek() == '\t' || peek() == '\n' || peek() == '\r') ++at_;
    }
    bool digit() const { return peek() >= '0' && peek() <= '9'; }
    void digits() {
        if (!digit()) fail("expected a digit");
        while (digit()) ++at_;
    }

    Json word(std::string_view name, Json meaning) {
        if (text_.substr(at_, name.size()) != name) fail("unknown word");
        at_ += name.size();
        return meaning;
    }

    Json value(int depth) {
        if (depth > kMaxJsonDepth) fail("nested deeper than " + std::to_string(kMaxJsonDepth));
        skip_spaces();
        switch (peek()) {
            case '{': return object(depth);
            case '[': return list(depth);
            case '"': return text();
            case 't': return word("true", true);
            case 'f': return word("false", false);
            case 'n': return word("null", {});
            default: return number();
        }
    }

    Json object(int depth) {
        expect('{');
        Json::Members out;
        skip_spaces();
        if (take('}')) return out;
        do {
            skip_spaces();
            std::string name = text();
            skip_spaces();
            expect(':');
            Json member = value(depth + 1);
            if (!out.emplace(name, std::move(member)).second) fail("\"" + name + "\" is there twice");
            skip_spaces();
        } while (take(','));
        expect('}');
        return out;
    }

    Json list(int depth) {
        expect('[');
        Json::List out;
        skip_spaces();
        if (take(']')) return out;
        do {
            out.push_back(value(depth + 1));
            skip_spaces();
        } while (take(','));
        expect(']');
        return out;
    }

    Json number() {
        const size_t start = at_;
        take('-');
        if (!take('0')) digits();
        if (take('.')) digits();
        if (take('e') || take('E')) {
            if (!take('+')) take('-');
            digits();
        }
        if (at_ - start > kLongestNumber) fail("the number is too long");
        const double v = std::strtod(std::string(text_.substr(start, at_ - start)).c_str(), nullptr);
        if (!std::isfinite(v)) fail("the number is too large");
        return v;
    }

    std::string text() {
        expect('"');
        std::string out;
        while (!take('"')) {
            if (at_ == text_.size()) fail("the text has no end");
            if (static_cast<unsigned char>(peek()) < 0x20) fail("a control character inside text");
            if (take('\\')) {
                add_escaped(out);
                continue;
            }
            const size_t length = length_of_character(text_.substr(at_));
            if (length == 0) fail("not valid UTF-8");
            out += text_.substr(at_, length);
            at_ += length;
        }
        return out;
    }

    void add_escaped(std::string& out) {
        const char c = peek();
        ++at_;
        switch (c) {
            case '"':
            case '\\':
            case '/': out += c; return;
            case 'b': out += '\b'; return;
            case 'f': out += '\f'; return;
            case 'n': out += '\n'; return;
            case 'r': out += '\r'; return;
            case 't': out += '\t'; return;
            case 'u': return add_character(out, code_point());
            default: fail("unknown escape");
        }
    }

    uint32_t four_digits() {
        uint32_t out = 0;
        for (int i = 0; i < 4; ++i, ++at_) {
            const char c = peek();
            if (digit()) out = out * 16 + static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') out = out * 16 + static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') out = out * 16 + static_cast<uint32_t>(c - 'A' + 10);
            else fail("expected four hexadecimal digits");
        }
        return out;
    }

    // Characters past the first 65536 are written as a pair.
    uint32_t code_point() {
        const uint32_t first = four_digits();
        if (first < 0xd800 || first >= 0xe000) return first;
        if (first >= 0xdc00 || !take('\\') || !take('u')) fail("half of a pair of escapes");
        const uint32_t second = four_digits();
        if (second < 0xdc00 || second >= 0xe000) fail("half of a pair of escapes");
        return 0x10000 + ((first - 0xd800) << 10) + (second - 0xdc00);
    }

    static void add_character(std::string& out, uint32_t code) {
        const auto add = [&](uint32_t byte) { out += static_cast<char>(byte); };
        if (code < 0x80) return add(code);
        if (code < 0x800) {
            add(0xc0 | code >> 6);
        } else {
            if (code < 0x10000) {
                add(0xe0 | code >> 12);
            } else {
                add(0xf0 | code >> 18);
                add(0x80 | (code >> 12 & 0x3f));
            }
            add(0x80 | (code >> 6 & 0x3f));
        }
        add(0x80 | (code & 0x3f));
    }

    std::string_view text_;
    size_t at_ = 0;
};

std::string number_as_text(double v) {
    if (!std::isfinite(v)) throw JsonError("JSON cannot hold a number that is not finite");
    std::array<char, 40> out{};
    if (std::trunc(v) == v && std::abs(v) <= static_cast<double>(kMaxExact)) {
        std::snprintf(out.data(), out.size(), "%.0f", v);
        return out.data();
    }
    for (const int digits : {15, 17}) {
        std::snprintf(out.data(), out.size(), "%.*g", digits, v);
        if (std::strtod(out.data(), nullptr) == v) break;
    }
    return out.data();
}

struct Writer {
    std::string& out;

    void operator()(std::nullptr_t) const { out += "null"; }
    void operator()(bool v) const { out += v ? "true" : "false"; }
    void operator()(double v) const { out += number_as_text(v); }
    void operator()(const std::string& v) const { out += json_text(v); }
    void operator()(const Json::List& v) const {
        out += '[';
        for (const Json& item : v) {
            if (&item != &v.front()) out += ',';
            item.visit(*this);
        }
        out += ']';
    }
    void operator()(const Json::Members& v) const {
        out += '{';
        for (bool first = true; const auto& [name, member] : v) {
            if (!first) out += ',';
            first = false;
            out += json_text(name) + ':';
            member.visit(*this);
        }
        out += '}';
    }
};

}  // namespace

bool operator==(const Json& a, const Json& b) { return a.value_ == b.value_; }

Json::Json(float v) : value_(std::strtod(number_text(v).c_str(), nullptr)) {}

bool Json::is_whole() const { return is_number() && std::trunc(number()) == number() && std::abs(number()) <= static_cast<double>(kMaxExact); }

int Json::whole() const {
    if (!is_whole() || std::abs(number()) > static_cast<double>(std::numeric_limits<int>::max())) throw JsonError("expected a whole number, not " + kind());
    return static_cast<int>(number());
}

const Json* Json::find(std::string_view name) const {
    const Members& all = members();
    const auto it = all.find(name);
    return it == all.end() ? nullptr : &it->second;
}

const Json& Json::at(std::string_view name) const {
    const Json* member = find(name);
    if (!member) throw JsonError("\"" + std::string(name) + "\" is missing");
    return *member;
}

void Json::set(const std::string& name, Json value) {
    members();
    std::get<Members>(value_)[name] = std::move(value);
}

std::string Json::kind() const {
    if (is_number()) return number_as_text(number());
    constexpr std::array<const char*, 6> kNames{"null", "true or false", "a number", "text", "a list", "an object"};
    return kNames[value_.index()];
}

Json parse_json(std::string_view text) { return Parser(text).document(); }

std::string to_text(const Json& value) {
    std::string out;
    value.visit(Writer{out});
    return out;
}

}  // namespace vxl::mcp
