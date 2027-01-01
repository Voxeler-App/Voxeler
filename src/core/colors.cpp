#include "colors.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <unordered_map>

#include "edit_ops.hpp"
#include "errors.hpp"

namespace vxl {
namespace {

// Weighted so that differences follow perceived brightness better than plain RGB.
int distance_between(Rgba a, Rgba b) {
    const int r = a.r - b.r, g = a.g - b.g, bl = a.b - b.b;
    return 3 * r * r + 6 * g * g + bl * bl;
}

uint32_t key_of(Rgba c) { return static_cast<uint32_t>(c.r) << 16 | static_cast<uint32_t>(c.g) << 8 | c.b; }

struct Weighted {
    std::array<uint8_t, 3> channel;
    int64_t count = 0;
};

struct ColorBox {
    std::vector<Weighted> colors;
    int widest = 0, spread = 0;
    int64_t count = 0;
};

ColorBox box_of(std::vector<Weighted> colors) {
    ColorBox b{std::move(colors)};
    for (int a = 0; a < 3; ++a) {
        const auto i = static_cast<size_t>(a);
        const auto [low, high] = std::minmax_element(b.colors.begin(), b.colors.end(), [&](const Weighted& l, const Weighted& r) { return l.channel[i] < r.channel[i]; });
        const int spread = high->channel[i] - low->channel[i];
        if (spread > b.spread) b.spread = spread, b.widest = a;
    }
    for (const Weighted& w : b.colors) b.count += w.count;
    return b;
}

std::vector<ColorBox> median_cut(std::vector<Weighted> colors, size_t limit) {
    std::vector<ColorBox> boxes{box_of(std::move(colors))};
    while (boxes.size() < limit) {
        const auto worst = std::max_element(boxes.begin(), boxes.end(), [](const ColorBox& a, const ColorBox& b) { return static_cast<double>(a.spread) * std::sqrt(static_cast<double>(a.count)) < static_cast<double>(b.spread) * std::sqrt(static_cast<double>(b.count)); });
        if (worst->spread == 0) break;
        const auto axis = static_cast<size_t>(worst->widest);
        std::vector<Weighted> all = std::move(worst->colors);
        const int64_t half = worst->count / 2;
        std::sort(all.begin(), all.end(), [&](const Weighted& a, const Weighted& b) { return a.channel[axis] < b.channel[axis]; });
        size_t cut = 0;
        for (int64_t seen = 0; cut < all.size() && seen < half; ++cut) seen += all[cut].count;
        cut = std::clamp(cut, size_t{1}, all.size() - 1);
        const auto middle = all.begin() + static_cast<std::ptrdiff_t>(cut);
        ColorBox low = box_of({all.begin(), middle}), high = box_of({middle, all.end()});
        *worst = std::move(low);
        boxes.push_back(std::move(high));
    }
    return boxes;
}

}  // namespace

uint8_t channel_of(double v) { return static_cast<uint8_t>(std::lround(std::isnan(v) ? 0.0 : std::clamp(v, 0.0, 255.0))); }

uint8_t nearest_color(const Palette& palette, Rgba color) {
    size_t best = 1;
    for (size_t i = 2; i < 256; ++i)
        if (distance_between(palette[i], color) < distance_between(palette[best], color)) best = i;
    return static_cast<uint8_t>(best);
}

Quantized quantize(std::span<const Rgba> colors, const Palette& old) {
    Quantized out{old, {}};
    if (colors.empty()) return out;
    // By color: how often it occurs, and later its palette entry.
    std::unordered_map<uint32_t, uint32_t> table;
    for (const Rgba c : colors) ++table[key_of(c)];
    std::vector<std::pair<uint32_t, uint32_t>> counts(table.begin(), table.end());
    // The table's own order differs between systems.
    std::sort(counts.begin(), counts.end());
    std::vector<Weighted> list;
    for (const auto& [key, count] : counts) list.push_back({{static_cast<uint8_t>(key >> 16), static_cast<uint8_t>(key >> 8), static_cast<uint8_t>(key)}, count});
    const std::vector<ColorBox> boxes = median_cut(std::move(list), 255);
    for (size_t i = 0; i < boxes.size(); ++i) {
        std::array<double, 3> mean{};
        for (const Weighted& w : boxes[i].colors)
            for (size_t a = 0; a < 3; ++a) mean[a] += static_cast<double>(w.channel[a]) * static_cast<double>(w.count) / static_cast<double>(boxes[i].count);
        const auto channel = [&](size_t a) { return static_cast<uint8_t>(std::lround(mean[a])); };
        out.palette[i + 1] = {channel(0), channel(1), channel(2), 255};
        for (const Weighted& w : boxes[i].colors) table[key_of({w.channel[0], w.channel[1], w.channel[2], 255})] = static_cast<uint32_t>(i + 1);
    }
    out.indices.reserve(colors.size());
    for (const Rgba c : colors) out.indices.push_back(static_cast<uint8_t>(table[key_of(c)]));
    return out;
}

Palette palette_from_pixels(const Palette& old, std::span<const Rgba> pixels) {
    if (pixels.empty()) throw ImportError("the palette is empty");
    Palette out = old;
    for (size_t i = 0; i < std::min(pixels.size(), size_t{255}); ++i) out[i + 1] = {pixels[i].r, pixels[i].g, pixels[i].b, 255};
    return out;
}

Palette palette_from_text(const Palette& old, const std::string& text) {
    std::istringstream in(text);
    std::string line;
    std::getline(in, line);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const bool gimp = line == "GIMP Palette", jasc = line == "JASC-PAL";
    if (jasc) {
        std::getline(in, line);
        std::getline(in, line);
    }
    if (!gimp && !jasc) in.seekg(0);
    std::vector<Rgba> colors;
    while (std::getline(in, line) && colors.size() < 255) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t start = line.find_first_not_of(" \t");
        if (start == std::string::npos || line[start] == ';') continue;
        if (gimp || jasc) {
            std::istringstream row(line);
            std::array<int, 3> c{};
            if (!(row >> c[0] >> c[1] >> c[2])) continue;
            for (const int v : c)
                if (v < 0 || v > 255) throw ImportError("palette color out of range: " + line);
            colors.push_back({static_cast<uint8_t>(c[0]), static_cast<uint8_t>(c[1]), static_cast<uint8_t>(c[2]), 255});
            continue;
        }
        std::string hex = line.substr(start + (line[start] == '#' ? 1 : 0));
        hex.erase(hex.find_last_not_of(" \t") + 1);
        if ((hex.size() != 6 && hex.size() != 8) || hex.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) throw ImportError("not a palette color: " + line.substr(0, 40));
        const unsigned long v = std::stoul(hex.substr(hex.size() - 6), nullptr, 16);
        colors.push_back({static_cast<uint8_t>(v >> 16), static_cast<uint8_t>(v >> 8), static_cast<uint8_t>(v), 255});
    }
    return palette_from_pixels(old, colors);
}

