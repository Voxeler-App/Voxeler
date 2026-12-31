#include "script.hpp"

#include <array>
#include <cmath>
#include <map>
#include <numbers>
#include <optional>

#include "edit_ops.hpp"
#include "errors.hpp"
#include "format/parallel.hpp"
#include "random.hpp"

namespace vxl {
namespace {

constexpr int64_t kMaxScriptCells = int64_t{1} << 28;
constexpr int64_t kMaxAnimatedCells = kMaxScriptCells * 2;  // in all frames, each of which keeps its voxels
// In nanoseconds on one core, so some seconds on all. The scripts of the library never need more.
constexpr int64_t kMaxScriptCost = kMaxScriptCells * 400;
constexpr int kMaxSteps = 1024, kMaxNesting = 128, kMaxArguments = 16;

enum Op {
    kNumber, kArgument, kX, kY, kZ, kSizeX, kSizeY, kSizeZ, kColor, kOld, kFrame,
    kNegate, kNot, kAdd, kSubtract, kMultiply, kDivide, kModulo, kLess, kLessEqual, kEqual, kNotEqual, kAnd, kOr, kSelect,
    kAbs, kFloor, kCeil, kRound, kFract, kSqrt, kSin, kCos, kTan, kExp, kLog, kSign,
    kMin, kMax, kPow, kAtan, kStep, kClamp, kMix, kSmooth, kLength, kNoise, kFbm, kCells, kRandom, kVoxel
};

struct Function {
    Op op;
    int least, most;
};
const std::map<std::string, Function>& functions() {
    static const std::map<std::string, Function> table{
        {"abs", {kAbs, 1, 1}}, {"floor", {kFloor, 1, 1}}, {"ceil", {kCeil, 1, 1}}, {"round", {kRound, 1, 1}}, {"fract", {kFract, 1, 1}},
        {"sqrt", {kSqrt, 1, 1}}, {"sin", {kSin, 1, 1}}, {"cos", {kCos, 1, 1}}, {"tan", {kTan, 1, 1}}, {"exp", {kExp, 1, 1}}, {"log", {kLog, 1, 1}},
        {"sign", {kSign, 1, 1}}, {"min", {kMin, 2, 2}}, {"max", {kMax, 2, 2}}, {"mod", {kModulo, 2, 2}}, {"pow", {kPow, 2, 2}}, {"atan", {kAtan, 1, 2}},
        {"step", {kStep, 2, 2}}, {"clamp", {kClamp, 3, 3}}, {"mix", {kMix, 3, 3}}, {"smooth", {kSmooth, 3, 3}}, {"length", {kLength, 2, 3}},
        {"noise", {kNoise, 1, 3}}, {"fbm", {kFbm, 1, 3}}, {"cells", {kCells, 1, 3}}, {"random", {kRandom, 1, 3}}, {"voxel", {kVoxel, 3, 3}}};
    return table;
}

enum class Kind { End, Line, Number, Name, Symbol };
struct Token {
    Kind kind = Kind::End;
    std::string text;
    float number = 0.0f;
    int line = 1;
};

[[noreturn]] void fail(int line, const std::string& what) { throw ScriptError("line " + std::to_string(line) + ": " + what); }

bool is_letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
bool is_digit(char c) { return c >= '0' && c <= '9'; }

std::vector<Token> tokens_of(const std::string& source) {
    std::vector<Token> out;
    int line = 1;
    for (size_t i = 0; i < source.size();) {
        const char c = source[i];
        if (c == '#') {
            while (i < source.size() && source[i] != '\n') ++i;
        } else if (c == '\n' || c == ';') {
            out.push_back({Kind::Line, "end of line", 0.0f, line});
            line += c == '\n' ? 1 : 0;
            ++i;
        } else if (c == ' ' || c == '\t' || c == '\r') {
            ++i;
        } else if (is_letter(c)) {
            size_t end = i;
            while (end < source.size() && (is_letter(source[end]) || is_digit(source[end]))) ++end;
            out.push_back({Kind::Name, source.substr(i, end - i), 0.0f, line});
            i = end;
        } else if (is_digit(c) || (c == '.' && i + 1 < source.size() && is_digit(source[i + 1]))) {
            size_t end = i;
            // ".." separates the bounds of an argument, so it never belongs to a number.
            while (end < source.size() && (is_digit(source[end]) || (source[end] == '.' && !(end + 1 < source.size() && source[end + 1] == '.')))) ++end;
            const std::string text = source.substr(i, end - i);
            size_t used = 0;
            float value = 0.0f;
            try {
                value = std::stof(text, &used);
            } catch (const std::exception&) {
                fail(line, "bad number " + text);
            }
            if (used != text.size()) fail(line, "bad number " + text);
            out.push_back({Kind::Number, text, value, line});
            i = end;
        } else {
            static const std::array<std::string, 7> pairs{"<=", ">=", "==", "!=", "&&", "||", ".."};
            std::string text(1, c);
            for (const std::string& p : pairs)
                if (source.compare(i, 2, p) == 0) text = p;
            if (text.size() == 1 && std::string("+-*/%<>!?:=()[],").find(c) == std::string::npos) fail(line, "unexpected character '" + text + "'");
            out.push_back({Kind::Symbol, text, 0.0f, line});
            i += text.size();
        }
    }
    out.push_back({Kind::End, "end of script", 0.0f, line});
    return out;
}

class Parser {
public:
    explicit Parser(const std::string& source) : tokens_(tokens_of(source)) {}

