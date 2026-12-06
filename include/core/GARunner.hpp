#pragma once

#include "core/EvaluationScratchpad.hpp"
#include "core/ICostEvaluator.hpp"
#include "core/IGAEngine.hpp"
#include "core/IPlacementDecoder.hpp"
#include "core/Individual.hpp"
#include "core/PopulationState.hpp"

#include <functional>
#include <random>
#include <vector>

namespace core {

// Генетический алгоритм для оптимизации Sequence Pair с поддержкой OpenMP
class GARunner : public IGAEngine {
public:
    GARunner(const IPlacementDecoder& decoder, const ICostEvaluator& evaluator);
    ~GARunner() override = default;

    PlacementResult run(const InputContext& context, uint32_t seed = 42) override;

    using ProgressCallback = std::function<void(int gen, int total_gen, double best_cost, double best_hpwl)>;

    PlacementResult run_with_progress(
        const InputContext& context,
        uint32_t seed,
        const ProgressCallback& progress_cb);

    // Операторы ГА (открыты для модульных тестов)
    int tournament_select(
        const std::vector<Individual>& pop,
        int tournament_size,
        std::mt19937& rng) const;

    void order_crossover(
        const std::vector<int>& p1,
        const std::vector<int>& p2,
        std::vector<int>& child,
        std::mt19937& rng) const;

    void pmx_crossover(
        const std::vector<int>& p1,
        const std::vector<int>& p2,
        std::vector<int>& child,
        std::mt19937& rng) const;

    void mutate_swap(
        std::vector<int>& perm,
        std::mt19937& rng) const;

    void mutate_rotate(
        std::vector<uint8_t>& is_rot,
        const InputContext& context,
        std::mt19937& rng) const;

    int compute_convergence_generation(
        const std::vector<double>& history,
        int total_generations) const;

private:
    const IPlacementDecoder& decoder_;
    const ICostEvaluator& evaluator_;

    void initialize_population(
        PopulationState& state,
        const InputContext& context,
        std::mt19937& rng) const;

    void evaluate_population_parallel(
        std::vector<Individual>& pop,
        const InputContext& context,
        std::vector<EvaluationScratchpad>& scratchpads) const;
};

} // namespace core
