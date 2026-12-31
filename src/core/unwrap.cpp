#include "unwrap.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <map>
#include <numeric>
#include <optional>
#include <tuple>
#include <unordered_map>
#include <utility>

#include "format/parallel.hpp"

namespace vxl {
namespace {

constexpr int kLargest = 8192;
constexpr int kGap = 1;    // texels around each piece that repeat its colors
constexpr int kReach = 6;  // voxels to look for a color

struct Flat {
    double x = 0.0, y = 0.0;
    friend bool operator<(const Flat& a, const Flat& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); }
};

// The way a piece faces, with up on the image being up on the model for its sides.
struct Side {
    Vec3f right, up;
};
constexpr std::array<Side, 6> kSides{Side{{0, -1, 0}, {0, 0, 1}}, Side{{0, 1, 0}, {0, 0, 1}}, Side{{1, 0, 0}, {0, 0, 1}},
                                     Side{{-1, 0, 0}, {0, 0, 1}}, Side{{-1, 0, 0}, {0, 1, 0}}, Side{{1, 0, 0}, {0, 1, 0}}};

size_t side_of(Vec3f n) {
    const Vec3f size{std::abs(n.x), std::abs(n.y), std::abs(n.z)};
    const int axis = size.x >= size.y && size.x >= size.z ? 0 : (size.y >= size.z ? 1 : 2);
    return static_cast<size_t>(axis) * 2 + (n[axis] > 0.0f ? 1 : 0);
}

// Positive when p lies left of the way from a to b. The same number, negated, for the way back.
double left_of(Flat a, Flat b, Flat p) {
    if (b < a) return -left_of(b, a, p);
    return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
}
// A center on an edge belongs to only one of the triangles beside it.
bool covers(Flat a, Flat b, Flat p) {
    const double side = left_of(a, b, p);
    return side > 0.0 || (side == 0.0 && (b.y > a.y || (b.y == a.y && b.x < a.x)));
}

using FlatTriangle = std::array<Flat, 3>;

struct Rows {
    int first = 0, end = 0;
};
Rows rows_of(const FlatTriangle& t) {
    const auto [low, high] = std::minmax({t[0].y, t[1].y, t[2].y});
    return {static_cast<int>(std::floor(low)), static_cast<int>(std::ceil(high))};
}

// Calls f(x, y) for each texel in these rows whose center is inside.
template <typename F>
void for_each_center(const FlatTriangle& t, Rows rows, const F& f) {
    for (int y = rows.first; y < rows.end; ++y) {
        double left = 1e30, right = -1e30;
        for (size_t i = 0; i < 3; ++i) {
            const Flat a = t[i], b = t[(i + 1) % 3];
            if (a.y == b.y || y + 0.5 < std::min(a.y, b.y) || y + 0.5 > std::max(a.y, b.y)) continue;
            const double x = a.x + (b.x - a.x) * (y + 0.5 - a.y) / (b.y - a.y);
            left = std::min(left, x), right = std::max(right, x);
        }
        if (left > right) continue;
        for (int x = static_cast<int>(std::floor(left)) - 1; x <= static_cast<int>(std::floor(right)) + 1; ++x) {
            const Flat p{x + 0.5, y + 0.5};
            if (covers(t[0], t[1], p) && covers(t[1], t[2], p) && covers(t[2], t[0], p)) f(x, y);
        }
    }
}
template <typename F>
void for_each_center(const FlatTriangle& t, const F& f) { for_each_center(t, rows_of(t), f); }

InvalidArgument too_large() { return InvalidArgument("the texture would be larger than " + std::to_string(kLargest) + " pixels. Lower the pixels per voxel or the detail, or export fewer objects."); }

// The bits of `a` for which `b` has one as well, so many places further on. Written this way for the compiler to do several words at a time.
void common(std::span<const uint64_t> a, std::span<const uint64_t> b, int further, std::span<uint64_t> out) {
    const size_t skipped = std::min(static_cast<size_t>(further) / 64, b.size()), pairs = b.size() - std::min(skipped + 1, b.size());
    const int shift = further % 64;
    const uint64_t* from = b.data() + skipped;
    // Two steps, since a shift by 64 is not allowed.
    for (size_t i = 0; i < pairs; ++i) out[i] = a[i] & (from[i] >> shift | from[i + 1] << 1 << (63 - shift));
    if (skipped < b.size()) out[pairs] = a[pairs] & from[pairs] >> shift;
    std::fill(out.begin() + static_cast<std::ptrdiff_t>(b.size() - skipped), out.end(), 0);
}

// One bit for each texel, 64 to a word.
class Bits {
public:
    struct Run {
        int x = 0, y = 0, length = 0;
    };

