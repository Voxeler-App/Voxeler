#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>

#include "stop.hpp"

namespace vxl {

// FIPS 180-4. Only for comparing files with known ones, not for secrets.
class Sha256 {
public:
    void add(std::span<const std::byte> bytes);
    // 64 lowercase hexadecimal digits. Nothing can be added afterwards.
    std::string finish();

private:
    void take_block();

    std::array<uint32_t, 8> state_{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    std::array<std::byte, 64> block_{};
    size_t filled_ = 0;
    uint64_t length_ = 0;
};

// Throws Stopped.
std::string sha256_of(const std::filesystem::path& file, const StopFlag& stop);

}  // namespace vxl
