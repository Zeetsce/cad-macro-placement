#pragma once

#include "core/Individual.hpp"

#include <vector>

namespace core {

// Состояние популяции с двойной буферизацией поколений
struct PopulationState {
    int current_generation = 0;

    std::vector<Individual> individuals;
    std::vector<Individual> next_generation;

    Individual best_ever;
    std::vector<double> best_fitness_history;
};

} // namespace core