    Bits() = default;
    Bits(int width, int height) : words_((static_cast<size_t>(width) + 63) / 64), rows_(words_ * static_cast<size_t>(height)) {}

    std::span<uint64_t> row(int y) { return std::span(rows_).subspan(word(0, y), words_); }
    std::span<const uint64_t> row(int y) const { return std::span(rows_).subspan(word(0, y), words_); }
    bool at(int x, int y) const { return (rows_[word(x, y)] >> (x % 64) & 1) != 0; }
    void set(int x, int y) { rows_[word(x, y)] |= uint64_t{1} << (x % 64); }
    void clear(Run run) {
        for (int x = run.x; x < run.x + run.length; ++x) rows_[word(x, run.y)] &= ~(uint64_t{1} << (x % 64));
    }
    // Those side by side, row after row.
    std::vector<Run> runs() const {
        std::vector<Run> out;
        for (size_t i = 0; i < rows_.size(); ++i) {
            const int y = static_cast<int>(i / words_), first = static_cast<int>(i % words_) * 64;
            for (uint64_t bits = rows_[i]; bits != 0;) {
                const int skipped = std::countr_zero(bits), length = std::countr_one(bits >> skipped), x = first + skipped;
                if (!out.empty() && out.back().y == y && out.back().x + out.back().length == x) out.back().length += length;
                else out.push_back({x, y, length});
                bits &= length == 64 ? 0 : ~(((uint64_t{1} << length) - 1) << skipped);
            }
        }
        return out;
    }
    size_t count() const {
        return std::accumulate(rows_.begin(), rows_.end(), size_t{0}, [](size_t sum, uint64_t bits) { return sum + static_cast<size_t>(std::popcount(bits)); });
    }
    // Takes in the texels around those that are set. None of them may lie at the border.
    void grow() {
        std::vector<uint64_t> wide(rows_.size());
        for (size_t i = 0; i < rows_.size(); ++i) {
            const size_t w = i % words_;
            wide[i] = rows_[i] | rows_[i] << 1 | rows_[i] >> 1 | (w > 0 ? rows_[i - 1] >> 63 : 0) | (w + 1 < words_ ? rows_[i + 1] << 63 : 0);
        }
        for (size_t i = 0; i < rows_.size(); ++i) rows_[i] = wide[i] | (i >= words_ ? wide[i - words_] : 0) | (i + words_ < rows_.size() ? wide[i + words_] : 0);
    }

private:
    size_t word(int x, int y) const { return static_cast<size_t>(y) * words_ + static_cast<size_t>(x) / 64; }

