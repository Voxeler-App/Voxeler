#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <span>

namespace vxl::platform {

// A file that has its name only once it is complete. Destroying this before leaves nothing.
class PartialFile {
public:
    explicit PartialFile(const std::filesystem::path& path);
    ~PartialFile();
    PartialFile(const PartialFile&) = delete;
    PartialFile& operator=(const PartialFile&) = delete;

    void write(std::span<const std::byte> bytes);
    void overwrite(uint64_t place, std::span<const std::byte> bytes);
    void finish();

private:
    void check() const;

    std::filesystem::path path_, partial_;
    std::ofstream file_;
    bool finished_ = false;
};

}  // namespace vxl::platform
