#include "core/errors.hpp"
#include "video.hpp"

namespace vxl::platform {

std::unique_ptr<Video> create_mp4(const std::filesystem::path&, const VideoFormat&) { throw FileError("Voxeler cannot write videos on this system yet. Save a GIF or images instead."); }

}  // namespace vxl::platform
