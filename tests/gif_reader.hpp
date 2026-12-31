#pragma once

#include <array>
#include <cstddef>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "core/colors.hpp"

// Reads what GIF programs read, and refuses what is not exactly right.
struct ReadGif {
    int width = 0, height = 0;
    std::vector<int> delays;                       // in 1/100 seconds
    std::vector<std::vector<vxl::Rgba>> pictures;  // as they look, on top of the ones before
};

class GifReader {
public:
    explicit GifReader(std::span<const std::byte> bytes) : bytes_(bytes) {}

    ReadGif read() {
        for (const char c : std::string_view("GIF89a")) expect(c);
        ReadGif out;
        out.width = two();
        out.height = two();
        if (one() & 0x80) throw std::runtime_error("one palette for all is not expected");
        one(), one();
        std::vector<vxl::Rgba> canvas(static_cast<size_t>(out.width * out.height));
        int disposal = 0;
        for (int kind = one(); kind != 0x3b; kind = one()) {
            if (kind == 0x21 && one() == 0xff) {
                blocks();
            } else if (kind == 0x21) {
                expect(4);
                const int flags = one();
                if (!(flags & 1)) throw std::runtime_error("every picture has a color for nothing");
                disposal = flags >> 2;
                out.delays.push_back(two());
                expect(0), expect(0);
            } else if (kind == 0x2c) {
                if (two() != 0 || two() != 0 || two() != out.width || two() != out.height) throw std::runtime_error("a part of a picture");
                expect(0x87);
                std::array<vxl::Rgba, 256> palette{};
                for (vxl::Rgba& c : palette) {
                    c.r = static_cast<uint8_t>(one());
                    c.g = static_cast<uint8_t>(one());
                    c.b = static_cast<uint8_t>(one());
                    c.a = 255;
                }
                expect(8);
                const std::vector<int> indices = unpacked(blocks());
                if (indices.size() != canvas.size()) throw std::runtime_error("wrong number of pixels");
                for (size_t i = 0; i < canvas.size(); ++i)
                    if (indices[i] != 0) canvas[i] = palette[static_cast<size_t>(indices[i])];
                out.pictures.push_back(canvas);
                if (disposal == 2) std::fill(canvas.begin(), canvas.end(), vxl::Rgba{});
            } else {
                throw std::runtime_error("an unknown block");
            }
        }
        if (at_ != bytes_.size()) throw std::runtime_error("bytes after the end");
        return out;
    }

private:
    int one() { return at_ < bytes_.size() ? std::to_integer<int>(bytes_[at_++]) : throw std::runtime_error("the end is missing"); }
    int two() {
        const int low = one();
        return low | one() << 8;
    }
    void expect(int v) {
        if (one() != v) throw std::runtime_error("an unexpected byte at " + std::to_string(at_ - 1));
    }
    std::vector<int> blocks() {
        std::vector<int> out;
        for (int size = one(); size != 0; size = one())
            for (int i = 0; i < size; ++i) out.push_back(one());
        return out;
    }

    static std::vector<int> unpacked(const std::vector<int>& bytes) {
        std::vector<std::vector<int>> known;
        const auto restart = [&] {
            known.assign(258, {});
            for (int i = 0; i < 256; ++i) known[static_cast<size_t>(i)] = {i};
        };
        restart();
        std::vector<int> out, last;
        size_t bit = 0, length = 9;
        while (true) {
            size_t code = 0;
            for (size_t i = 0; i < length; ++i, ++bit) {
                if (bit / 8 >= bytes.size()) throw std::runtime_error("the picture has no end");
                code |= static_cast<size_t>(bytes[bit / 8] >> bit % 8 & 1) << i;
            }
            if (code == 257) break;
            if (code == 256) {
                restart();
                last.clear();
                length = 9;
                continue;
            }
            if (code > known.size() || (code == known.size() && last.empty())) throw std::runtime_error("an unknown code");
            std::vector<int> now = code < known.size() ? known[code] : last;
            if (code == known.size()) now.push_back(last.front());
            out.insert(out.end(), now.begin(), now.end());
            if (!last.empty() && known.size() < 4096) {
                last.push_back(now.front());
                known.push_back(last);
                if (known.size() == size_t{1} << length && length < 12) ++length;
            }
            last = std::move(now);
        }
        if ((bit + 7) / 8 != bytes.size()) throw std::runtime_error("bytes after the end of a picture");
        return out;
    }

    std::span<const std::byte> bytes_;
    size_t at_ = 0;
};
