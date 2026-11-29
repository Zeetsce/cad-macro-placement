#pragma once

#include <cstdint>

namespace core {

// Статистика времени, памяти и сходимости
struct ExecutionStats {
    int64_t elapsed_time_ms = 0;
    double peak_memory_mb = 0.0;
    int total_generations = 0;
    int convergence_generation = -1;
};

} // namespace core