    Script parse() {
        std::optional<int> result;
        while (true) {
            while (peek().kind == Kind::Line) ++at_;
            if (peek().kind == Kind::End) break;
            const Token first = peek();
            if (result) fail(first.line, "the result must be the last line");
            if (first.kind == Kind::Name && first.text == "arg") {
                argument();
            } else if (first.kind == Kind::Name && tokens_[at_ + 1].kind == Kind::Symbol && tokens_[at_ + 1].text == "=") {
                at_ += 2;
                if (functions().contains(first.text) || builtin(first.text)) fail(first.line, "'" + first.text + "' is already taken");
                names_[first.text] = expression();
            } else {
                result = expression();
            }
            if (peek().kind != Kind::Line && peek().kind != Kind::End) fail(peek().line, "unexpected '" + peek().text + "'");
        }
        if (!result) fail(peek().line, "the script has no result");
        // Later steps only read earlier rows, so the result can be copied to the end.
        const int zero = emit({kNumber, -1, -1, -1, 0.0f});
        emit({kAdd, *result, zero});
        return std::move(script_);
    }

private:
    const Token& peek() const { return tokens_[at_]; }

    int emit(ScriptStep s) {
        if (script_.steps.size() >= static_cast<size_t>(kMaxSteps)) fail(peek().line, "the script is too long");
        script_.steps.push_back(s);
        return static_cast<int>(script_.steps.size()) - 1;
    }

    bool accept(const std::string& symbol) {
        size_t next = at_;
        // A line may start with an operator to continue the previous one. "-" could start a new value.
        if (symbol != "-" && symbol != "(" && symbol != "[")
            while (tokens_[next].kind == Kind::Line) ++next;
        if (depth_ > 0)
            while (tokens_[next].kind == Kind::Line) ++next;
        if (tokens_[next].kind != Kind::Symbol || tokens_[next].text != symbol) return false;
        at_ = next + 1;
        while (peek().kind == Kind::Line && symbol != ")" && symbol != "]") ++at_;
        return true;
    }
    void expect(const std::string& symbol) {
        if (!accept(symbol)) fail(peek().line, "expected '" + symbol + "' but found '" + peek().text + "'");
    }

    float signed_number() {
        const bool negative = accept("-");
        if (peek().kind != Kind::Number) fail(peek().line, "expected a number but found '" + peek().text + "'");
        const float v = tokens_[at_++].number;
        return negative ? -v : v;
    }

