#include "icons.hpp"

#include <array>
#include <cmath>
#include <initializer_list>
#include <numbers>
#include <span>

namespace vxl {
namespace {

// A 24 x 24 canvas, y down.
class Canvas {
public:
    Canvas(ImDrawList& draw, ImVec2 center, float size) : draw_(draw), scale_(size / 24.0f), origin_{center.x - size * 0.5f, center.y - size * 0.5f} {}

    void fill(std::span<const ImVec2> points, ImU32 color) {
        path(points);
        draw_.PathFillConcave(color);
    }
    void fill(std::initializer_list<ImVec2> points, ImU32 color) { fill(std::span(points.begin(), points.size()), color); }
    void line(std::initializer_list<ImVec2> points, ImU32 color, float width, bool closed = false) {
        path(std::span(points.begin(), points.size()));
        draw_.PathStroke(color, width * scale_, closed ? ImDrawFlags_Closed : ImDrawFlags_None);
    }
    void disc(ImVec2 center, float radius, ImU32 color) { draw_.AddCircleFilled(at(center), radius * scale_, color); }
    void ring(ImVec2 center, float radius, ImU32 color, float width) { draw_.AddCircle(at(center), radius * scale_, color, 0, width * scale_); }
    void box(ImVec2 low, ImVec2 high, ImU32 color, float rounding = 0.6f) { draw_.AddRectFilled(at(low), at(high), color, rounding * scale_); }
    void frame(ImVec2 low, ImVec2 high, ImU32 color, float width, float rounding = 1.0f) { draw_.AddRect(at(low), at(high), color, rounding * scale_, width * scale_); }
    void dashed_frame(ImVec2 low, ImVec2 high, ImU32 color, float width) {
        const float dx = (high.x - low.x) / 7.0f, dy = (high.y - low.y) / 5.0f;
        for (int i = 0; i < 7; i += 2)
            for (const float y : {low.y, high.y}) line({{low.x + dx * static_cast<float>(i), y}, {low.x + dx * static_cast<float>(i + 1), y}}, color, width);
        for (int i = 0; i < 5; i += 2)
            for (const float x : {low.x, high.x}) line({{x, low.y + dy * static_cast<float>(i)}, {x, low.y + dy * static_cast<float>(i + 1)}}, color, width);
    }

private:
    ImVec2 at(ImVec2 p) const { return {origin_.x + p.x * scale_, origin_.y + p.y * scale_}; }
    void path(std::span<const ImVec2> points) {
        draw_.PathClear();
        for (const ImVec2 p : points) draw_.PathLineTo(at(p));
    }

    ImDrawList& draw_;
    float scale_;
    ImVec2 origin_;
};

struct Tones {
    ImU32 full, half, low, accent;
};

struct CubeFaces {
    ImU32 top, left, right;
};

// Seen from above a corner. `low` is its lowest point.
void block(Canvas& c, ImVec2 low, float width, float depth, float height, const CubeFaces& faces) {
    constexpr float kSlope = 0.55f;
    const ImVec2 right{low.x + width, low.y - width * kSlope}, left{low.x - depth, low.y - depth * kSlope}, back{right.x - depth, right.y - depth * kSlope};
    const auto up = [&](ImVec2 p) { return ImVec2{p.x, p.y - height}; };
    c.fill({low, left, up(left), up(low)}, faces.left);
    c.fill({low, up(low), up(right), right}, faces.right);
    c.fill({up(low), up(left), up(back), up(right)}, faces.top);
}

void arrow_head(Canvas& c, ImVec2 tip, ImVec2 direction, ImU32 color) {
    const ImVec2 side{-direction.y, direction.x};
    c.fill({tip, {tip.x - direction.x * 4.0f + side.x * 3.2f, tip.y - direction.y * 4.0f + side.y * 3.2f}, {tip.x - direction.x * 4.0f - side.x * 3.2f, tip.y - direction.y * 4.0f - side.y * 3.2f}}, color);
}

void cells(Canvas& c, std::array<const char*, 4> rows, ImU32 on, ImU32 off) {
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) {
            const ImVec2 low{3.0f + 4.6f * static_cast<float>(x), 3.0f + 4.6f * static_cast<float>(y)};
            c.box(low, {low.x + 4.0f, low.y + 4.0f}, rows[static_cast<size_t>(y)][x] == '#' ? on : off);
        }
}

void eye(Canvas& c, ImU32 color) {
    constexpr int kSteps = 10;
    for (const float side : {-1.0f, 1.0f})
        for (int i = 0; i < kSteps; ++i) {
            const auto point = [&](int k) {
                const float t = static_cast<float>(k) / static_cast<float>(kSteps);
                return ImVec2{2.5f + 19.0f * t, 12.0f + side * 5.6f * std::sin(std::numbers::pi_v<float> * t)};
            };
            c.line({point(i), point(i + 1)}, color, 1.8f);
        }
}

}  // namespace

