#include "core/mp4.hpp"

#include <algorithm>
#include <array>
#include <initializer_list>
#include <string_view>

#include "core/errors.hpp"

namespace vxl {
namespace {

using Bytes = std::vector<std::byte>;

constexpr uint32_t kImagesAt = 40;

void add(Bytes& out, uint64_t value, int bytes) {
    for (int shift = (bytes - 1) * 8; shift >= 0; shift -= 8) out.push_back(static_cast<std::byte>(value >> shift & 255));
}

void add(Bytes& out, std::span<const std::byte> bytes) { out.insert(out.end(), bytes.begin(), bytes.end()); }

Bytes numbers(std::initializer_list<uint32_t> values) {
    Bytes out;
    for (const uint32_t v : values) add(out, v, 4);
    return out;
}

Bytes box(std::string_view name, std::initializer_list<Bytes> parts) {
    size_t size = 8;
    for (const Bytes& p : parts) size += p.size();
    Bytes out;
    add(out, size, 4);
    add(out, std::as_bytes(std::span(name)));
    for (const Bytes& p : parts) add(out, p);
    return out;
}

Bytes list(const std::vector<uint32_t>& values, uint32_t more) {
    Bytes out = numbers({static_cast<uint32_t>(values.size())});
    for (const uint32_t v : values) add(out, v + more, 4);
    return out;
}

Bytes unit_with_size(std::span<const std::byte> unit) {
    Bytes out;
    add(out, unit.size(), 2);
    add(out, unit);
    return out;
}

// No turn and no scale, in the fixed-point numbers of the format.
Bytes identity() { return numbers({0x10000, 0, 0, 0, 0x10000, 0, 0, 0, 0x40000000}); }

Bytes description(const Mp4Video& v) {
    Bytes head(6);
    add(head, 1, 2);
    head.resize(head.size() + 16);
    add(head, static_cast<uint64_t>(v.width), 2);
    add(head, static_cast<uint64_t>(v.height), 2);
    add(head, numbers({72 << 16, 72 << 16, 0}));
    add(head, 1, 2);
    head.resize(head.size() + 32);
    add(head, 24, 2);
    add(head, 0xffff, 2);

    // Units have their size in 4 bytes, and there is one parameter set of each kind.
    Bytes setup{std::byte{1}, v.sequence.at(1), v.sequence.at(2), v.sequence.at(3), std::byte{0xff}, std::byte{0xe1}};
    add(setup, unit_with_size(v.sequence));
    add(setup, 1, 1);
    add(setup, unit_with_size(v.picture));
    return box("avc1", {head, box("avcC", {setup})});
}

class Bits {
public:
    void add(uint32_t value, int count) {
        for (int i = count - 1; i >= 0; --i) {
            if (used_ % 8 == 0) bytes_.push_back(std::byte{0});
            if (value >> i & 1) bytes_.back() |= std::byte{128} >> (used_ % 8);
            ++used_;
        }
    }
    const Bytes& bytes() const { return bytes_; }

private:
    Bytes bytes_;
    size_t used_ = 0;
};

// The format puts a 3 after two zeros, so that units never contain the code that separates them.
Bytes without_guards(std::span<const std::byte> unit) {
    Bytes out;
    int zeros = 0;
    for (const std::byte b : unit) {
        if (zeros >= 2 && b == std::byte{3}) {
            zeros = 0;
            continue;
        }
        zeros = b == std::byte{0} ? zeros + 1 : 0;
        out.push_back(b);
    }
    return out;
}

Bytes with_guards(std::span<const std::byte> unit) {
    Bytes out;
    int zeros = 0;
    for (const std::byte b : unit) {
        if (zeros >= 2 && b <= std::byte{3}) {
            out.push_back(std::byte{3});
            zeros = 0;
        }
        zeros = b == std::byte{0} ? zeros + 1 : 0;
        out.push_back(b);
    }
    return out;
}

}  // namespace

Bytes mp4_start() {
    Bytes out = box("ftyp", {numbers({0x69736f6d, 0x200, 0x69736f6d, 0x61766331})});  // isom, avc1
    add(out, box("mdat", {}));
    // A size of 1 says that the real one follows, in 8 bytes.
    out[out.size() - 5] = std::byte{1};
    add(out, 0, 8);
    return out;
}

Bytes mp4_size(uint64_t bytes_of_images) {
    Bytes out;
    add(out, bytes_of_images + 16, 8);
    return out;
}

Bytes mp4_index(const Mp4Video& v) {
    if (v.sizes.empty() || v.sequence.size() < 4 || v.picture.empty()) throw InvalidArgument("a video needs an image");
    const auto count = static_cast<uint32_t>(v.sizes.size()), rate = static_cast<uint32_t>(v.images_per_second);
    const auto width = static_cast<uint32_t>(v.width), height = static_cast<uint32_t>(v.height);
    const Bytes samples = box("stbl", {box("stsd", {numbers({0, 1}), description(v)}), box("stts", {numbers({0, 1, count, 1})}), box("stss", {numbers({0}), list(v.keys, 1)}),
                                       box("stsc", {numbers({0, 1, 1, count, 1})}), box("stsz", {numbers({0, 0}), list(v.sizes, 0)}), box("stco", {numbers({0, 1, kImagesAt})})});
    const Bytes media = box("minf", {box("vmhd", {numbers({1, 0, 0})}), box("dinf", {box("dref", {numbers({0, 1}), box("url ", {numbers({1})})})}), samples});
    const Bytes track = box("trak", {box("tkhd", {numbers({3, 0, 0, 1, 0, count, 0, 0, 0, 0}), identity(), numbers({width << 16, height << 16})}),
                                     box("mdia", {box("mdhd", {numbers({0, 0, 0, rate, count, 0x55c40000})}), box("hdlr", {numbers({0, 0, 0x76696465, 0, 0, 0}), Bytes(1)}), media})});
    return box("moov", {box("mvhd", {numbers({0, 0, 0, rate, count, 0x10000, 0x1000000, 0, 0}), identity(), numbers({0, 0, 0, 0, 0, 0, 2})}), track});
}

std::vector<std::span<const std::byte>> h264_units(std::span<const std::byte> stream) {
    constexpr std::array kCode{std::byte{0}, std::byte{0}, std::byte{1}};
    std::vector<std::span<const std::byte>> out;
    auto at = std::search(stream.begin(), stream.end(), kCode.begin(), kCode.end());
    while (at != stream.end()) {
        const auto first = at + 3;
        at = std::search(first, stream.end(), kCode.begin(), kCode.end());
        auto last = at;
        while (last != first && *(last - 1) == std::byte{0}) --last;
        if (last != first) out.emplace_back(first, last);
    }
    return out;
}

Bytes with_bt709(std::span<const std::byte> sequence) {
    const Bytes plain = without_guards(sequence);
    size_t end = plain.size() * 8;
    const auto bit = [&](size_t i) { return static_cast<uint32_t>(plain[i / 8] >> (7 - i % 8) & std::byte{1}); };
    while (end > 0 && !bit(end - 1)) --end;
    // The last 1 closes the set. Before it stands whether there are notes.
    if (end < 34) throw InvalidArgument("this is no parameter set of a video");
    Bits out;
    for (size_t i = 0; i < end - 2; ++i) out.add(bit(i), 1);
    out.add(1, 1);
    out.add(0b00'1'101'0'1, 8);  // no shape of pixels, no overscan, then colors: any system, 16 to 235, with names
    for (int i = 0; i < 3; ++i) out.add(1, 8);
    out.add(0, 6);  // no place of colors, no times, no buffers, no order, no limits
    out.add(1, 1);
    return with_guards(out.bytes());
}

}  // namespace vxl