    void argument() {
        const int line = tokens_[at_++].line;
        if (peek().kind != Kind::Name) fail(line, "an argument needs a name");
        if (script_.arguments.size() >= static_cast<size_t>(kMaxArguments)) fail(line, "too many arguments");
        ScriptArgument a;
        a.name = tokens_[at_++].text;
        if (names_.contains(a.name) || functions().contains(a.name) || builtin(a.name)) fail(line, "'" + a.name + "' is already taken");
        expect("=");
        const size_t first = at_;
        a.value = signed_number();
        expect("[");
        a.low = signed_number();
        expect("..");
        a.high = signed_number();
        a.whole = true;
        for (size_t i = first; i < at_; ++i) a.whole &= tokens_[i].kind != Kind::Number || tokens_[i].text.find('.') == std::string::npos;
        expect("]");
        if (!(a.low < a.high) || a.value < a.low || a.value > a.high) fail(line, "'" + a.name + "' must lie inside its range");
        names_[a.name] = emit({kArgument, static_cast<int>(script_.arguments.size())});
        script_.arguments.push_back(a);
    }

    static std::optional<Op> builtin(const std::string& name) {
        static const std::map<std::string, Op> table{{"x", kX}, {"y", kY}, {"z", kZ}, {"sx", kSizeX}, {"sy", kSizeY}, {"sz", kSizeZ},
                                                     {"color", kColor}, {"old", kOld}, {"frame", kFrame}, {"pi", kNumber}, {"arg", kNumber}};
        const auto it = table.find(name);
        return it == table.end() ? std::nullopt : std::optional(it->second);
    }

    int expression() {
        if (++nesting_ > kMaxNesting) fail(peek().line, "nested too deeply");
        const int condition = disjunction();
        int result = condition;
        if (accept("?")) {
            const int yes = expression();
            expect(":");
            result = emit({kSelect, condition, yes, expression()});
        }
        --nesting_;
        return result;
    }
    int disjunction() {
        int a = conjunction();
        while (accept("||")) a = emit({kOr, a, conjunction()});
        return a;
    }
    int conjunction() {
        int a = comparison();
        while (accept("&&")) a = emit({kAnd, a, comparison()});
        return a;
    }
    int comparison() {
        const int a = sum();
        if (accept("<")) return emit({kLess, a, sum()});
        if (accept("<=")) return emit({kLessEqual, a, sum()});
        if (accept("==")) return emit({kEqual, a, sum()});
        if (accept("!=")) return emit({kNotEqual, a, sum()});
        if (accept(">")) {
            const int b = sum();
            return emit({kLess, b, a});
        }
        if (accept(">=")) {
            const int b = sum();
            return emit({kLessEqual, b, a});
        }
        return a;
    }
    int sum() {
        int a = product();
        while (true) {
            if (accept("+")) a = emit({kAdd, a, product()});
            else if (accept("-")) a = emit({kSubtract, a, product()});
            else return a;
        }
    }
    int product() {
        int a = unary();
        while (true) {
            if (accept("*")) a = emit({kMultiply, a, unary()});
            else if (accept("/")) a = emit({kDivide, a, unary()});
            else if (accept("%")) a = emit({kModulo, a, unary()});
            else return a;
        }
    }
    int unary() {
        if (++nesting_ > kMaxNesting) fail(peek().line, "nested too deeply");
        int result = 0;
        if (accept("-")) result = emit({kNegate, unary()});
        else if (accept("!")) result = emit({kNot, unary()});
        else result = value();
        --nesting_;
        return result;
    }
    int value() {
        if (accept("(")) {
            ++depth_;
            const int inner = expression();
            expect(")");
            --depth_;
            return inner;
        }
        const Token t = peek();
        if (t.kind == Kind::Number) {
            ++at_;
            return emit({kNumber, -1, -1, -1, t.number});
        }
        if (t.kind != Kind::Name) fail(t.line, "expected a value but found '" + t.text + "'");
        ++at_;
        if (const auto f = functions().find(t.text); f != functions().end()) return call(t, f->second);
        if (const auto n = names_.find(t.text); n != names_.end()) return n->second;
        if (t.text == "pi") return emit({kNumber, -1, -1, -1, std::numbers::pi_v<float>});
        const auto b = builtin(t.text);
        if (!b || t.text == "arg") fail(t.line, "unknown name '" + t.text + "'");
        return emit({*b});
    }
    int call(const Token& name, const Function& f) {
        expect("(");
        ++depth_;
        std::vector<int> inputs;
        do inputs.push_back(expression());
        while (accept(","));
        expect(")");
        --depth_;
        const int count = static_cast<int>(inputs.size());
        if (count < f.least || count > f.most) fail(name.line, "'" + name.text + "' takes " + std::to_string(f.least) + (f.most > f.least ? " to " + std::to_string(f.most) : "") + " values, got " + std::to_string(count));
        // Missing trailing inputs are 0, except atan(y) which means atan(y, 1).
        while (inputs.size() < 3) inputs.push_back(emit({kNumber, -1, -1, -1, f.op == kAtan ? 1.0f : 0.0f}));
        return emit({f.op, inputs[0], inputs[1], inputs[2]});
    }

