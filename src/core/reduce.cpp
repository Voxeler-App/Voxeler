#include "reduce.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

#include "mesh.hpp"

namespace vxl {
namespace {

constexpr double kFlat = 1e-3;   // On the grid, whatever changes the shape costs at least 1.
constexpr double kEven = 1e-12;  // prefers short edges among equals
constexpr double kLeastArea = 1e-7;

struct CellHash {
    size_t operator()(Vec3i p) const {
        uint64_t h = 0;
        for (int a = 0; a < 3; ++a) h = (h ^ static_cast<uint32_t>(p[a])) * 0x9e3779b97f4a7c15u;
        return static_cast<size_t>(h ^ h >> 32);
    }
};

template <typename F>
void walk(Vec3i from, Vec3i to, const F& f) {
    const Vec3i way = to - from;
    const int steps = std::max({std::abs(way.x), std::abs(way.y), std::abs(way.z)});
    for (int i = 0; i < steps; ++i) f(from + way / steps * i);
}

std::array<double, 3> minus(const std::array<double, 3>& a, const std::array<double, 3>& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
double dot(const std::array<double, 3>& a, const std::array<double, 3>& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
// Twice the area, along the normal.
std::array<double, 3> facing(const std::array<double, 3>& a, const std::array<double, 3>& b, const std::array<double, 3>& c) {
    const auto u = minus(b, a), v = minus(c, a);
    return {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
}

// Cuts a rectangle with extra points along its sides into triangles that use every point.
void cut(std::vector<Vec3i> corners, std::vector<uint32_t> ids, std::vector<std::array<uint32_t, 3>>& out) {
    const auto bent = [&](size_t i, size_t j, size_t k) { return cross(corners[j] - corners[i], corners[k] - corners[i]) != Vec3i{}; };
    const auto flat_without = [&](size_t skip) {
        std::vector<size_t> rest;
        for (size_t i = 0; i < corners.size(); ++i)
            if (i != skip) rest.push_back(i);
        for (size_t i = 2; i < rest.size(); ++i)
            if (bent(rest[0], rest[1], rest[i])) return false;
        return true;
    };
    while (corners.size() > 3) {
        const size_t n = corners.size();
        size_t ear = 0;
        while (!bent((ear + n - 1) % n, ear, (ear + 1) % n) || flat_without(ear)) ++ear;
        out.push_back({ids[(ear + n - 1) % n], ids[ear], ids[(ear + 1) % n]});
        corners.erase(corners.begin() + static_cast<std::ptrdiff_t>(ear));
        ids.erase(ids.begin() + static_cast<std::ptrdiff_t>(ear));
    }
    out.push_back({ids[0], ids[1], ids[2]});
}

}  // namespace

TriangleMesh surface_of(const BrickMap& map, const std::array<bool, 256>& inside) {
    const std::vector<Quad> quads = outline(map, inside);
    std::unordered_map<Vec3i, uint32_t, CellHash> ids;
    TriangleMesh out;
    for (const Quad& q : quads)
        for (const Vec3i c : q.corners)
            if (ids.try_emplace(c, static_cast<uint32_t>(out.points.size())).second) out.points.push_back(to_float(c));
    std::vector<Vec3i> corners;
    std::vector<uint32_t> used;
    for (const Quad& q : quads) {
        corners.clear();
        used.clear();
        for (size_t i = 0; i < 4; ++i)
            walk(q.corners[i], q.corners[(i + 1) % 4], [&](Vec3i p) {
                const auto found = ids.find(p);
                if (found == ids.end()) return;
                corners.push_back(p);
                used.push_back(found->second);
            });
        cut(corners, used, out.triangles);
    }
    return out;
}

Reducer::Error& Reducer::Error::operator+=(const Error& o) {
    for (size_t i = 0; i < m.size(); ++i) m[i] += o.m[i];
    return *this;
}

double Reducer::Error::at(const Point& p) const {
    const auto [x, y, z] = p;
    return m[0] * x * x + 2 * m[1] * x * y + 2 * m[2] * x * z + 2 * m[3] * x + m[4] * y * y + 2 * m[5] * y * z + 2 * m[6] * y + m[7] * z * z + 2 * m[8] * z + m[9];
}

Reducer::Reducer(const TriangleMesh& mesh) : errors_(mesh.points.size()), ages_(mesh.points.size()), triangles_(mesh.triangles), gone_(mesh.triangles.size()), around_(mesh.points.size()), left_(mesh.triangles.size()) {
    points_.reserve(mesh.points.size());
    for (const Vec3f p : mesh.points) points_.push_back({p.x, p.y, p.z});
    for (uint32_t t = 0; t < triangles_.size(); ++t) {
        const auto [a, b, c] = triangles_[t];
        Point n = facing(points_[a], points_[b], points_[c]);
        const double area = std::sqrt(dot(n, n));
        if (area <= 0.0) throw InvalidArgument("the mesh has a triangle without area");
        for (double& v : n) v /= area;
        const double d = -dot(n, points_[a]);
        Error plane{{n[0] * n[0], n[0] * n[1], n[0] * n[2], n[0] * d, n[1] * n[1], n[1] * n[2], n[1] * d, n[2] * n[2], n[2] * d, d * d}};
        for (double& v : plane.m) v *= area;
        for (const uint32_t p : {a, b, c}) {
            errors_[p] += plane;
            around_[p].push_back(t);
        }
    }
    for (const auto& t : triangles_)
        for (size_t i = 0; i < 3; ++i)
            if (t[i] < t[(i + 1) % 3]) queue_.push_back(merge_of(t[i], t[(i + 1) % 3]));
    std::make_heap(queue_.begin(), queue_.end(), std::greater<>{});
}

Reducer::Merge Reducer::merge_of(uint32_t a, uint32_t b) const {
    Error both = errors_[a];
    both += errors_[b];
    const Point apart = minus(points_[a], points_[b]);
    const double even = kEven * dot(apart, apart);
    Merge best{std::max(both.at(points_[a]), 0.0) + even, a, b, ages_[a] + ages_[b], points_[a]};
    const auto consider = [&](const Point& p) {
        if (const double cost = std::max(both.at(p), 0.0) + even; cost < best.cost) {
            best.cost = cost;
            best.to = p;
        }
    };
    consider(points_[b]);
    if (best.cost <= kFlat) return best;
    const auto& m = both.m;
    const double c0 = m[4] * m[7] - m[5] * m[5], c1 = m[2] * m[5] - m[1] * m[7], c2 = m[1] * m[5] - m[2] * m[4], whole = m[0] * c0 + m[1] * c1 + m[2] * c2;
    const double size = m[0] + m[4] + m[7];
    if (std::abs(whole) < 1e-4 * size * size * size) return best;
    const Point p{-(c0 * m[3] + c1 * m[6] + c2 * m[8]) / whole, -(c1 * m[3] + (m[0] * m[7] - m[2] * m[2]) * m[6] + (m[1] * m[2] - m[0] * m[5]) * m[8]) / whole,
                  -(c2 * m[3] + (m[1] * m[2] - m[0] * m[5]) * m[6] + (m[0] * m[4] - m[1] * m[1]) * m[8]) / whole};
    if (const Point away = minus(p, points_[a]); dot(away, away) <= 4.0 * dot(apart, apart)) consider(p);
    return best;
}

void Reducer::offer(const Merge& m) {
    queue_.push_back(m);
    std::push_heap(queue_.begin(), queue_.end(), std::greater<>{});
}

std::vector<uint32_t> Reducer::neighbors(uint32_t point) const {
    std::vector<uint32_t> out;
    for (const uint32_t t : around_[point])
        for (const uint32_t p : triangles_[t])
            if (p != point) out.push_back(p);
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

bool Reducer::folds(uint32_t moved, uint32_t other, const Point& to) const {
    for (const uint32_t t : around_[moved]) {
        const auto& corners = triangles_[t];
        if (std::find(corners.begin(), corners.end(), other) != corners.end()) continue;
        std::array<Point, 3> now, then;
        for (size_t i = 0; i < 3; ++i) {
            now[i] = points_[corners[i]];
            then[i] = corners[i] == moved ? to : now[i];
        }
        const Point before = facing(now[0], now[1], now[2]), after = facing(then[0], then[1], then[2]);
        const double area = std::sqrt(dot(after, after));
        if (area < kLeastArea || dot(before, after) < 0.3 * area * std::sqrt(dot(before, before))) return true;
    }
    return false;
}

bool Reducer::allowed(const Merge& m) const {
    // Both points may only share the corners of the triangles between them. Otherwise the surface would tear or close a hole.
    std::vector<uint32_t> across;
    for (const uint32_t t : around_[m.a]) {
        const auto& c = triangles_[t];
        if (std::find(c.begin(), c.end(), m.b) == c.end()) continue;
        for (const uint32_t p : c)
            if (p != m.a && p != m.b) across.push_back(p);
    }
    std::sort(across.begin(), across.end());
    if (across.empty() || std::adjacent_find(across.begin(), across.end()) != across.end()) return false;
    const std::vector<uint32_t> a = neighbors(m.a), b = neighbors(m.b);
    std::vector<uint32_t> shared;
    std::set_intersection(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(shared));
    // A point needs three neighbors to be part of a body.
    if (a.size() + b.size() - 2 - shared.size() < 3) return false;
    return shared == across && !folds(m.a, m.b, m.to) && !folds(m.b, m.a, m.to);
}

void Reducer::apply(const Merge& m) {
    points_[m.a] = m.to;
    errors_[m.a] += errors_[m.b];
    for (const uint32_t t : around_[m.b]) {
        auto& corners = triangles_[t];
        if (std::find(corners.begin(), corners.end(), m.a) != corners.end()) {
            gone_[t] = true;
            --left_;
            for (const uint32_t p : corners)
                if (p != m.b) std::erase(around_[p], t);
        } else {
            std::replace(corners.begin(), corners.end(), m.b, m.a);
            around_[m.a].push_back(t);
        }
    }
    around_[m.b].clear();
    ++ages_[m.a];
    for (const uint32_t p : neighbors(m.a)) offer(merge_of(m.a, p));
}

void Reducer::run(size_t target, double limit) {
    std::vector<Merge> refused;
    while (left_ > target && !queue_.empty() && queue_.front().cost <= limit) {
        std::pop_heap(queue_.begin(), queue_.end(), std::greater<>{});
        const Merge m = queue_.back();
        queue_.pop_back();
        if (around_[m.a].empty() || around_[m.b].empty() || m.age != ages_[m.a] + ages_[m.b]) continue;
        if (allowed(m)) apply(m);
        else refused.push_back(m);
    }
    // What was impossible may work after the changes around it.
    for (const Merge& m : refused) offer(m);
}

void Reducer::flatten() {
    for (size_t before = left_ + 1; left_ < before;) {
        before = left_;
        run(0, kFlat);
    }
}

void Reducer::reduce_to(size_t target) {
    for (size_t before = left_ + 1; left_ > target && left_ < before;) {
        before = left_;
        run(target, 1e300);
    }
}

TriangleMesh Reducer::mesh() const {
    TriangleMesh out;
    std::vector<uint32_t> ids(points_.size());
    for (size_t p = 0; p < points_.size(); ++p) {
        if (around_[p].empty()) continue;
        ids[p] = static_cast<uint32_t>(out.points.size());
        out.points.push_back({static_cast<float>(points_[p][0]), static_cast<float>(points_[p][1]), static_cast<float>(points_[p][2])});
    }
    for (size_t t = 0; t < triangles_.size(); ++t)
        if (!gone_[t]) out.triangles.push_back({ids[triangles_[t][0]], ids[triangles_[t][1]], ids[triangles_[t][2]]});
    return out;
}

}  // namespace vxl