void draw_icon(ImDrawList& draw, Icon icon, ImVec2 center, float size, ImVec4 color, ImVec4 accent) {
    if (center.y + size < draw.GetClipRectMin().y || center.y - size > draw.GetClipRectMax().y) return;
    const auto tone = [&](float strength) { return ImGui::ColorConvertFloat4ToU32({color.x, color.y, color.z, color.w * strength}); };
    const Tones t{tone(1.0f), tone(0.68f), tone(0.38f), ImGui::ColorConvertFloat4ToU32(accent)};
    const CubeFaces plain{t.full, t.half, t.low};
    Canvas c(draw, center, size);
    switch (icon) {
        case Icon::Add:
            block(c, {10.0f, 22.0f}, 8.0f, 8.0f, 8.5f, plain);
            c.line({{19.0f, 1.5f}, {19.0f, 9.5f}}, t.accent, 2.4f);
            c.line({{15.0f, 5.5f}, {23.0f, 5.5f}}, t.accent, 2.4f);
            break;
        case Icon::Erase:
            c.fill({{2.5f, 14.0f}, {8.0f, 8.5f}, {15.5f, 16.0f}, {10.0f, 21.5f}}, t.accent);
            c.fill({{8.8f, 7.7f}, {14.0f, 2.5f}, {21.5f, 10.0f}, {16.3f, 15.2f}}, t.full);
            c.line({{10.0f, 21.5f}, {22.0f, 21.5f}}, t.half, 1.8f);
            break;
        case Icon::Paint:
            c.line({{21.0f, 3.0f}, {12.2f, 11.8f}}, t.full, 3.6f);
            c.fill({{9.8f, 10.6f}, {13.4f, 14.2f}, {12.6f, 18.6f}, {8.6f, 21.2f}, {2.5f, 21.5f}, {5.0f, 18.6f}, {5.6f, 13.6f}}, t.accent);
            break;
        case Icon::Script:
            c.line({{7.5f, 6.0f}, {2.0f, 12.0f}, {7.5f, 18.0f}}, t.full, 2.2f);
            c.line({{16.5f, 6.0f}, {22.0f, 12.0f}, {16.5f, 18.0f}}, t.full, 2.2f);
            c.line({{13.8f, 4.0f}, {10.2f, 20.0f}}, t.accent, 2.2f);
            break;
        case Icon::Voxel: block(c, {12.0f, 21.5f}, 8.5f, 8.5f, 9.5f, plain); break;
        case Icon::Box:
            block(c, {12.0f, 21.0f}, 10.5f, 10.5f, 4.5f, plain);
            c.line({{8.5f, 14.6f}, {19.0f, 8.8f}}, t.low, 1.0f);
            c.line({{5.0f, 12.7f}, {15.5f, 6.9f}}, t.low, 1.0f);
            c.line({{15.5f, 14.6f}, {5.0f, 8.8f}}, t.low, 1.0f);
            c.line({{19.0f, 12.7f}, {8.5f, 6.9f}}, t.low, 1.0f);
            break;
        case Icon::Line:
            for (int i = 0; i < 4; ++i) {
                const ImVec2 low{2.5f + 4.9f * static_cast<float>(i), 17.0f - 4.9f * static_cast<float>(i)};
                c.box(low, {low.x + 4.4f, low.y + 4.4f}, i == 0 || i == 3 ? t.accent : t.full);
            }
            break;
        case Icon::Face:
            block(c, {12.0f, 22.5f}, 8.5f, 8.5f, 5.5f, {t.accent, t.half, t.low});
            c.line({{12.0f, 12.5f}, {12.0f, 5.0f}}, t.full, 2.2f);
            arrow_head(c, {12.0f, 0.8f}, {0.0f, -1.0f}, t.full);
            break;
        case Icon::Region: cells(c, {"....", ".##.", "###.", ".#.."}, t.accent, t.low); break;
        case Icon::Stamp:
            c.disc({12.0f, 5.6f}, 4.0f, t.full);
            c.fill({{10.4f, 8.0f}, {13.6f, 8.0f}, {14.6f, 13.6f}, {9.4f, 13.6f}}, t.full);
            c.box({4.0f, 13.0f}, {20.0f, 18.0f}, t.full, 1.4f);
            c.box({5.0f, 20.0f}, {19.0f, 22.2f}, t.accent, 0.4f);
            break;
        case Icon::Area: c.dashed_frame({3.0f, 5.0f}, {21.0f, 19.0f}, t.full, 2.0f); break;
        case Icon::Linked:
            c.line({{3.5f, 20.5f}, {13.0f, 11.0f}}, t.full, 3.2f);
            for (int i = 0; i < 8; ++i) {
                const float angle = std::numbers::pi_v<float> * 0.25f * static_cast<float>(i), far = i % 2 ? 4.6f : 6.4f;
                if (i == 3) continue;
                c.line({{15.8f + 2.8f * std::cos(angle), 8.2f + 2.8f * std::sin(angle)}, {15.8f + far * std::cos(angle), 8.2f + far * std::sin(angle)}}, t.accent, 1.8f);
            }
            break;
        case Icon::SameColor: cells(c, {"#..#", "..#.", ".#..", "#..#"}, t.accent, t.low); break;
        case Icon::Move:
            c.line({{12.0f, 5.0f}, {12.0f, 19.0f}}, t.full, 2.0f);
            c.line({{5.0f, 12.0f}, {19.0f, 12.0f}}, t.full, 2.0f);
            arrow_head(c, {12.0f, 1.5f}, {0.0f, -1.0f}, t.full);
            arrow_head(c, {12.0f, 22.5f}, {0.0f, 1.0f}, t.full);
            arrow_head(c, {1.5f, 12.0f}, {-1.0f, 0.0f}, t.full);
            arrow_head(c, {22.5f, 12.0f}, {1.0f, 0.0f}, t.full);
            break;
        case Icon::Pick:
            c.line({{4.0f, 20.0f}, {12.8f, 11.2f}}, t.accent, 3.0f);
            c.line({{10.0f, 8.0f}, {16.0f, 14.0f}}, t.full, 2.6f);
            c.line({{13.5f, 10.5f}, {17.5f, 6.5f}}, t.full, 4.6f);
            c.disc({18.4f, 5.6f}, 3.4f, t.full);
            break;
        case Icon::Copy:
            c.frame({8.5f, 3.0f}, {21.0f, 15.5f}, t.half, 2.0f, 1.6f);
            c.box({3.0f, 8.5f}, {15.5f, 21.0f}, t.full, 1.6f);
            break;
        case Icon::Recolor:
            c.fill({{12.0f, 1.8f}, {15.4f, 8.0f}, {17.9f, 12.6f}, {18.4f, 15.6f}, {17.2f, 18.9f}, {14.9f, 20.9f}, {12.0f, 21.6f}, {9.1f, 20.9f}, {6.8f, 18.9f}, {5.6f, 15.6f}, {6.1f, 12.6f}, {8.6f, 8.0f}}, t.accent);
            break;
        case Icon::Deselect:
            c.dashed_frame({3.0f, 5.0f}, {21.0f, 19.0f}, t.half, 1.8f);
            c.line({{8.8f, 8.8f}, {15.2f, 15.2f}}, t.full, 2.2f);
            c.line({{15.2f, 8.8f}, {8.8f, 15.2f}}, t.full, 2.2f);
            break;
        case Icon::Trash:
            c.box({3.5f, 5.0f}, {20.5f, 7.2f}, t.full);
            c.box({9.0f, 2.4f}, {15.0f, 5.0f}, t.full);
            c.fill({{5.2f, 9.0f}, {18.8f, 9.0f}, {17.6f, 22.0f}, {6.4f, 22.0f}}, t.full);
            break;
        case Icon::Plus:
            c.line({{12.0f, 3.5f}, {12.0f, 20.5f}}, t.accent, 3.0f);
            c.line({{3.5f, 12.0f}, {20.5f, 12.0f}}, t.accent, 3.0f);
            break;
        case Icon::Link:
            c.frame({1.8f, 8.0f}, {13.5f, 16.0f}, t.full, 2.2f, 4.0f);
            c.frame({10.5f, 8.0f}, {22.2f, 16.0f}, t.half, 2.2f, 4.0f);
            break;
        case Icon::Group:
            c.frame({2.0f, 2.0f}, {22.0f, 22.0f}, t.half, 1.8f, 2.0f);
            c.box({5.5f, 5.5f}, {12.5f, 12.5f}, t.full);
            c.box({11.5f, 13.5f}, {18.5f, 18.5f}, t.full);
            break;
        case Icon::Ungroup:
            c.box({2.0f, 2.0f}, {11.0f, 11.0f}, t.full);
            c.box({13.0f, 13.0f}, {22.0f, 22.0f}, t.full);
            c.line({{14.5f, 9.5f}, {21.0f, 3.0f}}, t.half, 1.8f);
            c.line({{9.5f, 14.5f}, {3.0f, 21.0f}}, t.half, 1.8f);
            break;
        case Icon::Merge:
            c.fill({{2.0f, 2.0f}, {14.0f, 2.0f}, {14.0f, 10.0f}, {22.0f, 10.0f}, {22.0f, 22.0f}, {10.0f, 22.0f}, {10.0f, 14.0f}, {2.0f, 14.0f}}, t.full);
            break;
        case Icon::Eye:
            eye(c, t.full);
            c.disc({12.0f, 12.0f}, 3.2f, t.full);
            break;
        case Icon::EyeOff:
            eye(c, t.low);
            c.line({{4.0f, 20.0f}, {20.0f, 4.0f}}, t.half, 2.0f);
            break;
        case Icon::Play: c.fill({{6.0f, 3.5f}, {20.0f, 12.0f}, {6.0f, 20.5f}}, t.full); break;
        case Icon::Stop: c.box({5.0f, 5.0f}, {19.0f, 19.0f}, t.full, 1.0f); break;
        case Icon::Matte: c.disc({12.0f, 12.0f}, 9.0f, t.half); break;
        case Icon::Plastic:
            c.disc({12.0f, 12.0f}, 9.0f, t.half);
            c.disc({8.7f, 8.4f}, 2.4f, t.accent);
            break;
        case Icon::Metal:
            c.disc({12.0f, 12.0f}, 9.0f, t.half);
            c.fill({{4.0f, 9.0f}, {20.0f, 7.0f}, {20.6f, 10.0f}, {3.4f, 12.0f}}, t.full);
            c.fill({{3.6f, 14.0f}, {20.4f, 12.0f}, {20.2f, 13.6f}, {4.0f, 15.6f}}, t.accent);
            break;
        case Icon::Glass:
            c.disc({12.0f, 12.0f}, 9.0f, t.low);
            c.ring({12.0f, 12.0f}, 8.4f, t.full, 1.6f);
            c.line({{7.2f, 10.6f}, {8.4f, 8.4f}, {10.6f, 7.2f}}, t.accent, 1.8f);
            break;
        case Icon::Wax:
            c.disc({12.0f, 12.0f}, 9.0f, t.low);
            c.disc({12.0f, 12.0f}, 6.6f, t.half);
            c.disc({12.0f, 12.0f}, 3.6f, t.accent);
            break;
        case Icon::Light:
            c.disc({12.0f, 12.0f}, 4.6f, t.accent);
            for (int i = 0; i < 8; ++i) {
                const float turn = std::numbers::pi_v<float> * static_cast<float>(i) / 4.0f, x = std::cos(turn), y = std::sin(turn);
                c.line({{12.0f + 6.6f * x, 12.0f + 6.6f * y}, {12.0f + 9.6f * x, 12.0f + 9.6f * y}}, t.full, 1.8f);
            }
            break;
        case Icon::Picture:
            c.frame({2.0f, 4.0f}, {22.0f, 20.0f}, t.full, 1.8f, 1.6f);
            c.disc({16.6f, 8.8f}, 2.0f, t.accent);
            c.fill({{4.0f, 18.2f}, {9.4f, 10.0f}, {13.0f, 15.2f}, {15.2f, 12.6f}, {20.0f, 18.2f}}, t.half);
            break;
        case Icon::Turntable:
            block(c, {12.0f, 17.0f}, 5.6f, 5.6f, 6.0f, plain);
            for (int i = 0; i < 12; ++i) {
                const auto point = [&](int k) {
                    const float angle = std::numbers::pi_v<float> * (1.22f - 1.44f * static_cast<float>(k) / 12.0f);
                    return ImVec2{12.0f + 10.2f * std::cos(angle), 16.6f + 4.8f * std::sin(angle)};
                };
                c.line({point(i), point(i + 1)}, t.accent, 1.8f);
            }
            arrow_head(c, {18.4f, 10.4f}, {-0.86f, -0.5f}, t.accent);
            break;
        case Icon::Film:
            c.frame({2.0f, 4.0f}, {22.0f, 20.0f}, t.full, 1.8f, 1.2f);
            for (int i = 0; i < 4; ++i)
                for (const float y : {6.4f, 15.6f}) c.box({4.6f + 4.1f * static_cast<float>(i), y}, {7.0f + 4.1f * static_cast<float>(i), y + 2.0f}, t.half, 0.4f);
            c.fill({{10.0f, 9.4f}, {15.0f, 12.0f}, {10.0f, 14.6f}}, t.accent);
            break;
        case Icon::Sprites:
            for (int y = 0; y < 2; ++y)
                for (int x = 0; x < 2; ++x) {
                    const ImVec2 low{2.5f + 10.0f * static_cast<float>(x), 2.5f + 10.0f * static_cast<float>(y)};
                    c.frame(low, {low.x + 9.0f, low.y + 9.0f}, t.half, 1.4f, 0.8f);
                    c.box({low.x + 2.6f + 0.8f * static_cast<float>(x), low.y + 2.6f}, {low.x + 5.6f + 0.8f * static_cast<float>(x), low.y + 6.8f}, y == 0 ? t.full : t.accent, 0.4f);
                }
            break;
        case Icon::Save:
            c.line({{12.0f, 3.0f}, {12.0f, 12.0f}}, t.full, 2.4f);
            arrow_head(c, {12.0f, 16.4f}, {0.0f, 1.0f}, t.full);
            c.line({{3.5f, 14.5f}, {3.5f, 20.5f}, {20.5f, 20.5f}, {20.5f, 14.5f}}, t.full, 2.2f);
            break;
        case Icon::Studio:
            c.box({3.0f, 2.0f}, {21.0f, 13.0f}, t.accent, 1.6f);
            c.frame({3.0f, 2.0f}, {21.0f, 13.0f}, t.full, 1.8f, 1.6f);
            c.line({{12.0f, 13.0f}, {12.0f, 17.0f}}, t.full, 2.0f);
            c.line({{6.5f, 22.0f}, {12.0f, 16.6f}, {17.5f, 22.0f}}, t.full, 2.0f);
            break;
        case Icon::Sunset:
            c.disc({12.0f, 15.0f}, 5.0f, t.accent);
            for (int i = 1; i < 6; ++i) {
                const float turn = std::numbers::pi_v<float> * (1.0f + static_cast<float>(i) / 6.0f), x = std::cos(turn), y = std::sin(turn);
                c.line({{12.0f + 7.2f * x, 15.0f + 7.2f * y}, {12.0f + 10.2f * x, 15.0f + 10.2f * y}}, t.half, 1.8f);
            }
            c.box({1.5f, 15.0f}, {22.5f, 21.0f}, t.low);
            c.line({{1.5f, 15.4f}, {22.5f, 15.4f}}, t.full, 1.8f);
            break;
        case Icon::Night: {
            // Two circles that meet at these angles.
            constexpr float kOuter = 0.268f, kInner = 0.408f;
            std::array<ImVec2, 24> moon;
            for (size_t i = 0; i < 12; ++i) {
                const float along = 1.0f - static_cast<float>(i) / 5.5f;
                const float outer = std::numbers::pi_v<float> * (1.0f - along * (1.0f - kOuter)), inner = std::numbers::pi_v<float> * (1.0f + along * (1.0f - kInner));
                moon[i] = {11.0f + 9.0f * std::cos(outer), 12.0f + 9.0f * std::sin(outer)};
                moon[12 + i] = {15.0f + 7.0f * std::cos(inner), 12.0f + 7.0f * std::sin(inner)};
            }
            c.fill(moon, t.full);
            c.disc({18.4f, 7.0f}, 1.5f, t.accent);
            c.disc({20.6f, 13.4f}, 1.0f, t.accent);
            break;
        }
    }
}

}  // namespace vxl
