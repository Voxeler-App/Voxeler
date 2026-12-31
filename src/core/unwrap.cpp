#include "unwrap.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <map>
#include <tuple>
#include <unordered_map>

#include "parallel.hpp"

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

// Calls f(x, y) for each texel whose center is inside.
template <typename F>
void for_each_center(const FlatTriangle& t, const F& f) {
    const auto [left, right] = std::minmax({t[0].x, t[1].x, t[2].x});
    const auto [low, high] = std::minmax({t[0].y, t[1].y, t[2].y});
    for (int y = static_cast<int>(std::floor(low)); y < static_cast<int>(std::ceil(high)); ++y)
        for (int x = static_cast<int>(std::floor(left)); x < static_cast<int>(std::ceil(right)); ++x) {
            const Flat p{x + 0.5, y + 0.5};
            if (covers(t[0], t[1], p) && covers(t[1], t[2], p) && covers(t[2], t[0], p)) f(x, y);
        }
}

struct Piece {
    size_t source = 0, side = 0;
    std::vector<uint32_t> triangles;
    int left = 0, low = 0, width = 0, height = 0;  // in texels, before it gets its place
    std::vector<uint8_t> colors;                   // bottom row first, 0 outside of the surface
    int x = 0, y = 0;                              // its place, gap included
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

    // Connected triangles facing the same way. Where a piece would cover itself, another one begins.
    std::vector<Piece> pieces(size_t source) const {
        std::vector<Piece> out;
        std::vector<bool> placed(sides_.size());
        std::vector<uint32_t> reached;
        for (uint32_t first = 0; first < sides_.size(); ++first) {
            if (placed[first]) continue;
            Piece piece = framed(source, first, placed);
            std::vector<bool> used(static_cast<size_t>(piece.width) * static_cast<size_t>(piece.height));
            reached.assign(1, first);
            placed[first] = true;
            take(piece, first, used);
            for (size_t i = 0; i < reached.size(); ++i)
                for (const uint32_t next : beside_[reached[i]]) {
                    if (placed[next] || !take(piece, next, used)) continue;
                    placed[next] = true;
                    reached.push_back(next);
                }
            piece.triangles = reached;
            out.push_back(std::move(piece));
        }
        return out;
    }

    void paint(Piece& piece) const {
        piece.colors.assign(static_cast<size_t>(piece.width) * static_cast<size_t>(piece.height), 0);
        const auto paint_at = [&](uint32_t t, const FlatTriangle& f, Flat p) {
            const int x = std::clamp(static_cast<int>(std::floor(p.x)) - piece.left, 0, piece.width - 1), y = std::clamp(static_cast<int>(std::floor(p.y)) - piece.low, 0, piece.height - 1);
            uint8_t& to = piece.colors[static_cast<size_t>(y) * static_cast<size_t>(piece.width) + static_cast<size_t>(x)];
            if (to == 0) to = color_near(on_surface(t, f, p), normals_[t]);
        };
        for (const uint32_t t : piece.triangles) {
            const FlatTriangle f = flat(t);
            for_each_center(f, [&](int x, int y) { paint_at(t, f, {x + 0.5, y + 0.5}); });
        }
        // Slivers between the centers.
        for (const uint32_t t : piece.triangles) {
            const FlatTriangle f = flat(t);
            const Flat middle{(f[0].x + f[1].x + f[2].x) / 3.0, (f[0].y + f[1].y + f[2].y) / 3.0};
            for (size_t i = 0; i < 3; ++i) {
                const Flat a = f[i], b = f[(i + 1) % 3];
                const int steps = 1 + static_cast<int>(2.0 * std::max(std::abs(b.x - a.x), std::abs(b.y - a.y)));
                for (int s = 0; s <= steps; ++s) {
                    const double along = static_cast<double>(s) / steps;
                    const Flat p{a.x + (b.x - a.x) * along, a.y + (b.y - a.y) * along};
                    paint_at(t, f, {p.x + (middle.x - p.x) * 1e-3, p.y + (middle.y - p.y) * 1e-3});
                }
            }
        }
    }

private:
    // The size all reachable triangles would need.
    Piece framed(size_t source, uint32_t first, const std::vector<bool>& placed) const {
        std::vector<uint32_t> reached{first};
        std::unordered_map<uint32_t, bool> seen{{first, true}};
        Flat low{1e30, 1e30}, high{-1e30, -1e30};
        for (size_t i = 0; i < reached.size(); ++i) {
            for (const Flat p : flat(reached[i])) {
                low = {std::min(low.x, p.x), std::min(low.y, p.y)};
                high = {std::max(high.x, p.x), std::max(high.y, p.y)};
            }
            for (const uint32_t next : beside_[reached[i]])
                if (!placed[next] && seen.try_emplace(next, true).second) reached.push_back(next);
        }
        Piece piece;
        piece.source = source;
        piece.side = sides_[first];
        piece.left = static_cast<int>(std::floor(low.x));
        piece.low = static_cast<int>(std::floor(low.y));
        piece.width = std::max(static_cast<int>(std::ceil(high.x)) - piece.left, 1);
        piece.height = std::max(static_cast<int>(std::ceil(high.y)) - piece.low, 1);
        return piece;
    }