    std::vector<Token> tokens_;
    size_t at_ = 0;
    int nesting_ = 0, depth_ = 0;
    std::map<std::string, int> names_;
    Script script_;
};

int whole(float v) { return static_cast<int>(std::floor(std::clamp(v, -1e9f, 1e9f))); }

float gradient(int x, int y, int z, float dx, float dy, float dz) {
    static constexpr std::array<Vec3f, 12> directions{{{1, 1, 0}, {1, -1, 0}, {-1, 1, 0}, {-1, -1, 0}, {1, 0, 1}, {1, 0, -1}, {-1, 0, 1}, {-1, 0, -1}, {0, 1, 1}, {0, 1, -1}, {0, -1, 1}, {0, -1, -1}}};
    return dot(directions[hash(x, y, z) % 12u], {dx, dy, dz});
}

float noise(float x, float y, float z) {
    if (!std::isfinite(x + y + z)) return 0.0f;
    const int ix = whole(x), iy = whole(y), iz = whole(z);
    const float fx = x - std::floor(x), fy = y - std::floor(y), fz = z - std::floor(z);
    const auto ease = [](float t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); };
    const float u = ease(fx), v = ease(fy), w = ease(fz);
    const auto along_x = [&](int j, int k) {
        const float dy = fy - static_cast<float>(j), dz = fz - static_cast<float>(k);
        return std::lerp(gradient(ix, iy + j, iz + k, fx, dy, dz), gradient(ix + 1, iy + j, iz + k, fx - 1.0f, dy, dz), u);
    };
    return std::lerp(std::lerp(along_x(0, 0), along_x(1, 0), v), std::lerp(along_x(0, 1), along_x(1, 1), v), w);
}

float fbm(float x, float y, float z) {
    float total = 0.0f, size = 0.5f;
    for (int i = 0; i < 4; ++i, size *= 0.5f, x *= 2.0f, y *= 2.0f, z *= 2.0f) total += noise(x, y, z) * size;
    return total;
}

// Distance to the nearest of one random point per unit cell.
float cell_distance(float x, float y, float z) {
    if (!std::isfinite(x + y + z)) return 0.0f;
    const int ix = whole(x), iy = whole(y), iz = whole(z);
    float best = 1e9f;
    for (int k = -1; k <= 1; ++k)
        for (int j = -1; j <= 1; ++j)
            for (int i = -1; i <= 1; ++i) {
                const uint32_t h = hash(ix + i, iy + j, iz + k);
                const float dx = static_cast<float>(ix + i) + unit(h) - x, dy = static_cast<float>(iy + j) + unit(h * 0x9e3779b1u) - y, dz = static_cast<float>(iz + k) + unit(h * 0x85ebca77u) - z;
                best = std::min(best, dx * dx + dy * dy + dz * dz);
            }
    return std::sqrt(best);
}

// Steps that ignore z, often costly 2D noise, run only once in a column of voxels.
std::vector<bool> varying_with_z(const Script& script) {
    std::vector<bool> out(script.steps.size());
    for (size_t i = 0; i < out.size(); ++i) {
        const ScriptStep& s = script.steps[i];
        out[i] = s.op == kZ || s.op == kOld;
        if (s.op == kArgument) continue;
        for (const int input : {s.a, s.b, s.c})
            if (input >= 0 && out[static_cast<size_t>(input)]) out[i] = true;
    }
    return out;
}

// About as many nanoseconds as one voxel takes.
int cost_of(int op) {
    switch (op) {
        case kFbm: return 300;
        case kCells: return 130;
        case kNoise: return 60;
        case kSin: case kCos: case kTan: case kExp: case kLog: case kPow: case kAtan: case kVoxel: return 8;
        default: return 1;
    }
}

int64_t cost_of(const Script& script, Vec3i size) {
    const std::vector<bool> varies = varying_with_z(script);
    int64_t column = 0;
    for (size_t i = 0; i < varies.size(); ++i) column += int64_t{cost_of(script.steps[i].op)} * (varies[i] ? size.z : 1);
    return column * size.x * size.y;
}

// Works on many voxels per step, which keeps interpretation overhead small, but few enough that all rows stay in the cache.
constexpr int kStretch = 256;
// Runs a script on a stretch along x, for one y and any z.
class RowMachine {
public:
    RowMachine(const Script& script, const VoxelModel& model, const ScriptInputs& inputs, int first_x, int width, int y)
        : script_(script), model_(model), inputs_(inputs), first_x_(first_x), y_(y), width_(static_cast<size_t>(width)), rows_(script.steps.size() * width_), varies_with_z_(varying_with_z(script)) {}

