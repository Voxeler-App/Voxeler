#include "voxel_coder.hpp"

#include <algorithm>
#include <utility>

namespace vxl {
namespace {

// How likely a bit is 0, out of 4096. Learned from the bits before, and never quite 0 or 1.
using Odds = uint16_t;
constexpr int kOddsBits = 12, kLearning = 4;
constexpr Odds kEven = 1 << (kOddsBits - 1);

void learn(Odds& odds, bool bit) {
    if (bit) odds = static_cast<Odds>(odds - (odds >> kLearning));
    else odds = static_cast<Odds>(odds + (((1 << kOddsBits) - odds) >> kLearning));
}

constexpr uint32_t kLeastRange = 1u << 24;

// Range coder: narrows a range by the odds of each bit, and writes the bytes that no longer change.
class Encoder {
public:
    bool bit(Odds& odds, bool value) {
        const uint32_t zero = (range_ >> kOddsBits) * odds;
        if (value) low_ += zero, range_ -= zero;
        else range_ = zero;
        learn(odds, value);
        for (; range_ < kLeastRange; range_ <<= 8) shift();
        return value;
    }
    std::vector<std::byte> finish() && {
        for (int i = 0; i < 5; ++i) shift();
        return std::move(out_);
    }

private:
    // A byte of 255 waits, since a carry can still turn it and the one before over.
    void shift() {
        const auto carry = static_cast<uint8_t>(low_ >> 32);
        if (carry || low_ < 0xff000000u) {
            out_.push_back(static_cast<std::byte>(last_ + carry));
            out_.insert(out_.end(), std::exchange(waiting_, 0), static_cast<std::byte>(0xff + carry));
            last_ = static_cast<uint8_t>(low_ >> 24);
        } else {
            ++waiting_;
        }
        low_ = (low_ & 0x00ffffffu) << 8;
    }

    std::vector<std::byte> out_;
    uint64_t low_ = 0;
    uint32_t range_ = 0xffffffffu;
    uint8_t last_ = 0;
    size_t waiting_ = 0;
};

class Decoder {
public:
    explicit Decoder(std::span<const std::byte> bytes) : at_(bytes.data()), end_(bytes.data() + bytes.size()) {
        for (int i = 0; i < 5; ++i) shift();
    }
    // Takes a value as the encoder does, but ignores it.
    bool bit(Odds& odds, bool) {
        const uint32_t zero = (range_ >> kOddsBits) * odds;
        const bool value = code_ >= zero;
        if (value) code_ -= zero, range_ -= zero;
        else range_ = zero;
        learn(odds, value);
        for (; range_ < kLeastRange; range_ <<= 8) shift();
        return value;
    }
    bool done() const { return at_ == end_ && code_ == 0; }

private:
    void shift() {
        if (at_ == end_) throw VoxFormatError("packed voxels end too early");
        code_ = code_ << 8 | std::to_integer<uint32_t>(*at_++);
    }

    const std::byte *at_, *end_;
    uint32_t range_ = 0xffffffffu, code_ = 0;
};

// A block with one more cell before it along each axis. Those are empty.
constexpr size_t kSide = kBlockSize + 1;
using Framed = std::array<uint8_t, kSide * kSide * kSide>;
constexpr size_t framed_row(int row) {
    const auto y = static_cast<size_t>(row % kBlockSize), z = static_cast<size_t>(row / kBlockSize);
    return 1 + kSide * (y + 1 + kSide * (z + 1));
}
constexpr int kRows = kBlockSize * kBlockSize;

struct AllOdds {
    // By which neighbors are filled, and which of the nearest three are the same.
    std::array<std::array<std::array<Odds, 8>, 128>, 3> guess;
    std::array<Odds, 256> color;
    AllOdds() {
        for (auto& tried : guess)
            for (auto& filled : tried) filled.fill(kEven);
        color.fill(kEven);
    }
};

// The encoder reads the cell, the decoder writes it. What both do in between has to be the same, so it is the same code.
template <typename Coder>
void code_cell(Coder& coder, AllOdds& odds, uint8_t* cell) {
    const auto before = [&](size_t x, size_t y, size_t z) { return *(cell - x - kSide * (y + kSide * z)); };
    const uint8_t x = before(1, 0, 0), y = before(0, 1, 0), z = before(0, 0, 1);
    const auto flag = [](bool on, int place) { return static_cast<size_t>(on) << place; };
    const size_t filled = flag(x, 0) | flag(y, 1) | flag(z, 2) | flag(before(1, 1, 0), 3) | flag(before(1, 0, 1), 4) | flag(before(0, 1, 1), 5) | flag(before(1, 1, 1), 6);
    const size_t same = flag(x == y, 0) | flag(x == z, 1) | flag(y == z, 2);

    size_t tried = 0;
    const auto is = [&](uint8_t guess) {
        const bool right = coder.bit(odds.guess[tried++][filled][same], *cell == guess);
        if (right) *cell = guess;
        return right;
    };
    // Nearly always the first one.
    const uint8_t first = y == z ? y : x;
    if (is(first)) return;
    if (x != first && is(x)) return;
    if (y != first && y != x && is(y)) return;
    if (z != first && z != x && z != y && is(z)) return;
    size_t color = 1;
    for (int i = 7; i >= 0; --i) color = color << 1 | flag(coder.bit(odds.color[color], (*cell >> i & 1) != 0), 0);
    *cell = static_cast<uint8_t>(color);
}

template <typename Coder>
void code_block(Coder& coder, AllOdds& odds, Framed& cells) {
    for (int row = 0; row < kRows; ++row)
        for (size_t i = 0; i < kBlockSize; ++i) code_cell(coder, odds, &cells[framed_row(row) + i]);
}

}  // namespace

std::vector<std::byte> packed(std::span<const PlacedBlock> blocks) {
    Encoder coder;
    AllOdds odds;
    Framed cells{};
    for (const PlacedBlock& b : blocks) {
        for (int row = 0; row < kRows; ++row) std::copy_n(b.cells->data() + row * kBlockSize, kBlockSize, &cells[framed_row(row)]);
        code_block(coder, odds, cells);
    }
    return std::move(coder).finish();
}

void unpack(std::span<const std::byte> bytes, std::span<Block* const> blocks) {
    Decoder coder(bytes);
    AllOdds odds;
    Framed cells{};
    for (Block* b : blocks) {
        code_block(coder, odds, cells);
        for (int row = 0; row < kRows; ++row) std::copy_n(&cells[framed_row(row)], kBlockSize, b->data() + row * kBlockSize);
    }
    if (!coder.done()) throw VoxFormatError("packed voxels do not end where they should");
}

}  // namespace vxl