    bool take(const Piece& piece, uint32_t t, std::vector<bool>& used) const {
        std::vector<size_t> texels;
        bool free = true;
        for_each_center(flat(t), [&](int x, int y) {
            const size_t at = static_cast<size_t>(y - piece.low) * static_cast<size_t>(piece.width) + static_cast<size_t>(x - piece.left);
            free = free && !used[at];
            texels.push_back(at);
        });
        if (free)
            for (const size_t at : texels) used[at] = true;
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
        const Vec3f at = p - normal * 0.5f - to_float(source_.map->origin);
        const Vec3i middle = floor_to_int(at);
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
std::vector<uint8_t> grown(const std::vector<uint8_t>& colors, int width, int height) {
    std::vector<uint8_t> out = colors;
    const auto at = [&](int x, int y) { return x < 0 || y < 0 || x >= width || y >= height ? uint8_t{0} : colors[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)]; };
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            uint8_t& to = out[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)];
            // Straight neighbors first.
            for (const auto& [dx, dy] : {std::pair{-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-1, -1}, {1, -1}, {-1, 1}, {1, 1}})
                if (to == 0) to = at(x + dx, y + dy);
        }
    return out;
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

// Which texels of the image are taken, 64 to a word.
class Sheet {
public:
    Sheet(int width, int height) : width_(width), height_(height), words_(static_cast<size_t>(width) / 64 + 1), rows_(words_ * static_cast<size_t>(height)) {}

    bool place(Piece& piece) {
        const std::vector<uint64_t> mask = mask_of(piece);
        // A place that was too small for a piece of this size stays too small for the next.
        auto& [x, y] = tried_[{piece.width, piece.height}];
        const int step = std::max(1, std::min(piece.width, piece.height) / 32);
        for (; y + piece.height <= height_; y += step, x = 0)
            for (; x + piece.width <= width_; x += step)
                if (fits(piece, mask, x, y)) {
                    piece.x = x;
                    piece.y = y;
                    mark(piece, mask);
                    return true;
                }
        return false;
    }

private:
    static size_t words_of(const Piece& piece) { return (static_cast<size_t>(piece.width) + 63) / 64; }

    static std::vector<uint64_t> mask_of(const Piece& piece) {
        const size_t words = words_of(piece), width = static_cast<size_t>(piece.width);
        std::vector<uint64_t> mask(words * static_cast<size_t>(piece.height));
        for (size_t y = 0; y < static_cast<size_t>(piece.height); ++y)
            for (size_t x = 0; x < width; ++x)
                if (piece.colors[y * width + x]) mask[y * words + x / 64] |= uint64_t{1} << (x % 64);
        return mask;
    }

