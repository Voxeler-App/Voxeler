#include "gif.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

#include "errors.hpp"

namespace vxl {
namespace {

constexpr int kStill = 2;            // levels a color may change by before a pixel is drawn again
constexpr uint8_t kNothing = 0;      // the palette entry that leaves a pixel as it was
constexpr double kSpread = 1.0;      // of the pattern, to the usual distance to the nearest color. Tried out: more is grainy, less leaves bands
constexpr int kLongestSide = 65535;

using Bytes = std::vector<std::byte>;

void put(Bytes& out, std::initializer_list<int> bytes) {
    for (const int b : bytes) out.push_back(static_cast<std::byte>(b));
}
void put_short(Bytes& out, int v) { put(out, {v & 255, v >> 8}); }

// 0 to 63, each once in every 8 x 8 pixels and as far from its neighbors as possible.
constexpr std::array<uint8_t, 64> kPattern = [] {
    std::array<uint8_t, 64> out{};
    for (unsigned y = 0; y < 8; ++y)
        for (unsigned x = 0; x < 8; ++x) {
            unsigned v = 0;
            for (unsigned bit = 0; bit < 3; ++bit) v |= (((x ^ y) >> bit & 1u) << 1 | (y >> bit & 1u)) << (2 * (2 - bit));
            out[y * 8 + x] = static_cast<uint8_t>(v);
        }
    return out;
}();

// Nearest palette colors, looked up once for each of 2 million colors.
class NearestColors {
public:
    explicit NearestColors(const Palette& palette) : palette_(palette), known_(size_t{1} << 21) {}
    uint8_t of(const std::array<double, 3>& color) {
        const auto level = [&](size_t a) { return static_cast<size_t>(channel_of(color[a])) >> 1; };
        uint8_t& known = known_[level(0) << 14 | level(1) << 7 | level(2)];
        if (known == 0) known = nearest_color(palette_, {static_cast<uint8_t>(level(0) * 2 + 1), static_cast<uint8_t>(level(1) * 2 + 1), static_cast<uint8_t>(level(2) * 2 + 1), 255});
        return known;
    }

private:
    const Palette& palette_;
    std::vector<uint8_t> known_;
};

// How far off the colors are on average, for each channel.
double usual_error(std::span<const Rgba> pixels, const Quantized& q) {
    double sum = 0.0;
    for (size_t i = 0; i < pixels.size(); ++i) {
        const Rgba a = pixels[i], b = q.palette[q.indices[i]];
        sum += std::abs(a.r - b.r) + std::abs(a.g - b.g) + std::abs(a.b - b.b);
    }
    return pixels.empty() ? 0.0 : sum / static_cast<double>(pixels.size() * 3);
}

// Lempel-Ziv-Welch with codes of 9 to 12 bits, in blocks of up to 255 bytes.
class Packer {
public:
    explicit Packer(Bytes& out) : out_(out) {}

    void pack(std::span<const uint8_t> indices) {
        put(out_, {kColorBits});
        restart();
        int code = -1;
        for (const uint8_t i : indices) {
            if (code < 0) {
                code = i;
                continue;
            }
            uint16_t& longer = next_[static_cast<size_t>(code) << 8 | i];
            if (longer != 0) {
                code = longer;
                continue;
            }
            write(code);
            if (free_ == kMostCodes) {
                restart();
            } else {
                longer = static_cast<uint16_t>(free_++);
                if (free_ > 1 << bits_ && bits_ < kMostBits) ++bits_;
            }
            code = i;
        }
        if (code >= 0) write(code);
        // The reader knows one more code by now, which can need a longer one.
        if (free_ == 1 << bits_ && bits_ < kMostBits) ++bits_;
        write(kEnd);
        if (held_bits_ > 0) add_byte();
        close_block();
        put(out_, {0});
    }

private:
    static constexpr int kColorBits = 8, kClear = 256, kEnd = 257, kMostBits = 12, kMostCodes = 1 << kMostBits;

