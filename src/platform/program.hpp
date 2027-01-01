#pragma once

#include <functional>

#include "platform.hpp"

namespace vxl::platform {

// Starts a program with exactly these arguments. No shell reads them. The first is its full path. On Windows, a name alone
// means one of the programs that are part of Windows.
// `folder` is where it runs, for names that are not full paths. Empty means the same as this program.
// `on_news` runs on another thread whenever there is output, and at the end.
std::unique_ptr<Program> start_program(const std::vector<std::string>& arguments, const std::filesystem::path& folder, std::function<void()> on_news);

}  // namespace vxl::platform