    std::span<const float> run(int z) {
        for (size_t i = 0; i < script_.steps.size(); ++i)
            if (varies_with_z_[i] || !started_) step(script_.steps[i], row(static_cast<int>(i)), z);
        started_ = true;
        return {row(static_cast<int>(script_.steps.size()) - 1), width_};
    }

private:
    float* row(int i) { return rows_.data() + static_cast<size_t>(i) * width_; }

    template <typename F>
    void each(float* out, const F& f) {
        for (size_t i = 0; i < width_; ++i) out[i] = f(i);
    }

    void step(const ScriptStep& s, float* out, int z) {
        const float* a = s.op == kArgument || s.a < 0 ? nullptr : row(s.a);
        const float* b = s.b < 0 ? nullptr : row(s.b);
        const float* c = s.c < 0 ? nullptr : row(s.c);
        const auto fill = [&](float v) { std::fill(out, out + width_, v); };
        const auto truth = [](bool v) { return v ? 1.0f : 0.0f; };
        switch (static_cast<Op>(s.op)) {
            case kNumber: return fill(s.number);
            case kArgument: return fill(inputs_.arguments[static_cast<size_t>(s.a)]);
            case kX: return each(out, [&](size_t i) { return static_cast<float>(first_x_ + static_cast<int>(i)); });
            case kY: return fill(static_cast<float>(y_));
            case kZ: return fill(static_cast<float>(z));
            case kSizeX: return fill(static_cast<float>(model_.size().x));
            case kSizeY: return fill(static_cast<float>(model_.size().y));
            case kSizeZ: return fill(static_cast<float>(model_.size().z));
            case kColor: return fill(static_cast<float>(inputs_.color));
            case kFrame: return fill(static_cast<float>(inputs_.frame));
            case kOld: return each(out, [&](size_t i) { return static_cast<float>(model_.at({first_x_ + static_cast<int>(i), y_, z})); });
            case kNegate: return each(out, [&](size_t i) { return -a[i]; });
            case kNot: return each(out, [&](size_t i) { return truth(a[i] == 0.0f); });
            case kAdd: return each(out, [&](size_t i) { return a[i] + b[i]; });
            case kSubtract: return each(out, [&](size_t i) { return a[i] - b[i]; });
            case kMultiply: return each(out, [&](size_t i) { return a[i] * b[i]; });
            case kDivide: return each(out, [&](size_t i) { return a[i] / b[i]; });
            case kModulo: return each(out, [&](size_t i) { return a[i] - b[i] * std::floor(a[i] / b[i]); });
            case kLess: return each(out, [&](size_t i) { return truth(a[i] < b[i]); });
            case kLessEqual: return each(out, [&](size_t i) { return truth(a[i] <= b[i]); });
            case kEqual: return each(out, [&](size_t i) { return truth(a[i] == b[i]); });
            case kNotEqual: return each(out, [&](size_t i) { return truth(a[i] != b[i]); });
            case kAnd: return each(out, [&](size_t i) { return truth(a[i] != 0.0f && b[i] != 0.0f); });
            case kOr: return each(out, [&](size_t i) { return truth(a[i] != 0.0f || b[i] != 0.0f); });
            case kSelect: return each(out, [&](size_t i) { return a[i] != 0.0f ? b[i] : c[i]; });
            case kAbs: return each(out, [&](size_t i) { return std::abs(a[i]); });
            case kFloor: return each(out, [&](size_t i) { return std::floor(a[i]); });
            case kCeil: return each(out, [&](size_t i) { return std::ceil(a[i]); });
            case kRound: return each(out, [&](size_t i) { return std::round(a[i]); });
            case kFract: return each(out, [&](size_t i) { return a[i] - std::floor(a[i]); });
            case kSqrt: return each(out, [&](size_t i) { return std::sqrt(std::max(a[i], 0.0f)); });
            case kSin: return each(out, [&](size_t i) { return std::sin(a[i]); });
            case kCos: return each(out, [&](size_t i) { return std::cos(a[i]); });
            case kTan: return each(out, [&](size_t i) { return std::tan(a[i]); });
            case kExp: return each(out, [&](size_t i) { return std::exp(a[i]); });
            case kLog: return each(out, [&](size_t i) { return std::log(a[i]); });
            case kSign: return each(out, [&](size_t i) { return truth(a[i] > 0.0f) - truth(a[i] < 0.0f); });
            case kMin: return each(out, [&](size_t i) { return std::min(a[i], b[i]); });
            case kMax: return each(out, [&](size_t i) { return std::max(a[i], b[i]); });
            case kPow: return each(out, [&](size_t i) { return std::pow(a[i], b[i]); });
            case kAtan: return each(out, [&](size_t i) { return std::atan2(a[i], b[i]); });
            case kStep: return each(out, [&](size_t i) { return truth(b[i] >= a[i]); });
            case kClamp: return each(out, [&](size_t i) { return std::min(std::max(a[i], b[i]), c[i]); });
            case kMix: return each(out, [&](size_t i) { return a[i] + (b[i] - a[i]) * c[i]; });
            case kSmooth:
                return each(out, [&](size_t i) {
                    const float t = std::min(std::max((c[i] - a[i]) / (b[i] - a[i]), 0.0f), 1.0f);
                    return t * t * (3.0f - 2.0f * t);
                });
            case kLength: return each(out, [&](size_t i) { return std::sqrt(a[i] * a[i] + b[i] * b[i] + c[i] * c[i]); });
            case kNoise: return each(out, [&](size_t i) { return noise(a[i], b[i], c[i]); });
            case kFbm: return each(out, [&](size_t i) { return fbm(a[i], b[i], c[i]); });
            case kCells: return each(out, [&](size_t i) { return cell_distance(a[i], b[i], c[i]); });
            case kRandom: return each(out, [&](size_t i) { return std::isfinite(a[i] + b[i] + c[i]) ? unit(hash(whole(a[i]), whole(b[i]), whole(c[i]))) : 0.0f; });
            case kVoxel: return each(out, [&](size_t i) { return std::isfinite(a[i] + b[i] + c[i]) ? static_cast<float>(model_.get({whole(a[i]), whole(b[i]), whole(c[i])})) : 0.0f; });
        }
    }

