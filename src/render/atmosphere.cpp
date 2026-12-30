#include "atmosphere.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "core/parallel.hpp"

namespace vxl {
namespace {

constexpr float kPi = std::numbers::pi_v<float>;
constexpr double kGround = 6360e3, kTop = 6460e3;
constexpr double kAirHeight = 8000.0, kHazeHeight = 1200.0, kOzoneCenter = 25e3, kOzoneSpread = 15e3;
constexpr float kDefaultAmount = 0.4f, kGroundAlbedo = 0.3f;
// Stands in for light scattered more than once.
constexpr float kRepeatedScattering = 2.0f;

struct Densities {
    float air, haze, ozone;
};

Densities densities_at(double height) {
    return {static_cast<float>(std::exp(-height / kAirHeight)), static_cast<float>(std::exp(-height / kHazeHeight)),
            static_cast<float>(std::max(0.0, 1.0 - std::abs(height - kOzoneCenter) / kOzoneSpread))};
}

Vec3f extinction(const Atmosphere& a, const Densities& d) { return a.rayleigh * d.air + a.mie * (d.haze * 1.11f) + a.ozone * d.ozone; }

Vec3f transmitted(Vec3f depth) { return {std::exp(-depth.x), std::exp(-depth.y), std::exp(-depth.z)}; }

// Distance to a sphere around the planet's center from radius r, for a ray with the given cosine to the zenith. Negative when missed.
double sphere_distance(double r, double cosine, double sphere, bool far_side) {
    const double b = r * cosine, inside = b * b - r * r + sphere * sphere;
    if (inside < 0.0) return -1.0;
    return -b + (far_side ? 1.0 : -1.0) * std::sqrt(inside);
}

Vec3f sun_transmittance(const Atmosphere& a, double r, double cosine) {
    if (cosine < 0.0 && sphere_distance(r, cosine, kGround, false) > 0.0) return {};
    constexpr int kSteps = 24;
    const double step = sphere_distance(r, cosine, kTop, true) / kSteps;
    Vec3f depth;
    for (int i = 0; i < kSteps; ++i) {
        const double t = (i + 0.5) * step;
        const double height = std::sqrt(r * r + t * t + 2.0 * r * t * cosine) - kGround;
        depth = depth + extinction(a, densities_at(std::max(height, 0.0))) * static_cast<float>(step);
    }
    return transmitted(depth);
}

// Transmittance toward the sun for points at each height, over the cosine of the sun's angle there.
class SunTable {
public:
    explicit SunTable(const Atmosphere& a) : cells_(kHeights * kAngles) {
        parallel_for(kHeights, [&](int h) {
            const double u = static_cast<double>(h) / (kHeights - 1);
            for (int c = 0; c < kAngles; ++c)
                cells_[static_cast<size_t>(h * kAngles + c)] = sun_transmittance(a, kGround + 1.0 + u * u * (kTop - kGround - 2.0), static_cast<double>(c) / (kAngles - 1) * 1.3 - 0.3);
        });
    }
    Vec3f at(double height, double cosine) const {
        const double h = std::clamp(std::sqrt(height / (kTop - kGround)), 0.0, 1.0) * (kHeights - 1), c = std::clamp((cosine + 0.3) / 1.3, 0.0, 1.0) * (kAngles - 1);
        const int h0 = std::min(static_cast<int>(h), kHeights - 2), c0 = std::min(static_cast<int>(c), kAngles - 2);
        const auto fh = static_cast<float>(h - h0), fc = static_cast<float>(c - c0);
        const auto cell = [&](int i, int j) { return cells_[static_cast<size_t>((h0 + i) * kAngles + c0 + j)]; };
        return (cell(0, 0) * (1.0f - fc) + cell(0, 1) * fc) * (1.0f - fh) + (cell(1, 0) * (1.0f - fc) + cell(1, 1) * fc) * fh;
    }

private:
    static constexpr int kHeights = 48, kAngles = 256;
    std::vector<Vec3f> cells_;
};

}  // namespace

Atmosphere atmosphere_of(const RenderSettings& s) {
    return {s.rayleigh_color * (33.1e-6f * s.rayleigh / kDefaultAmount), s.mie_color * (4e-6f * s.mie / kDefaultAmount),
            s.ozone_color * (1.88e-6f * s.ozone / kDefaultAmount), std::clamp(s.mie_forward, -0.99f, 0.99f), s.sun_elevation * kPi / 180.0f};
}

Vec3f sun_tint(const Atmosphere& a) {
    const Vec3f now = sun_transmittance(a, kGround + 1.0, std::sin(static_cast<double>(a.elevation))), overhead = sun_transmittance(a, kGround + 1.0, 1.0);
    return {now.x / std::max(overhead.x, 1e-6f), now.y / std::max(overhead.y, 1e-6f), now.z / std::max(overhead.z, 1e-6f)};
}

SkyImage sky_of(const Atmosphere& a) {
    constexpr int kWidth = 512, kHeight = 256, kSteps = 32;
    SkyImage out{kWidth, kHeight, std::vector<float>(static_cast<size_t>(kWidth) * kHeight * 3)};
    const SunTable table(a);
    const Vec3f sun{std::cos(a.elevation), 0.0f, std::sin(a.elevation)};
    const double r = kGround + 1.0;
    parallel_for(kHeight, [&](int y) {
        const double theta = std::numbers::pi * (y + 0.5) / kHeight, up = std::cos(theta), across = std::sin(theta);
        const double ground = up < 0.0 ? sphere_distance(r, up, kGround, false) : -1.0;
        const double reach = ground > 0.0 ? ground : sphere_distance(r, up, kTop, true);
        // Both halves mirror each other around the sun.
        for (int x = 0; x < kWidth / 2; ++x) {
            const double phi = 2.0 * std::numbers::pi * (x + 0.5) / kWidth;
            const auto along = static_cast<double>(sun.x) * across * std::cos(phi), cosine = along + static_cast<double>(sun.z) * up;
            const float c = static_cast<float>(cosine), g = a.forward;
            const float air_phase = 3.0f / (16.0f * kPi) * (1.0f + c * c);
            const float haze_phase = (1.0f - g * g) / (4.0f * kPi * std::pow(1.0f + g * g - 2.0f * g * c, 1.5f));
            Vec3f light, depth;
            const auto sun_at = [&](double t) {
                const double radius = std::sqrt(r * r + t * t + 2.0 * r * t * up);
                return std::pair{radius - kGround, (r * static_cast<double>(sun.z) + t * cosine) / radius};
            };
            double from = 0.0;
            for (int i = 0; i < kSteps; ++i) {
                // Short steps nearby, where haze is dense.
                const double to = reach * std::pow((i + 1.0) / kSteps, 2.0), step = to - from;
                const auto [height, sun_cosine] = sun_at(from + step * 0.5);
                const Densities d = densities_at(std::max(height, 0.0));
                const Vec3f half = extinction(a, d) * static_cast<float>(step * 0.5);
                const Vec3f scattered = a.rayleigh * (d.air * air_phase) + a.mie * (d.haze * haze_phase);
                light = light + transmitted(depth + half) * table.at(std::max(height, 0.0), sun_cosine) * scattered * static_cast<float>(step);
                depth = depth + half * 2.0f;
                from = to;
            }
            if (ground > 0.0) light = light + transmitted(depth) * table.at(0.0, static_cast<double>(sun.z)) * (kGroundAlbedo / kPi * std::max(sun.z, 0.0f));
            for (const int column : {x, kWidth - 1 - x})
                for (int channel = 0; channel < 3; ++channel) out.rgb[static_cast<size_t>((y * kWidth + column) * 3 + channel)] = light[channel] * kRepeatedScattering;
        }
    });
    return out;
}

}  // namespace vxl