    void restart() {
        write(kClear);
        std::fill(next_.begin(), next_.end(), uint16_t{0});
        free_ = kEnd + 1;
        bits_ = kColorBits + 1;
    }
    void write(int code) {
        held_ |= static_cast<uint32_t>(code) << held_bits_;
        held_bits_ += bits_;
        while (held_bits_ >= 8) add_byte();
    }
    void add_byte() {
        block_.push_back(static_cast<std::byte>(held_ & 255));
        held_ >>= 8;
        held_bits_ -= 8;
        if (block_.size() == 255) close_block();
    }
    void close_block() {
        if (block_.empty()) return;
        put(out_, {static_cast<int>(block_.size())});
        out_.insert(out_.end(), block_.begin(), block_.end());
        block_.clear();
    }

    Bytes& out_;
    Bytes block_;
    std::vector<uint16_t> next_ = std::vector<uint16_t>(size_t{kMostCodes} << 8);  // the code for a code and one more index
    uint32_t held_ = 0;
    int held_bits_ = 0, free_ = 0, bits_ = kColorBits + 1;
};

}  // namespace

GifEncoder::GifEncoder(int width, int height, int pictures_per_second, bool see_through) : width_(width), height_(height), rate_(pictures_per_second), see_through_(see_through) {
    if (width < 1 || height < 1 || std::max(width, height) > kLongestSide) throw InvalidArgument("a GIF can have sides of 1 to " + std::to_string(kLongestSide) + " pixels");
    if (rate_ < 1 || rate_ > 50) throw InvalidArgument("a GIF can show 1 to 50 pictures in a second");
}

std::vector<std::byte> GifEncoder::begin() const {
    Bytes out;
    for (const char c : std::string_view("GIF89a")) put(out, {c});
    put_short(out, width_);
    put_short(out, height_);
    put(out, {0x70, 0, 0});
    // Play it again, without an end.
    put(out, {0x21, 0xff, 11});
    for (const char c : std::string_view("NETSCAPE2.0")) put(out, {c});
    put(out, {3, 1, 0, 0, 0});
    return out;
}

std::vector<std::byte> GifEncoder::add(std::span<const Rgba> pixels) {
    if (pixels.size() != static_cast<size_t>(width_) * static_cast<size_t>(height_)) throw InvalidArgument("a picture of the GIF has the wrong size");
    const bool first = count_ == 0;
    const auto is_still = [&](size_t i) {
        const Rgba a = pixels[i], b = shown_[i];
        return std::max({std::abs(a.r - b.r), std::abs(a.g - b.g), std::abs(a.b - b.b)}) <= kStill;
    };

    // Only what is drawn needs colors.
    std::vector<uint32_t> places;
    std::vector<Rgba> drawn;
    for (size_t i = 0; i < pixels.size(); ++i) {
        if (see_through_ ? pixels[i].a < 128 : !first && is_still(i)) continue;
        places.push_back(static_cast<uint32_t>(i));
        drawn.push_back({pixels[i].r, pixels[i].g, pixels[i].b, 255});
    }
    if (first) shown_.assign(pixels.begin(), pixels.end());
    const Quantized q = quantize(drawn, Palette{});
    const double spread = usual_error(drawn, q) * kSpread;
    NearestColors nearest(q.palette);
    std::vector<uint8_t> indices(pixels.size(), kNothing);
    for (size_t i = 0; i < places.size(); ++i) {
        const size_t at = places[i], x = at % static_cast<size_t>(width_), y = at / static_cast<size_t>(width_);
        shown_[at] = pixels[at];
        if (spread == 0.0) {
            indices[at] = q.indices[i];
            continue;
        }
        const double shift = ((kPattern[y % 8 * 8 + x % 8] + 0.5) / 64.0 - 0.5) * 2.0 * spread;
        indices[at] = nearest.of({drawn[i].r + shift, drawn[i].g + shift, drawn[i].b + shift});
    }

    // Rounded over the whole length, so that errors do not add up.
    const auto time_of = [&](int picture) { return static_cast<int>(std::lround(100.0 * picture / rate_)); };
    Bytes out;
    put(out, {0x21, 0xf9, 4, (see_through_ ? 2 : 1) << 2 | 1});
    put_short(out, time_of(count_ + 1) - time_of(count_));
    put(out, {kNothing, 0, 0x2c, 0, 0, 0, 0});
    put_short(out, width_);
    put_short(out, height_);
    put(out, {0x87});
    for (const Rgba c : q.palette) put(out, {c.r, c.g, c.b});
    Packer(out).pack(indices);
    ++count_;
    return out;
}

}  // namespace vxl
