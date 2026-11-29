#pragma once

namespace core {

// Размещенный на кристалле блок с итоговыми координатами
struct PlacedBlock {
    int block_id = -1;

    double x = 0.0;
    double y = 0.0;
    double width = 0.0;
    double height = 0.0;

    double center_x = 0.0;
    double center_y = 0.0;

    bool is_rotated = false;
};

} // namespace core