    size_t words_ = 0;
    std::vector<uint64_t> rows_;
};

struct Piece {
    size_t source = 0, side = 0;
    std::vector<uint32_t> triangles;
    int left = 0, low = 0, width = 0, height = 0;  // in texels with the gap, before it gets its place
    Bits covered;                                  // by the surface, bottom row first. Later also the gap
    std::vector<uint8_t> colors;                   // 0 outside of the surface, and where no voxel is near
    int x = 0, y = 0;                              // its place
};

class Shape {
public:
    Shape(const TextureSource& source, int texels) : source_(source), texels_(texels) {
        const auto& [points, triangles] = source.mesh;
        for (const auto& [a, b, c] : triangles) {
            normals_.push_back(normalize(cross(points[b] - points[a], points[c] - points[a])));
            sides_.push_back(side_of(normals_.back()));
        }
        std::unordered_map<uint64_t, std::vector<uint32_t>> edges;
        edges.reserve(triangles.size() * 3 / 2);
        const auto key = [](uint32_t a, uint32_t b) { return uint64_t{std::min(a, b)} << 32 | std::max(a, b); };
        for (uint32_t t = 0; t < triangles.size(); ++t)
            for (size_t i = 0; i < 3; ++i) edges[key(triangles[t][i], triangles[t][(i + 1) % 3])].push_back(t);
        beside_.resize(triangles.size());
        for (const auto& [edge, ends] : edges)
            for (const uint32_t t : ends)
                for (const uint32_t o : ends)
                    if (o != t && sides_[o] == sides_[t]) beside_[t].push_back(o);
        for (auto& b : beside_) std::sort(b.begin(), b.end());
    }

    Vec3f normal(uint32_t t) const { return normals_[t]; }
    Flat flat(Vec3f p, size_t side) const { return {static_cast<double>(dot(p, kSides[side].right)) * texels_, static_cast<double>(dot(p, kSides[side].up)) * texels_}; }
    FlatTriangle flat(uint32_t t) const {
        const auto& [a, b, c] = source_.mesh.triangles[t];
        const auto& p = source_.mesh.points;
        return {flat(p[a], sides_[t]), flat(p[b], sides_[t]), flat(p[c], sides_[t])};
    }

    // In texels.
    double area() const {
        double sum = 0.0;
        for (uint32_t t = 0; t < sides_.size(); ++t) {
            const auto [a, b, c] = flat(t);
            sum += left_of(a, b, c) / 2.0;
        }
        return sum;
    }

    // Connected triangles facing the same way. Where a piece would cover itself, another one begins.
    std::vector<Piece> pieces(size_t source, const StopFlag& stop) const {
        std::vector<Piece> out;
        std::vector<bool> placed(sides_.size());
        std::vector<uint32_t> reached, seen(sides_.size());
        for (uint32_t first = 0; first < sides_.size(); ++first) {
            if (placed[first]) continue;
            go_on_unless(stop);
            Piece piece = framed(source, first, placed, seen);
            reached.assign(1, first);
            placed[first] = true;
            take(piece, first);
            for (size_t i = 0; i < reached.size(); ++i)
                for (const uint32_t next : beside_[reached[i]]) {
                    if (placed[next] || !take(piece, next)) continue;
                    placed[next] = true;
                    reached.push_back(next);
                }
            piece.triangles = reached;
            out.push_back(std::move(piece));
        }
        return out;
    }

    // Some rows of some triangles. Each texel has its center in only one triangle, so several threads can share a piece.
    void paint(Piece& piece, std::span<const uint32_t> triangles, Rows rows) const {
        for (const uint32_t t : triangles) {
            const FlatTriangle f = flat(t);
            const Rows own = rows_of(f);
            for_each_center(f, {std::max(rows.first, own.first), std::min(rows.end, own.end)}, [&](int x, int y) { paint_at(piece, x - piece.left, y - piece.low, t, f, {x + 0.5, y + 0.5}); });
        }
    }
    // Slivers between the centers, after all of them have their colors.
    void paint_edges(Piece& piece) const {
        for (const uint32_t t : piece.triangles) {
            const FlatTriangle f = flat(t);
            const Flat middle{(f[0].x + f[1].x + f[2].x) / 3.0, (f[0].y + f[1].y + f[2].y) / 3.0};
            for (size_t i = 0; i < 3; ++i) {
                const Flat a = f[i], b = f[(i + 1) % 3];
                const int steps = 1 + static_cast<int>(2.0 * std::max(std::abs(b.x - a.x), std::abs(b.y - a.y)));
                for (int s = 0; s <= steps; ++s) {
                    const double along = static_cast<double>(s) / steps;
                    const Flat p{a.x + (b.x - a.x) * along, a.y + (b.y - a.y) * along};
                    const Flat in{p.x + (middle.x - p.x) * 1e-3, p.y + (middle.y - p.y) * 1e-3};
                    const int x = std::clamp(static_cast<int>(std::floor(in.x)) - piece.left, kGap, piece.width - kGap - 1), y = std::clamp(static_cast<int>(std::floor(in.y)) - piece.low, kGap, piece.height - kGap - 1);
                    if (piece.covered.at(x, y)) continue;
                    piece.covered.set(x, y);
                    paint_at(piece, x, y, t, f, in);
                }
            }
        }
    }

private:
    void paint_at(Piece& piece, int x, int y, uint32_t t, const FlatTriangle& f, Flat p) const {
        piece.colors[static_cast<size_t>(y) * static_cast<size_t>(piece.width) + static_cast<size_t>(x)] = color_near(on_surface(t, f, p), normals_[t]);
    }

