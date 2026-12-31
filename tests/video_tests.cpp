#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include "core/errors.hpp"
#include "core/vox_io.hpp"
#include "gif_reader.hpp"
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

TEST_CASE("the parts of a video fill its file") {
    const auto folder = empty_folder();
    const auto video = platform::create_video(folder / "turn.mp4", {62, 34, 30});
    for (int i = 0; i < 40; ++i) video->add(std::span(kImage).first(62 * 34 * 4));
    video->finish();
    const std::vector<std::byte> file = read_file(folder / "turn.mp4");
    const auto number = [&](size_t at, size_t bytes) {
        size_t value = 0;
        for (size_t i = 0; i < bytes; ++i) value = value * 256 + std::to_integer<size_t>(file.at(at + i));
        return value;
    };
    std::set<std::string> names;
    size_t at = 0;
    while (at < file.size()) {
        std::string name;
        for (size_t i = 4; i < 8; ++i) name += std::to_integer<char>(file.at(at + i));
        names.insert(name);
        const size_t size = number(at, 4) == 1 ? number(at + 8, 8) : number(at, 4);
        REQUIRE(size >= 8);
        at += size;
    }
    CHECK(at == file.size());
    for (const char* name : {"ftyp", "mdat", "moov"}) CHECK(names.contains(name));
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

TEST_CASE("a GIF behaves like a video") {
    const auto folder = empty_folder();
    const platform::VideoFormat odd{63, 48, 30};
    const std::vector<std::byte> image(63 * 48 * 4, std::byte{120});
    {
        const auto stopped = platform::create_video(folder / "turn é.gif", odd);
        stopped->add(image);
    }
    CHECK(files_in(folder) == 0);
    const auto gif = platform::create_video(folder / "turn é.gif", odd);
    for (int i = 0; i < 3; ++i) gif->add(image);
    CHECK_FALSE(std::filesystem::exists(folder / "turn é.gif"));
    gif->finish();
    CHECK(files_in(folder) == 1);
    CHECK(GifReader(read_file(folder / "turn é.gif")).read().pictures.size() == 3);
    CHECK_THROWS_AS(platform::create_video(folder / "none" / "turn.gif", odd), FileError);
}

TEST_CASE("what cannot be written is refused") {
    const auto folder = empty_folder();
    CHECK_THROWS_AS(platform::create_video(folder / "none" / "turn.mp4", {64, 48, 30}), FileError);
    const auto video = platform::create_video(folder / "turn.mp4", {64, 48, 30});
    CHECK_THROWS_AS(video->add(std::span(kImage).first(100)), InvalidArgument);
}