std::string gpl_text(const Palette& palette) {
    std::string out = "GIMP Palette\nName: Voxeler\nColumns: 8\n#\n";
    for (size_t i = 1; i < 256; ++i) out += std::to_string(palette[i].r) + " " + std::to_string(palette[i].g) + " " + std::to_string(palette[i].b) + "\t" + std::to_string(i) + "\n";
    return out;
}

Image palette_image(const Palette& palette) {
    Image out{256, 1, std::vector<Rgba>(256)};
    for (size_t i = 1; i < 256; ++i) out.pixels[i - 1] = {palette[i].r, palette[i].g, palette[i].b, 255};
    return out;
}

Image shrunk(const Image& from, int by) {
    Image out{std::max(from.width / by, 1), std::max(from.height / by, 1), {}};
    out.pixels.reserve(static_cast<size_t>(out.width) * static_cast<size_t>(out.height));
    const int64_t count = int64_t{by} * by;
    for (int y = 0; y < out.height; ++y)
        for (int x = 0; x < out.width; ++x) {
            std::array<int64_t, 4> sum{};
            for (int dy = 0; dy < by; ++dy)
                for (int dx = 0; dx < by; ++dx) {
                    const Rgba c = from.at(std::min(by * x + dx, from.width - 1), std::min(by * y + dy, from.height - 1));
                    sum[0] += c.r * c.a, sum[1] += c.g * c.a, sum[2] += c.b * c.a, sum[3] += c.a;
                }
            const auto mean = [&](size_t i) { return static_cast<uint8_t>(sum[3] == 0 ? 0 : (sum[i] + sum[3] / 2) / sum[3]); };
            out.pixels.push_back({mean(0), mean(1), mean(2), static_cast<uint8_t>((sum[3] + count / 2) / count)});
        }
    return out;
}

Palette with_ramp(const Palette& palette, uint8_t from, uint8_t to) {
    if (from == 0 || to == 0) throw InvalidArgument("color 0 is empty space");
    const int low = std::min(from, to), high = std::max(from, to);
    Palette out = palette;
    const Rgba a = palette[static_cast<size_t>(low)], b = palette[static_cast<size_t>(high)];
    for (int i = low + 1; i < high; ++i) {
        const float t = static_cast<float>(i - low) / static_cast<float>(high - low);
        const auto blend = [&](uint8_t u, uint8_t v) { return static_cast<uint8_t>(std::lround(std::lerp(static_cast<float>(u), static_cast<float>(v), t))); };
        out[static_cast<size_t>(i)] = {blend(a.r, b.r), blend(a.g, b.g), blend(a.b, b.b), 255};
    }
    return out;
}

Document with_swapped_colors(const Document& doc, uint8_t a, uint8_t b) {
    if (a == 0 || b == 0) throw InvalidArgument("color 0 is empty space");
    Document out = doc;
    std::swap(out.palette[a], out.palette[b]);
    Materials materials = *doc.materials;
    std::swap(materials[a], materials[b]);
    out.materials = std::make_shared<Materials>(std::move(materials));
    std::array<uint8_t, 256> map{};
    for (size_t i = 0; i < map.size(); ++i) map[i] = static_cast<uint8_t>(i);
    std::swap(map[a], map[b]);
    for (ModelPtr& m : out.models)
        if (VoxelModel swapped = remapped(*m, map); swapped != *m) m = std::make_shared<VoxelModel>(std::move(swapped));
    return out;
}

std::array<bool, 256> used_colors(const Document& doc) {
    std::array<bool, 256> used{};
    for (const ModelPtr& m : doc.models)
        for (const PlacedBlock& b : blocks_of(*m))
            for (const uint8_t c : *b.cells) used[c] = true;
    used[0] = false;
    return used;
}

}  // namespace vxl