    // The size all reachable triangles would need. `seen` is for this function alone, and remembers which piece came by last.
    Piece framed(size_t source, uint32_t first, const std::vector<bool>& placed, std::vector<uint32_t>& seen) const {
        std::vector<uint32_t> reached{first};
        const uint32_t mark = first + 1;
        seen[first] = mark;
        Flat low{1e30, 1e30}, high{-1e30, -1e30};
        for (size_t i = 0; i < reached.size(); ++i) {
            for (const Flat p : flat(reached[i])) {
                low = {std::min(low.x, p.x), std::min(low.y, p.y)};
                high = {std::max(high.x, p.x), std::max(high.y, p.y)};
            }
            for (const uint32_t next : beside_[reached[i]])
                if (!placed[next] && std::exchange(seen[next], mark) != mark) reached.push_back(next);
        }
        Piece piece;
        piece.source = source;
        piece.side = sides_[first];
        piece.left = static_cast<int>(std::floor(low.x)) - kGap;
        piece.low = static_cast<int>(std::floor(low.y)) - kGap;
        piece.width = std::max(static_cast<int>(std::ceil(high.x)) - piece.left, kGap + 1) + kGap;
        piece.height = std::max(static_cast<int>(std::ceil(high.y)) - piece.low, kGap + 1) + kGap;
        if (std::max(piece.width, piece.height) > kLargest) throw too_large();
        piece.covered = Bits(piece.width, piece.height);
        return piece;
    }

    bool take(Piece& piece, uint32_t t) const {
        const FlatTriangle f = flat(t);
        bool free = true;
        for_each_center(f, [&](int x, int y) { free = free && !piece.covered.at(x - piece.left, y - piece.low); });
        if (free) for_each_center(f, [&](int x, int y) { piece.covered.set(x - piece.left, y - piece.low); });
        return free;
    }

    Vec3f on_surface(uint32_t t, const FlatTriangle& f, Flat p) const {
        const double whole = left_of(f[0], f[1], f[2]);
        const auto a = static_cast<float>(left_of(f[1], f[2], p) / whole), b = static_cast<float>(left_of(f[2], f[0], p) / whole);
        const auto& [i, j, k] = source_.mesh.triangles[t];
        const auto& points = source_.mesh.points;
        return points[i] * a + points[j] * b + points[k] * (1.0f - a - b);
    }

    bool is_surface(Vec3i cell) const {
        if (!source_.inside[color_at(*source_.map, cell)]) return false;
        for (int axis = 0; axis < 3; ++axis)
            for (const int way : {-1, 1})
                if (!source_.inside[color_at(*source_.map, cell + unit_axis(axis) * way)]) return true;
        return false;
    }

    // Of the nearest voxel that shows.
    uint8_t color_near(Vec3f p, Vec3f normal) const {
        const Vec3f at = p - normal * 0.5f;
        const Vec3i middle = floor_to_int(at);
        // No other one is nearer than the voxel around the place itself.
        if (is_surface(middle)) return color_at(*source_.map, middle);
        float best = 1e30f;
        uint8_t color = 0;
        for (int reach = 0; reach <= kReach && best > static_cast<float>(reach) - 0.5f; ++reach)
            for_each_cell({2 * reach + 1, 2 * reach + 1, 2 * reach + 1}, [&](Vec3i d) {
                d = d - Vec3i{reach, reach, reach};
                if (std::max({std::abs(d.x), std::abs(d.y), std::abs(d.z)}) != reach || !is_surface(middle + d)) return;
                if (const float away = length(to_float(middle + d) + Vec3f{0.5f, 0.5f, 0.5f} - at); away < best) {
                    best = away;
                    color = color_at(*source_.map, middle + d);
                }
            });
        return color;
    }

