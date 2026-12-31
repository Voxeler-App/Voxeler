#pragma once

#include <stdexcept>
#include <string>

#include "format/errors.hpp"

namespace vxl {

struct ImportError : std::runtime_error {
    using std::runtime_error::runtime_error;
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
