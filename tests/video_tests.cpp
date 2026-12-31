#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <filesystem>
#include <vector>

#include "core/errors.hpp"
#include "core/vox_io.hpp"
#include "platform/video.hpp"

using namespace vxl;

namespace {

const std::vector<std::byte> kImage(64 * 48 * 4, std::byte{120});

std::filesystem::path empty_folder() {
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "voxeler video tests";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directory(folder);
    return folder;
}

ptrdiff_t files_in(const std::filesystem::path& folder) { return std::distance(std::filesystem::directory_iterator(folder), {}); }

}  // namespace

TEST_CASE("a finished video is the only file left") {
    const auto folder = empty_folder();
    const auto video = platform::create_video(folder / "turn é.mp4", {64, 48, 30});
    for (int i = 0; i < 40; ++i) video->add(kImage);
    CHECK_FALSE(std::filesystem::exists(folder / "turn é.mp4"));
    video->finish();
    CHECK(files_in(folder) == 1);
    CHECK(std::filesystem::file_size(folder / "turn é.mp4") > 500);
}

TEST_CASE("a stopped video leaves nothing, and an older one as it was") {
    const auto folder = empty_folder();
    const std::vector<std::byte> old(10, std::byte{7});
    write_file(folder / "turn.mp4", old);
    for (const int images : {0, 1, 40}) {
        const auto video = platform::create_video(folder / "turn.mp4", {64, 48, 30});
        for (int i = 0; i < images; ++i) video->add(kImage);
    }
    CHECK(files_in(folder) == 1);
    CHECK(read_file(folder / "turn.mp4") == old);
    const auto video = platform::create_video(folder / "turn.mp4", {64, 48, 30});
    video->add(kImage);
    video->finish();
    CHECK(files_in(folder) == 1);
    CHECK(read_file(folder / "turn.mp4") != old);
}

TEST_CASE("what cannot be written is refused") {
    const auto folder = empty_folder();
    CHECK_THROWS_AS(platform::create_video(folder / "none" / "turn.mp4", {64, 48, 30}), FileError);
    const auto video = platform::create_video(folder / "turn.mp4", {64, 48, 30});
    CHECK_THROWS_AS(video->add(std::span(kImage).first(100)), InvalidArgument);
}