    const TextureSource& source_;
    int texels_;
    std::vector<Vec3f> normals_;
    std::vector<size_t> sides_;
    std::vector<std::vector<uint32_t>> beside_;
};

// Fills what is empty from the texels around it.
void grow(std::vector<uint8_t>& colors, int width, int height) {
    const auto across = static_cast<size_t>(width);
    // The two rows above as they were, with nothing around the image.
    std::vector<uint8_t> above(across + 2), here(across + 2), below(across + 2);
    const auto read = [&](std::vector<uint8_t>& row, int y) {
        if (y < height) std::copy_n(colors.begin() + static_cast<std::ptrdiff_t>(y) * width, across, row.begin() + 1);
        else std::fill(row.begin(), row.end(), uint8_t{0});
    };
    read(below, 0);
    for (int y = 0; y < height; ++y) {
        std::swap(above, here);
        std::swap(here, below);
        read(below, y + 1);
        for (size_t x = 1; x <= across; ++x) {
            uint8_t& to = colors[static_cast<size_t>(y) * across + x - 1];
            // Straight neighbors first.
            for (const uint8_t from : {here[x - 1], here[x + 1], above[x], below[x], above[x - 1], above[x + 1], below[x - 1], below[x + 1]})
                if (to == 0) to = from;
        }
    }
}

void fill_free(Unwrapped& image) {
    const auto width = static_cast<size_t>(image.width);
    const auto each_beside = [&](size_t at, const auto& f) {
        if (at % width != 0) f(at - 1);
        if (at % width != width - 1) f(at + 1);
        if (at >= width) f(at - width);
        if (at + width < image.colors.size()) f(at + width);
    };
    // Only the outermost texels, since all of them would take many times the memory of the image.
    std::vector<size_t> front, next;
    for (size_t i = 0; i < image.colors.size(); ++i) {
        bool open = false;
        if (image.colors[i]) each_beside(i, [&](size_t other) { open = open || image.colors[other] == 0; });
        if (open) front.push_back(i);
    }
    for (; !front.empty(); std::swap(front, next)) {
        next.clear();
        for (const size_t at : front)
            each_beside(at, [&](size_t other) {
                if (image.colors[other]) return;
                image.colors[other] = image.colors[at];
                next.push_back(other);
            });
    }
}

// Finds places in an image.
class Sheet {
public:
    Sheet(int width, int height) : width_(width), height_(height), free_(width, height) {
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x) free_.set(x, y);
    }

    bool place(Piece& piece) {
        std::vector<Bits::Run> runs = piece.covered.runs();
        // Long ones leave the fewest places to look at.
        std::stable_sort(runs.begin(), runs.end(), [](const Bits::Run& a, const Bits::Run& b) { return a.length > b.length; });
        const int step = std::max(1, std::min(piece.width, piece.height) / 32);
        const auto [size, added] = sizes_.try_emplace({piece.width, piece.height});
        // A place that was too small for a piece of this size stays too small for the next.
        auto& [x, y, row] = size->second;
        if (added) {
            row.resize(free_.row(0).size());
            for (int i = 0; i + piece.width <= width_; i += step) row[static_cast<size_t>(i) / 64] |= uint64_t{1} << (i % 64);
        }
        for (; y + piece.height <= height_; y += step, x = 0) {
            const std::optional<int> found = first_place(row, runs, x, y, piece.width < kSmall ? 8 : row.size());
            if (!found) continue;
            piece.x = x = *found;
            piece.y = y;
            for (const Bits::Run& run : runs) free_.clear({x + run.x, y + run.y, run.length});
            return true;
        }
        return false;
    }

private:
    static constexpr int kSmall = 128;
    struct Tried {
        int x = 0, y = 0;
        std::vector<uint64_t> row;  // the places to try in each row
    };

