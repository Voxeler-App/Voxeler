#include "stamp.hpp"

namespace vxl {

FlatStamp starter_stamp() {
    FlatStamp s;
    for (int i = 1; i < s.size - 1; ++i)
        for (int j = 3; j < 5; ++j) s.cells[FlatStamp::index(i, j)] = s.cells[FlatStamp::index(j, i)] = 1;
    return s;
}

FlatStamp inverted(const FlatStamp& stamp) {
    FlatStamp out = stamp;
    for (int row = 0; row < stamp.size; ++row)
        for (int column = 0; column < stamp.size; ++column) out.cells[FlatStamp::index(column, row)] ^= 1;
    return out;
}

FlatStamp turned_clockwise(const FlatStamp& stamp) {
    FlatStamp out = stamp;
    for (int row = 0; row < stamp.size; ++row)
        for (int column = 0; column < stamp.size; ++column) out.cells[FlatStamp::index(stamp.size - 1 - row, column)] = stamp.cells[FlatStamp::index(column, row)];
    return out;
}

VoxelModel stamp_model(const FlatStamp& stamp, uint8_t color) {
    if (stamp.size < 1 || stamp.size > kMaxStampSize) throw InvalidArgument("stamp size out of range: " + std::to_string(stamp.size));
    VoxelModel out({stamp.size, stamp.size, stamp.depth});
    for_each_cell(out.size(), [&](Vec3i p) {
        if (stamp.cells[FlatStamp::index(p.x, stamp.size - 1 - p.y)]) out.set(p, color);
    });
    return out;
}

}  // namespace vxl
