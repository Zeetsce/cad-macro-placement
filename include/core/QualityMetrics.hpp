#pragma once

namespace core {

// Метрики качества итогового размещения
struct QualityMetrics {
    double total_hpwl = 0.0;
    double total_area = 0.0;
    double actual_width = 0.0;
    double actual_height = 0.0;
    double chip_utilization = 0.0;
    double final_cost = 0.0;
};

} // namespace core