    const Script& script_;
    const VoxelModel& model_;
    const ScriptInputs& inputs_;
    int first_x_, y_;
    size_t width_;
    std::vector<float> rows_;
    std::vector<bool> varies_with_z_;
    bool started_ = false;
};

uint8_t palette_index(float v) { return std::isfinite(v) ? static_cast<uint8_t>(std::lround(std::clamp(v, 0.0f, 255.0f))) : uint8_t{0}; }

}  // namespace

const std::string& script_functions() {
    static const std::string names = [] {
        std::string out;
        for (const auto& [name, function] : functions()) out += (out.empty() ? "" : " ") + name;
        return out;
    }();
    return names;
}

Script compile_script(const std::string& source) { return Parser(source).parse(); }

VoxelModel run_script(const Script& script, const VoxelModel& model, const VoxelModel* marks, const ScriptInputs& inputs) {
    if (inputs.arguments.size() != script.arguments.size()) throw InvalidArgument("the script needs " + std::to_string(script.arguments.size()) + " arguments");
    if (marks && marks->size() != model.size()) throw InvalidArgument("the marks do not match the model");
    const std::optional<Box> region = marks ? content_bounds(*marks) : model.box();
    VoxelModel out = model;
    if (!region) return out;
    const Vec3i size = region->size();
    const std::string advice = inputs.runs > 1 ? ". Select a part, or make fewer frames" : ". Select a part";
    if (volume(size) > kMaxScriptCells || volume(size) * inputs.runs > kMaxAnimatedCells) throw InvalidArgument("the object is too large to run a script on all of it" + advice);
    if (cost_of(script, size) > kMaxScriptCost / inputs.runs) throw InvalidArgument("the script is too slow to run on all of the object" + advice);
    const size_t width = static_cast<size_t>(size.x);
    // Some rows at a time, since only one thread may write to a model.
    const int batch = std::min(32, size.y), stretches = (size.x + kStretch - 1) / kStretch;
    std::vector<uint8_t> done(width * static_cast<size_t>(batch) * static_cast<size_t>(size.z));
    CellWriter write(out);
    for (int first = 0; first < size.y; first += batch) {
        const int rows = std::min(batch, size.y - first);
        const auto place = [&](int row, int z) { return offset_in({size.x, batch, size.z}, {0, row, z}); };
        const auto selected = [&](int row, int z, int x) { return !marks || marks->at(region->lo + Vec3i{x, first + row, z}) != 0; };
        parallel_for(rows * stretches, [&](int i) {
            const int row = i / stretches, from = i % stretches * kStretch, to = std::min(from + kStretch, size.x);
            RowMachine machine(script, model, inputs, region->lo.x + from, to - from, region->lo.y + first + row);
            for (int z = 0; z < size.z; ++z) {
                bool any = !marks;
                for (int x = from; x < to && !any; ++x) any = selected(row, z, x);
                if (!any) continue;
                const std::span<const float> values = machine.run(region->lo.z + z);
                std::transform(values.begin(), values.end(), &done[place(row, z) + static_cast<size_t>(from)], palette_index);
            }
        });
        for (int z = 0; z < size.z; ++z)
            for (int row = 0; row < rows; ++row)
                for (int x = 0; x < size.x; ++x) {
                    if (!selected(row, z, x)) continue;
                    const Vec3i p = region->lo + Vec3i{x, first + row, z};
                    const uint8_t color = done[place(row, z) + static_cast<size_t>(x)];
                    if (color != 0 || out.at(p) != 0) write.set(p, color);
                }
    }
    for (const PlacedBlock& b : blocks_of(out)) out.drop_if_empty(b.at);
    return out;
}