    // The first of these places in a row, from `first` on, where all runs fit. Takes some words at a time, since small pieces mostly end up side by side.
    std::optional<int> first_place(const std::vector<uint64_t>& row, const std::vector<Bits::Run>& runs, int first, int y, size_t together) {
        const size_t words = std::min(together + kSmall / 64 + 1, row.size());
        for (std::vector<uint64_t>* bits : {&places_, &begins_, &next_}) bits->resize(words);
        for (size_t word = static_cast<size_t>(first) / 64; word < row.size(); word += together) {
            std::fill(std::copy_n(row.begin() + static_cast<std::ptrdiff_t>(word), std::min(together, row.size() - word), places_.begin()), places_.end(), 0);
            if (word == static_cast<size_t>(first) / 64) places_.front() &= ~uint64_t{0} << (first % 64);
            if (!std::all_of(runs.begin(), runs.end(), [&](const Bits::Run& run) { return keep_fitting(run, y, word); })) continue;
            const auto found = std::find_if(places_.begin(), places_.end(), [](uint64_t bits) { return bits != 0; });
            return static_cast<int>(word + static_cast<size_t>(found - places_.begin())) * 64 + std::countr_zero(*found);
        }
        return std::nullopt;
    }

    // Leaves the places, counted from this word on, where the run fits too. False when there are none.
    bool keep_fitting(const Bits::Run& run, int y, size_t word) {
        // One bit wherever a run of this length can begin.
        const std::span<const uint64_t> row = free_.row(y + run.y);
        const size_t from = std::min(word + static_cast<size_t>(run.x) / 64, row.size()), there = std::min(begins_.size(), row.size() - from);
        std::fill(std::copy_n(row.begin() + static_cast<std::ptrdiff_t>(from), there, begins_.begin()), begins_.end(), 0);
        for (int length = 1; length < run.length;) {
            const int more = std::min(length, run.length - length);
            common(begins_, begins_, more, next_);
            std::swap(begins_, next_);
            length += more;
        }
        common(places_, begins_, run.x % 64, next_);
        std::swap(places_, next_);
        return std::any_of(places_.begin(), places_.end(), [](uint64_t bits) { return bits != 0; });
    }

    int width_, height_;
    Bits free_;
    std::vector<uint64_t> places_, begins_, next_;
    std::map<std::pair<int, int>, Tried> sizes_;
};

// Finds the smallest image that holds all pieces, and their places in it.
std::pair<int, int> arrange(std::vector<Piece*>& pieces, const StopFlag& stop) {
    std::sort(pieces.begin(), pieces.end(), [](const Piece* a, const Piece* b) {
        return std::tuple(std::max(a->width, a->height), a->width) > std::tuple(std::max(b->width, b->height), b->width);
    });
    size_t taken = 0;
    for (const Piece* p : pieces) taken += p->covered.count();
    int width = 16, height = 16;
    const auto grow = [&] { (width == height ? width : height) *= 2; };
    while (static_cast<size_t>(width) * static_cast<size_t>(height) < taken) grow();
    for (; width <= kLargest; grow()) {
        Sheet sheet(width, height);
        const auto place = [&](Piece* p) {
            go_on_unless(stop);
            return sheet.place(*p);
        };
        if (std::all_of(pieces.begin(), pieces.end(), place)) return {width, height};
    }
    throw too_large();
}

