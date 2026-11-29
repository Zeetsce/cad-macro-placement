#pragma once

#include <cstdint>
#include <limits>
#include <vector>

namespace core {

// Особь в представлении Sequence Pair
struct Individual {
    std::vector<int> gamma_plus;
    std::vector<int> gamma_minus;

    // uint8_t вместо vector<bool> для потокобезопасного доступа
    std::vector<uint8_t> is_rotated;

    double fitness = std::numeric_limits<double>::infinity();
    double raw_hpwl = 0.0;
    double raw_area = 0.0;
    bool is_feasible = true;
};

} // namespace core
