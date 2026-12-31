#include "partial_file.hpp"

#include "core/errors.hpp"
#include "core/paths.hpp"

namespace vxl::platform {

PartialFile::PartialFile(const std::filesystem::path& path) : path_(path), partial_(path) {
    partial_ += ".part";
    std::filesystem::remove(partial_);
    file_.open(partial_, std::ios::binary | std::ios::trunc);
    check();
}

PartialFile::~PartialFile() {
    if (finished_) return;
    file_.close();
    std::error_code ignored;
    std::filesystem::remove(partial_, ignored);
}

void PartialFile::write(std::span<const std::byte> bytes) {
    file_.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    check();
}

void PartialFile::overwrite(uint64_t place, std::span<const std::byte> bytes) {
    file_.seekp(static_cast<std::streamoff>(place));
    write(bytes);
    file_.seekp(0, std::ios::end);
    check();
}

void PartialFile::finish() {
    file_.close();
    check();
    std::filesystem::rename(partial_, path_);
    finished_ = true;
}

void PartialFile::check() const {
    if (!file_) throw FileError("cannot write " + to_utf8(path_.filename()));
}

}  // namespace vxl::platform
