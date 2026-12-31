#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace vxl {

template <typename T>
struct Vec3 {
    T x{}, y{}, z{};

    constexpr T& operator[](int i) { return i == 0 ? x : (i == 1 ? y : z); }
    constexpr const T& operator[](int i) const { return i == 0 ? x : (i == 1 ? y : z); }

    friend constexpr bool operator==(const Vec3&, const Vec3&) = default;
    friend constexpr Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
    friend constexpr Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
    friend constexpr Vec3 operator*(Vec3 a, Vec3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
    friend constexpr Vec3 operator*(Vec3 a, T s) { return {a.x * s, a.y * s, a.z * s}; }
    friend constexpr Vec3 operator/(Vec3 a, T s) { return {a.x / s, a.y / s, a.z / s}; }
    constexpr Vec3 operator-() const { return {-x, -y, -z}; }
};

using Vec3i = Vec3<int>;
using Vec3f = Vec3<float>;

constexpr Vec3f to_float(Vec3i v) {
    return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
}
// Numbers too large for an int stop at a billion.
inline Vec3i floor_to_int(Vec3f v) {
    const auto whole = [](float f) { return static_cast<int>(std::floor(std::min(std::max(-1e9f, f), 1e9f))); };
    return {whole(v.x), whole(v.y), whole(v.z)};
}
template <typename T>
constexpr T dot(Vec3<T> a, Vec3<T> b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
template <typename T>
constexpr Vec3<T> cross(Vec3<T> a, Vec3<T> b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
template <typename T>
constexpr Vec3<T> min(Vec3<T> a, Vec3<T> b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
template <typename T>
constexpr Vec3<T> max(Vec3<T> a, Vec3<T> b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }
template <typename T>
constexpr Vec3<T> clamp(Vec3<T> v, Vec3<T> lo, Vec3<T> hi) { return min(max(v, lo), hi); }

inline float length(Vec3f v) { return std::sqrt(dot(v, v)); }
inline Vec3f normalize(Vec3f v) { return v / length(v); }
constexpr Vec3i unit_axis(int axis) { return {axis == 0 ? 1 : 0, axis == 1 ? 1 : 0, axis == 2 ? 1 : 0}; }
constexpr int64_t volume(Vec3i v) { return int64_t{v.x} * v.y * v.z; }
// Where a cell is in an array of this size, along x, then y, then z.
constexpr size_t offset_in(Vec3i size, Vec3i p) { return static_cast<size_t>(p.x) + static_cast<size_t>(size.x) * (static_cast<size_t>(p.y) + static_cast<size_t>(size.y) * static_cast<size_t>(p.z)); }
// Voxels have z up, files for other programs y.
template <typename T>
constexpr Vec3<T> y_up(Vec3<T> p) { return {p.x, p.z, -p.y}; }

struct CellHash {
    size_t operator()(Vec3i p) const {
        uint64_t h = 0;
        for (int a = 0; a < 3; ++a) h = (h ^ static_cast<uint32_t>(p[a])) * 0x9e3779b97f4a7c15u;
        return static_cast<size_t>(h ^ h >> 32);
    }
};

// Signed permutation matrix (one +-1 per row and column).
struct Rotation {
    std::array<Vec3i, 3> rows{Vec3i{1, 0, 0}, Vec3i{0, 1, 0}, Vec3i{0, 0, 1}};

    friend constexpr bool operator==(const Rotation&, const Rotation&) = default;
    constexpr Vec3i operator*(Vec3i v) const { return {dot(rows[0], v), dot(rows[1], v), dot(rows[2], v)}; }
    constexpr Vec3f operator*(Vec3f v) const {
        return {dot(to_float(rows[0]), v), dot(to_float(rows[1]), v), dot(to_float(rows[2]), v)};
    }
    constexpr Rotation transposed() const {
        return {{Vec3i{rows[0].x, rows[1].x, rows[2].x}, Vec3i{rows[0].y, rows[1].y, rows[2].y},
                 Vec3i{rows[0].z, rows[1].z, rows[2].z}}};
    }
    constexpr Rotation operator*(const Rotation& o) const {
        const Rotation t = o.transposed();
        Rotation r;
        for (int i = 0; i < 3; ++i) r.rows[static_cast<size_t>(i)] = {dot(rows[static_cast<size_t>(i)], t.rows[0]), dot(rows[static_cast<size_t>(i)], t.rows[1]), dot(rows[static_cast<size_t>(i)], t.rows[2])};
        return r;
    }
};

// Cells from lo up to, but not including, hi.
struct Box {
    Vec3i lo, hi;
    friend constexpr bool operator==(const Box&, const Box&) = default;
    constexpr Vec3i size() const { return hi - lo; }
};
constexpr Box box_between(Vec3i a, Vec3i b) { return {min(a, b), max(a, b) + Vec3i{1, 1, 1}}; }
constexpr Box overlap(const Box& a, const Box& b) { return {max(a.lo, b.lo), min(a.hi, b.hi)}; }
constexpr bool is_empty(const Box& b) { return b.lo.x >= b.hi.x || b.lo.y >= b.hi.y || b.lo.z >= b.hi.z; }
constexpr bool touches(const Box& a, const Box& b) { return !is_empty(overlap(a, b)); }
constexpr Box joined(const std::optional<Box>& a, const Box& b) { return a ? Box{min(a->lo, b.lo), max(a->hi, b.hi)} : b; }
constexpr Box moved(const Box& box, Vec3i delta) { return {box.lo + delta, box.hi + delta}; }
constexpr Box turned(const Box& box, const Rotation& turn) { return box_between(turn * box.lo, turn * (box.hi - Vec3i{1, 1, 1})); }
// How large something of this size is after a turn.
constexpr Vec3i turned_size(Vec3i size, const Rotation& turn) {
    const Vec3i t = turn * size;
    return max(t, -t);
}

}  // namespace vxl
