#include "document.hpp"

#include <algorithm>
#include <cmath>

namespace vxl {

Transform compose(const Transform& parent, const Transform& child) {
    return {parent.rotation * child.rotation, parent.rotation * child.translation + parent.translation};
}

Transform inverse(const Transform& t) {
    const Rotation r = t.rotation.transposed();
    return {r, -(r * t.translation)};
}

bool same_content(const Document& a, const Document& b) {
    const bool same_models = std::equal(a.models.begin(), a.models.end(), b.models.begin(), b.models.end(),
                                        [](const ModelPtr& x, const ModelPtr& y) { return x == y || *x == *y; });
    return same_models && a.version == b.version && a.palette == b.palette && (a.materials == b.materials || *a.materials == *b.materials) &&
           a.nodes == b.nodes && a.layers == b.layers && a.render_objects == b.render_objects &&
           a.extra_chunks == b.extra_chunks && a.cameras == b.cameras;
}

namespace {

Rgba from_hsl(float h, float s, float l) {
    const auto channel = [&](float n) {
        const float k = std::fmod(n + h * 12.0f, 12.0f);
        const float a = s * std::min(l, 1.0f - l);
        const float v = l - a * std::max(-1.0f, std::min({k - 3.0f, 9.0f - k, 1.0f}));
        return static_cast<uint8_t>(std::lround(v * 255.0f));
    };
    return {channel(0.0f), channel(8.0f), channel(4.0f), 255};
}

}  // namespace

// 15 vivid and 15 muted hue ramps of 8 shades, then a 15-step neutral ramp.
Palette starter_palette() {
    Palette p{};
    constexpr int kHues = 15;
    for (int i = 1; i <= 240; ++i) {
        const int ramp = (i - 1) / 8;
        const int shade = (i - 1) % 8;
        const float hue = static_cast<float>(ramp % kHues) / static_cast<float>(kHues);
        const float saturation = ramp < kHues ? 0.78f : 0.34f;
        const float light = 0.90f - 0.105f * static_cast<float>(shade);
        const float shifted = std::fmod(hue + 0.012f * static_cast<float>(shade), 1.0f);
        p[static_cast<size_t>(i)] = from_hsl(shifted, saturation, light);
    }
    for (int i = 241; i < 256; ++i) p[static_cast<size_t>(i)] = from_hsl(0.6f, 0.06f, 0.98f - 0.066f * static_cast<float>(i - 241));
    return p;
}

// Colors a .vox file implies when it has no RGBA chunk: a 6-level color cube without black, then four ramps.
Palette vox_fallback_palette() {
    Palette p{};
    size_t i = 1;
    for (int r = 5; r >= 0; --r)
        for (int g = 5; g >= 0; --g)
            for (int b = 5; b >= 0; --b)
                if (r + g + b > 0)
                    p[i++] = {static_cast<uint8_t>(r * 51), static_cast<uint8_t>(g * 51), static_cast<uint8_t>(b * 51), 255};
    for (int channel = 0; channel < 4; ++channel)
        for (int step = 14; step > 0; --step) {
            if (step % 3 == 0) continue;
            const auto v = static_cast<uint8_t>(step * 17);
            const auto on = [&](int c) { return channel == 3 || channel == c ? v : uint8_t{0}; };
            p[i++] = {on(0), on(1), on(2), 255};
        }
    return p;
}

Document new_document(Vec3i model_size) {
    Document d;
    d.models.push_back(std::make_shared<VoxelModel>(model_size));
    d.palette = starter_palette();
    Materials materials;
    materials.fill({{"_type", "_diffuse"}});
    d.materials = std::make_shared<Materials>(std::move(materials));
    TransformNode root;
    root.child = 1;
    root.layer = -1;
    TransformNode placed;
    placed.child = 3;
    placed.keys[0].transform.translation = {0, 0, model_size.z / 2};
    d.nodes = {{0, root}, {1, GroupNode{{}, {2}}}, {2, placed}, {3, ShapeNode{{}, {ModelKey{}}}}};
    for (int i = 0; i < 8; ++i) d.layers.push_back({i, {{"_name", "Layer " + std::to_string(i + 1)}}});
    return d;
}

}  // namespace vxl
