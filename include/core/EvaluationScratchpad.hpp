#pragma once

#include <cstddef>
#include <vector>

namespace core {

// Предвыделенный буфер для декодирования и оценки без аллокаций в цикле поколений
struct EvaluationScratchpad {
    std::vector<double> x;
    std::vector<double> y;
    std::vector<double> w;
    std::vector<double> h;

    std::vector<double> center_x;
    std::vector<double> center_y;

    std::vector<int> position_in_plus;
    std::vector<int> position_in_minus;
    std::vector<double> length_buffer;

    void resize(size_t block_count) {
        x.resize(block_count);
        y.resize(block_count);
        w.resize(block_count);
        h.resize(block_count);
        center_x.resize(block_count);
        center_y.resize(block_count);
        position_in_plus.resize(block_count);
        position_in_minus.resize(block_count);
        length_buffer.resize(block_count);
    }
};

} // namespace core
