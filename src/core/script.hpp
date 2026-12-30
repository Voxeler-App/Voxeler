#pragma once

#include <span>
#include <string>
#include <vector>

#include "voxel_model.hpp"

namespace vxl {

// Small expression language that computes one palette index per voxel. No loops, so every script ends.
//
//   # Rolling hills
//   arg scale = 24 [4 .. 128]
//   height = sz / 2 + noise(x / scale, y / scale) * 12
//   z < height ? color : old
//
// The last line is the result. 0 removes the voxel.
// Values: x y z, sx sy sz (volume size), color (brush), old (current voxel), frame, pi.
// Operators: + - * / %  < <= > >= == !=  && || !  a ? b : c
// Functions: see kScriptFunctions.
inline constexpr const char* kScriptFunctions =
    "abs floor ceil round fract sqrt sin cos tan exp log sign min max mod pow atan step clamp mix smooth length "
    "noise fbm cells random voxel";

struct ScriptArgument {
    std::string name;
    float value = 0.0f, low = 0.0f, high = 1.0f;
    bool whole = false;  // declared with whole numbers only
};

struct ScriptStep {
    int op = 0;
    int a = -1, b = -1, c = -1;
    float number = 0.0f;
};

struct Script {
    std::vector<ScriptArgument> arguments;
    std::vector<ScriptStep> steps;  // step i writes row i; the last one is the result
};

struct ScriptInputs {
    uint8_t color = 1;
    int frame = 0;
    std::vector<float> arguments;  // one per script argument
};

Script compile_script(const std::string& source);
// `mask` limits the cells written. Empty means all.
VoxelModel run_script(const Script& script, const VoxelModel& model, std::span<const uint8_t> mask, const ScriptInputs& inputs);

struct NamedScript {
    std::string name, source;
};
const std::vector<NamedScript>& script_library();

}  // namespace vxl
