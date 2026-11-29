#pragma once

#include <vector>

namespace core {

// Параметры кристалла и глобальные ограничения
struct ChipSpec {
    double width = 0.0;
    double height = 0.0;
    double grid_size = 1.0;
    bool rotation_allowed = false;
};

// Характеристики макроблока
struct BlockData {
    int id = -1;
    double width = 0.0;
    double height = 0.0;
    double weight = 1.0;
    bool rotation_allowed = false;
};

// Цепь (гиперребро) — список индексов связанных блоков
struct NetData {
    int id = -1;
    std::vector<int> connected_block_ids;
};

enum class SelectionMethod {
    TOURNAMENT,
    ROULETTE
};

enum class CrossoverType {
    ORDER_CROSSOVER,
    PARTIALLY_MAPPED_CROSSOVER
};

// Параметры генетического алгоритма
struct GAConfig {
    int population_size = 50;
    int generations = 100;
    int tournament_size = 3;
    int elit_count = 2;

    double crossover_prob = 0.8;
    double mutation_prob = 0.15;

    double hpwl_weight = 0.7;
    double area_weight = 0.3;

    SelectionMethod selection = SelectionMethod::TOURNAMENT;
    CrossoverType crossover = CrossoverType::ORDER_CROSSOVER;
};

} // namespace core