// Colors the texels of all pieces. Large ones are shared by several threads.
void paint(const std::vector<Shape>& shapes, std::vector<Piece>& pieces, const StopFlag& stop) {
    struct Part {
        Piece* piece;
        size_t first, count;  // triangles
        Rows rows;
    };
    constexpr int64_t kTogether = 1 << 14;  // texels
    std::vector<Part> parts;
    for (Piece& p : pieces) {
        p.colors.assign(static_cast<size_t>(p.width) * static_cast<size_t>(p.height), 0);
        const Rows all{p.low, p.low + p.height};
        int64_t texels = kTogether;
        for (size_t i = 0; i < p.triangles.size(); ++i) {
            const auto [first, end] = rows_of(shapes[p.source].flat(p.triangles[i]));
            const int64_t own = int64_t{end - first} * p.width;
            if (texels + own > kTogether) {
                parts.push_back({&p, i, 0, all});
                texels = 0;
            }
            texels += own;
            ++parts.back().count;
            if (own <= kTogether) continue;
            const int step = std::max(static_cast<int>(kTogether / p.width), 1);
            parts.pop_back();
            for (int y = first; y < end; y += step) parts.push_back({&p, i, 1, {y, std::min(y + step, end)}});
        }
    }
    parallel_for(static_cast<int>(parts.size()), [&](int i) {
        if (stop) return;
        const Part& part = parts[static_cast<size_t>(i)];
        shapes[part.piece->source].paint(*part.piece, std::span(part.piece->triangles).subspan(part.first, part.count), part.rows);
    });
    parallel_for(static_cast<int>(pieces.size()), [&](int i) {
        if (stop) return;
        Piece& p = pieces[static_cast<size_t>(i)];
        shapes[p.source].paint_edges(p);
        p.covered.grow();
        grow(p.colors, p.width, p.height);
    });
}

}  // namespace

Unwrapped unwrap(std::span<const TextureSource> sources, int texels_per_voxel, const StopFlag& stop) {
    if (texels_per_voxel < 1) throw InvalidArgument("a voxel needs at least one texel");
    std::vector<Shape> shapes;
    double area = 0.0;
    for (const TextureSource& source : sources) area += shapes.emplace_back(source, texels_per_voxel).area();
    if (area > double{kLargest} * kLargest) throw too_large();
    std::vector<Piece> pieces;
    for (size_t i = 0; i < shapes.size(); ++i)
        for (Piece& p : shapes[i].pieces(i, stop)) pieces.push_back(std::move(p));
    paint(shapes, pieces, stop);
    go_on_unless(stop);
    std::vector<Piece*> order;
    for (Piece& p : pieces) order.push_back(&p);
    Unwrapped out;
    std::tie(out.width, out.height) = arrange(order, stop);
    out.colors.resize(static_cast<size_t>(out.width) * static_cast<size_t>(out.height));
    out.meshes.resize(sources.size());
    for (const Piece& p : pieces) {
        // Up on the model is up on the image, whose first row is on top.
        const int bottom = out.height - 1 - p.y;
        for (int y = 0; y < p.height; ++y)
            for (int x = 0; x < p.width; ++x)
                if (const uint8_t c = p.colors[static_cast<size_t>(y) * static_cast<size_t>(p.width) + static_cast<size_t>(x)]) out.colors[static_cast<size_t>(bottom - y) * static_cast<size_t>(out.width) + static_cast<size_t>(p.x + x)] = c;
        TexturedMesh& mesh = out.meshes[p.source];
        const TriangleMesh& from = sources[p.source].mesh;
        std::map<std::tuple<uint32_t, float, float, float>, uint32_t> ids;
        for (const uint32_t t : p.triangles)
            for (const uint32_t point : from.triangles[t]) {
                const Vec3f n = shapes[p.source].normal(t);
                const auto [it, added] = ids.try_emplace({point, n.x, n.y, n.z}, static_cast<uint32_t>(mesh.points.size()));
                mesh.indices.push_back(it->second);
                if (!added) continue;
                const Flat f = shapes[p.source].flat(from.points[point], p.side);
                mesh.points.push_back(from.points[point]);
                mesh.normals.push_back(n);
                mesh.uvs.push_back({static_cast<float>((f.x - p.left + p.x) / out.width), static_cast<float>(1.0 - (f.y - p.low + p.y) / out.height)});
            }
    }
    fill_free(out);
    return out;
}

}  // namespace vxl
