#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <vector>

#include "brickmap.hpp"
#include "stop.hpp"

namespace vxl {

struct TriangleMesh {
    std::vector<Vec3f> points;
    std::vector<std::array<uint32_t, 3>> triangles;  // counter-clockwise seen from outside
};

// The surface all around the voxels of these colors. Watertight, and colors do not split it.
// Counted from the origin of the map, since a float cannot tell two cells far from the middle of the world apart.
TriangleMesh surface_of(const BrickMap& map, const std::array<bool, 256>& inside);

// Merges points, those that change the shape least first. Stops early where nothing can go without tearing or folding the surface.
// Points stay on their grid while the shape does.
class Reducer {
public:
    Reducer(const TriangleMesh& mesh, const StopFlag& stop);  // which leaves it as far as it is
    void flatten();  // drops what the shape does not need
    void reduce_to(size_t target);
    size_t triangles() const { return left_; }
    // About how far the surface has moved at most, by the planes that met in each point.
    double error() const { return error_; }
    TriangleMesh mesh() const;

private:
    using Point = std::array<double, 3>;
    // Sum of squared distances to planes, as a symmetric 4x4 matrix.
    struct Error {
        std::array<double, 10> m{};
        Error& operator+=(const Error& o);
        double at(const Point& p) const;
    };
    struct Merge {
        double cost = 0.0;
        uint32_t a = 0, b = 0, age = 0;
        Point to{};
        friend bool operator>(const Merge& x, const Merge& y) { return x.cost > y.cost; }
    };

    Merge merge_of(uint32_t a, uint32_t b) const;
    void offer(const Merge& m);
    bool allowed(const Merge& m) const;
    bool folds(uint32_t moved, uint32_t other, const Point& to) const;
    void apply(const Merge& m);
    void run(size_t target, double limit);
    std::vector<uint32_t> neighbors(uint32_t point) const;

    const StopFlag& stop_;
    std::vector<Point> points_;
    std::vector<Error> errors_;
    std::vector<uint32_t> ages_;  // how often each point changed
    std::vector<std::array<uint32_t, 3>> triangles_;
    std::vector<bool> gone_;
    std::vector<std::vector<uint32_t>> around_;  // triangles at a point
    std::vector<Merge> queue_;                   // a heap, cheapest first
    size_t left_ = 0;
    double error_ = 0.0;
};

}  // namespace vxl