    // Calls f(word of the image, bits) until it returns false.
    template <typename F>
    bool each_word(const Piece& piece, const std::vector<uint64_t>& mask, int x, int y, const F& f) {
        const size_t words = words_of(piece), start = static_cast<size_t>(x) / 64;
        const int shift = x % 64;
        for (size_t row = 0; row < static_cast<size_t>(piece.height); ++row) {
            uint64_t* to = &rows_[(static_cast<size_t>(y) + row) * words_ + start];
            uint64_t carry = 0;
            for (size_t w = 0; w < words; ++w) {
                const uint64_t bits = mask[row * words + w];
                if (!f(to[w], bits << shift | carry)) return false;
                carry = shift ? bits >> (64 - shift) : 0;
            }
            if (carry && !f(to[words], carry)) return false;
        }
        return true;
    }
    bool fits(const Piece& piece, const std::vector<uint64_t>& mask, int x, int y) {
        return each_word(piece, mask, x, y, [](uint64_t taken, uint64_t bits) { return (taken & bits) == 0; });
    }
    void mark(const Piece& piece, const std::vector<uint64_t>& mask) {
        each_word(piece, mask, piece.x, piece.y, [](uint64_t& taken, uint64_t bits) {
            taken |= bits;
            return true;
        });
    }

    int width_, height_;
    size_t words_;
    std::vector<uint64_t> rows_;
    std::map<std::pair<int, int>, std::pair<int, int>> tried_;
};

// Finds the smallest image that holds all pieces, and their places in it.
std::pair<int, int> arrange(std::vector<Piece*>& pieces) {
    std::sort(pieces.begin(), pieces.end(), [](const Piece* a, const Piece* b) {
        return std::tuple(std::max(a->width, a->height), a->width) > std::tuple(std::max(b->width, b->height), b->width);
    });
    size_t taken = 0;
    for (const Piece* p : pieces) taken += p->colors.size() - static_cast<size_t>(std::count(p->colors.begin(), p->colors.end(), uint8_t{0}));
    int width = 16, height = 16;
    const auto grow = [&] { (width == height ? width : height) *= 2; };
    while (static_cast<size_t>(width) * static_cast<size_t>(height) < taken) grow();
    for (; width <= kLargest; grow()) {
        Sheet sheet(width, height);
        if (std::all_of(pieces.begin(), pieces.end(), [&](Piece* p) { return sheet.place(*p); })) return {width, height};
    }
    throw InvalidArgument("the texture would be larger than " + std::to_string(kLargest) + " pixels. Lower the pixels per voxel or the detail, or export fewer objects.");
}

}  // namespace

Unwrapped unwrap(std::span<const TextureSource> sources, int texels_per_voxel) {
    if (texels_per_voxel < 1) throw InvalidArgument("a voxel needs at least one texel");
    std::vector<Shape> shapes;
    std::vector<Piece> pieces;
    for (size_t i = 0; i < sources.size(); ++i) {
        shapes.emplace_back(sources[i], texels_per_voxel);
        for (Piece& p : shapes[i].pieces(i)) pieces.push_back(std::move(p));
    }
    parallel_for(static_cast<int>(pieces.size()), [&](int i) {
        Piece& p = pieces[static_cast<size_t>(i)];
        shapes[p.source].paint(p);
        // Room for the gap.
        const int width = p.width + 2 * kGap, height = p.height + 2 * kGap;
        std::vector<uint8_t> wide(static_cast<size_t>(width) * static_cast<size_t>(height));
        for (int y = 0; y < p.height; ++y) std::copy_n(p.colors.begin() + static_cast<std::ptrdiff_t>(y) * p.width, p.width, wide.begin() + static_cast<std::ptrdiff_t>(y + kGap) * width + kGap);
        p.colors = grown(wide, width, height);
        p.left -= kGap;
        p.low -= kGap;
        p.width = width;
        p.height = height;
    });
    std::vector<Piece*> order;
    for (Piece& p : pieces) order.push_back(&p);
    Unwrapped out;
    std::tie(out.width, out.height) = arrange(order);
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
