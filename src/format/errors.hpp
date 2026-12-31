#pragma once

#include <stdexcept>

namespace vxl {

struct VoxFormatError : std::runtime_error {
    using std::runtime_error::runtime_error;
};
struct InvalidArgument : std::invalid_argument {
    using std::invalid_argument::invalid_argument;
};

}  // namespace vxl
