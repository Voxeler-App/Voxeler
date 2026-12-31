#pragma once

#include <stdexcept>
#include <string>

namespace vxl {

struct VoxFormatError : std::runtime_error {
    using std::runtime_error::runtime_error;
};
struct ImportError : std::runtime_error {
    using std::runtime_error::runtime_error;
};
struct InvalidArgument : std::invalid_argument {
    using std::invalid_argument::invalid_argument;
};
struct SceneError : std::runtime_error {
    using std::runtime_error::runtime_error;
};
struct ScriptError : std::runtime_error {
    using std::runtime_error::runtime_error;
};
struct FileError : std::runtime_error {
    using std::runtime_error::runtime_error;
};
struct ProgramError : std::runtime_error {
    using std::runtime_error::runtime_error;
};
struct GpuError : std::runtime_error {
    using std::runtime_error::runtime_error;
};
struct Stopped : std::runtime_error {
    using std::runtime_error::runtime_error;
};

}  // namespace vxl
