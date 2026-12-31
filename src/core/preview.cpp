#include "preview.hpp"

#include <algorithm>
#include <cmath>

#include "format/parallel.hpp"

namespace vxl {
namespace {

constexpr int kBand = 32;  // rows drawn by one thread

struct Corner {
    float x = 0.0f, y = 0.0f, depth = 0.0f;
    Uv uv;
};
struct Drawn {
    std::array<Corner, 3> corners;
    float light = 0.0f;
    float low = 0.0f, high = 0.0f;  // rows
    bool clear = false;
};

float side(const Corner& a, const Corner& b, float x, float y) { return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x); }

Rgba mixed(Rgba under, Rgba over, float share) {
    const auto mix = [&](uint8_t a, uint8_t b) { return static_cast<uint8_t>(std::lround(static_cast<float>(a) + (static_cast<float>(b) - static_cast<float>(a)) * share)); };
    return {mix(under.r, over.r), mix(under.g, over.g), mix(under.b, over.b), static_cast<uint8_t>(std::max(static_cast<int>(under.a), static_cast<int>(std::lround(share * 255.0f))))};
}

}  // namespace

Image preview_of(const GameModel& model, const Image& texture, const PreviewView& view, int width, int height) {
    const Vec3f right{std::cos(view.turn), std::sin(view.turn), 0.0f}, forward{-std::sin(view.turn) * std::cos(view.tilt), std::cos(view.turn) * std::cos(view.tilt), -std::sin(view.tilt)}, up = cross(right, forward);
    Vec3f low{1e30f, 1e30f, 1e30f}, high = -low;
    // Of the whole animation, so that the picture stays still while it plays.
    for (const GameObject& object : model.objects)
        for (const TexturedMesh* mesh : {&object.levels[view.level].solid, &object.levels[view.level].clear}) {
            Vec3f mesh_low{1e30f, 1e30f, 1e30f}, mesh_high = -mesh_low;
            for (const Vec3f p : mesh->points) {
                mesh_low = min(mesh_low, p);
                mesh_high = max(mesh_high, p);
            }
            for (const GameObject::Place& place : object.places)
                for (const GameObject::Stand& stand : place.stands) {
                    low = min(low, mesh_low + stand.at);
                    high = max(high, mesh_high + stand.at);
                }
        }
    const Vec3f middle = (low + high) * 0.5f, extent = high - low;
    const float scale = view.zoom * static_cast<float>(std::min(width, height)) / std::max(length(extent), 1e-6f);

    std::vector<Drawn> drawn;
    const auto draw = [&](const TexturedMesh& mesh, Vec3f at, bool clear) {
        for (size_t i = 0; i < mesh.indices.size(); i += 3) {
            const Vec3f n = mesh.normals[mesh.indices[i]];
            if (dot(n, forward) >= 0.0f) continue;
            Drawn d;
            for (size_t k = 0; k < 3; ++k) {
                const uint32_t v = mesh.indices[i + k];
                const Vec3f p = mesh.points[v] + at - middle;
                // Rows go down, so the corners turn the other way.
                d.corners[2 - k] = {static_cast<float>(width) * 0.5f + dot(p, right) * scale, static_cast<float>(height) * 0.5f - dot(p, up) * scale, dot(p, forward), mesh.uvs[v]};
            }
            d.light = 0.62f + 0.38f * dot(n, normalize(right * -0.45f + up * 0.75f - forward * 0.5f));
            d.low = std::min({d.corners[0].y, d.corners[1].y, d.corners[2].y});
            d.high = std::max({d.corners[0].y, d.corners[1].y, d.corners[2].y});
            d.clear = clear;
            drawn.push_back(d);
        }
    };
    for (const GameObject& object : model.objects)
        for (const GameObject::Place& place : object.places) {
            const GameObject::Stand& stand = place.stand(view.frame);
            if (!stand.shown) continue;
            draw(object.levels[view.level].solid, stand.at, false);
            draw(object.levels[view.level].clear, stand.at, true);
        }

    Image out{width, height, std::vector<Rgba>(static_cast<size_t>(width) * static_cast<size_t>(height))};
    std::vector<float> depths(out.pixels.size(), 1e30f);
    parallel_for((height + kBand - 1) / kBand, [&](int band) {
        const int first = band * kBand, last = std::min(first + kBand, height);
        for (const bool clear : {false, true})
            for (const Drawn& d : drawn) {
                if (d.clear != clear || d.high < static_cast<float>(first) || d.low > static_cast<float>(last)) continue;
                const auto& [a, b, c] = d.corners;
                const float whole = side(a, b, c.x, c.y);
                if (whole <= 0.0f) continue;
                const int from = std::max(static_cast<int>(std::min({a.x, b.x, c.x})), 0), to = std::min(static_cast<int>(std::max({a.x, b.x, c.x})) + 1, width);
                const std::array lengths{std::hypot(c.x - b.x, c.y - b.y), std::hypot(a.x - c.x, a.y - c.y), std::hypot(b.x - a.x, b.y - a.y)};
                for (int y = std::max(static_cast<int>(d.low), first); y < std::min(static_cast<int>(d.high) + 1, last); ++y)
                    for (int x = from; x < to; ++x) {
                        const float px = static_cast<float>(x) + 0.5f, py = static_cast<float>(y) + 0.5f;
                        const std::array w{side(b, c, px, py), side(c, a, px, py), side(a, b, px, py)};
                        if (w[0] < 0.0f || w[1] < 0.0f || w[2] < 0.0f) continue;
                        const auto blend = [&](float va, float vb, float vc) { return (va * w[0] + vb * w[1] + vc * w[2]) / whole; };
                        const float depth = blend(a.depth, b.depth, c.depth);
                        const size_t at = static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x);
                        if (depth >= depths[at]) continue;
                        if (!clear) depths[at] = depth;
                        const auto texel = [](float uv, int size) { return std::clamp(static_cast<int>(uv * static_cast<float>(size)), 0, size - 1); };
                        const Rgba t = texture.at(texel(blend(a.uv.x, b.uv.x, c.uv.x), texture.width), texel(blend(a.uv.y, b.uv.y, c.uv.y), texture.height));
                        const auto lit = [&](uint8_t v) { return static_cast<uint8_t>(std::clamp(static_cast<float>(v) * d.light, 0.0f, 255.0f)); };
                        Rgba color{lit(t.r), lit(t.g), lit(t.b), 255};
                        if (view.wires && std::min({w[0] / lengths[0], w[1] / lengths[1], w[2] / lengths[2]}) < 0.75f) color = mixed(color, {255, 255, 255, 255}, 0.55f);
                        out.pixels[at] = clear ? mixed(out.pixels[at], color, static_cast<float>(t.a) / 255.0f) : color;
                    }
            }
    });
    return out;
}

}  // namespace vxl