const std::vector<NamedScript>& script_library() {
    static const std::vector<NamedScript> library{
        {"Hills", R"(# Rolling ground with layered colors
arg scale = 28 [4 .. 128]
arg height = 14 [1 .. 128]
arg base = 10 [0 .. 200]
top = base + fbm(x / scale, y / scale) * height * 2
z < top ? color + clamp(floor((top - z) / 3), 0, 4) : 0
)"},
        {"Color noise", R"(# Vary the color of existing voxels
arg scale = 6.0 [1.0 .. 64.0]
arg spread = 3 [1 .. 7]
old == 0 ? 0 : old + round(noise(x / scale, y / scale, z / scale) * spread)
)"},
        {"Speckle", R"(# Scatter the brush color over existing voxels
arg share = 0.2 [0.0 .. 1.0]
old && random(x, y, z) < share ? color : old
)"},
        {"Gradient", R"(# Blend through following palette colors from bottom to top
arg steps = 8 [2 .. 32]
old ? color + floor(z / sz * steps) : 0
)"},
        {"Bricks", R"(# Brick wall: color, then the next one for the joints
arg width = 8 [2 .. 32]
arg height = 4 [2 .. 32]
row = floor(z / height)
along = x + y + (row % 2) * floor(width / 2)
joint = z % height == 0 || along % width == 0
joint ? color + 1 : color
)"},
        {"Checker", R"(arg size = 2 [1 .. 32]
(floor(x / size) + floor(y / size) + floor(z / size)) % 2 ? color : color + 1
)"},
        {"Stones", R"(# Rounded stones with dark gaps
arg size = 9.0 [3.0 .. 40.0]
arg gap = 0.55 [0.2 .. 0.9]
d = cells(x / size, y / size, z / size)
d < gap ? color + floor(d / gap * 3) : 0
)"},
        {"Grass", R"(# Blades on top of existing ground
arg height = 3 [1 .. 4]
arg share = 0.35 [0.0 .. 1.0]
h = random(x, y) < share ? 1 + floor(random(x, y, 7) * height) : 0
rooted = h >= 1 && voxel(x, y, z - 1) || h >= 2 && voxel(x, y, z - 2)
  || h >= 3 && voxel(x, y, z - 3) || h >= 4 && voxel(x, y, z - 4)
old ? old : rooted ? color + z % 2 : 0
)"},
        {"Sphere", R"(arg size = 0.95 [0.1 .. 1.5]
arg wall = 0 [0 .. 32]
r = min(sx, min(sy, sz)) / 2 * size
d = length(x + 0.5 - sx / 2, y + 0.5 - sy / 2, z + 0.5 - sz / 2)
d < r && (wall == 0 || d > r - wall) ? color : old
)"},
        {"Smooth", R"(# Rounds off corners: a voxel needs enough neighbors to stay
arg keep = 4 [1 .. 6]
n = (voxel(x-1,y,z) > 0) + (voxel(x+1,y,z) > 0) + (voxel(x,y-1,z) > 0) + (voxel(x,y+1,z) > 0) + (voxel(x,y,z-1) > 0) + (voxel(x,y,z+1) > 0)
n >= keep ? old : 0
)"},
        {"Shell", R"(# One more layer around everything
near = max(max(max(voxel(x-1,y,z), voxel(x+1,y,z)), max(voxel(x,y-1,z), voxel(x,y+1,z))), max(voxel(x,y,z-1), voxel(x,y,z+1)))
old ? old : near ? color : 0
)"},
        {"Waves", R"(# Animated water: run it on several frames
arg level = 8 [1 .. 128]
arg length_ = 16 [4 .. 128]
arg speed = 0.5 [0.0 .. 2.0]
top = level + sin(x * 2 * pi / length_ + frame * speed) * 2 + sin(y * 2 * pi / length_ * 0.7 + frame * speed * 1.3) * 1.5
z < top ? color : 0
)"}};
    return library;
}

}  // namespace vxl
