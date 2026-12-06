#include "core/GARunner.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <numeric>

#ifdef _OPENMP
#include <omp.h>
#endif

namespace core {
namespace {

bool is_better_individual(const Individual& a, const Individual& b) noexcept {
    if (a.is_feasible != b.is_feasible) {
        return a.is_feasible;
    }
    return a.fitness < b.fitness;
}

int roulette_select(const std::vector<Individual>& pop, std::mt19937& rng) {
    if (pop.empty()) {
        return 0;
    }
    double min_fit = pop[0].fitness;
    for (size_t i = 1; i < pop.size(); ++i) {
        if (pop[i].fitness < min_fit) {
            min_fit = pop[i].fitness;
        }
    }

    double total_weight = 0.0;
    for (const auto& ind : pop) {
        const double diff = std::max(0.0, ind.fitness - min_fit);
        total_weight += 1.0 / (1.0 + diff);
    }

    if (total_weight <= 0.0 || !std::isfinite(total_weight)) {
        std::uniform_int_distribution<size_t> fallback(0, pop.size() - 1);
        return static_cast<int>(fallback(rng));
    }

    std::uniform_real_distribution<double> dist(0.0, total_weight);
    const double target = dist(rng);
    double accum = 0.0;
    for (size_t i = 0; i < pop.size(); ++i) {
        const double diff = std::max(0.0, pop[i].fitness - min_fit);
        accum += 1.0 / (1.0 + diff);
        if (accum >= target) {
            return static_cast<int>(i);
        }
    }
    return static_cast<int>(pop.size() - 1);
}

// Текущие вероятности наследования и мутации зависят от прогресса поиска.
class EvolutionRates {
public:
    EvolutionRates(const GAConfig& config, const Individual& best)
        : base_crossover_(std::clamp(config.crossover_prob, 0.0, 1.0)),
          base_mutation_(std::clamp(config.mutation_prob, 0.0, 1.0)),
          plateau_window_(std::clamp(config.generations / 15, 10, 20)),
          reference_cost_(best.fitness), reference_feasible_(best.is_feasible),
          crossover_(base_crossover_), mutation_(base_mutation_) {}

    double crossover() const { return crossover_; }
    double mutation() const { return mutation_; }

    void observe(const Individual& best) {
        constexpr double min_relative_improvement = 1e-4;
        const double improvement = (reference_cost_ - best.fitness) /
                                   std::max(1.0, std::abs(reference_cost_));
        // Первое допустимое размещение завершает плато даже при росте стоимости.
        if (best.is_feasible != reference_feasible_ || improvement > min_relative_improvement) {
            reference_cost_ = best.fitness;
            reference_feasible_ = best.is_feasible;
            stagnant_generations_ = 0;
            crossover_ = base_crossover_;
            mutation_ = base_mutation_;
        } else if (++stagnant_generations_ >= plateau_window_) {
            const int adaptation_steps = stagnant_generations_ - plateau_window_ + 1;
            const double ramp = std::min(1.0, static_cast<double>(adaptation_steps) / plateau_window_);
            crossover_ = std::max(0.0, base_crossover_ - 0.12 * ramp);
            mutation_ = std::min(std::max(0.40, base_mutation_), base_mutation_ * (1.0 + ramp));
        }
    }

private:
    const double base_crossover_;
    const double base_mutation_;
    const int plateau_window_;
    double reference_cost_;
    bool reference_feasible_;
    double crossover_;
    double mutation_;
    int stagnant_generations_ = 0;
};

} // namespace

GARunner::GARunner(const IPlacementDecoder& decoder, const ICostEvaluator& evaluator)
    : decoder_(decoder), evaluator_(evaluator) {}

PlacementResult GARunner::run(const InputContext& context, uint32_t seed) {
    return run_with_progress(context, seed, nullptr);
}

PlacementResult GARunner::run_with_progress(
    const InputContext& context,
    uint32_t seed,
    const ProgressCallback& progress_cb) {
    auto start_time = std::chrono::high_resolution_clock::now();

    if (context.blocks.empty() || context.ga_config.population_size < 1 || context.ga_config.generations < 1) {
        PlacementResult empty_res;
        empty_res.stats.total_generations = std::max(0, context.ga_config.generations);
        empty_res.stats.convergence_generation = empty_res.stats.total_generations;
        return empty_res;
    }

    std::mt19937 rng(seed);
    PopulationState state;
    initialize_population(state, context, rng);

    int thread_count = 1;
#ifdef _OPENMP
    thread_count = std::min(omp_get_max_threads(), context.ga_config.population_size);
#endif
    std::vector<EvaluationScratchpad> scratchpads(static_cast<size_t>(thread_count));
    for (auto& scratchpad : scratchpads) {
        scratchpad.resize(context.blocks.size());
    }
    evaluate_population_parallel(state.individuals, context, scratchpads);

    const auto& config = context.ga_config;
    const int pop_size = config.population_size;
    const int total_gen = config.generations;
    state.best_ever = *std::min_element(state.individuals.begin(), state.individuals.end(),
                                       is_better_individual);
    state.best_fitness_history.reserve(static_cast<size_t>(total_gen));
    state.best_fitness_history.push_back(state.best_ever.fitness);

    if (progress_cb) {
        progress_cb(1, total_gen, state.best_ever.fitness, state.best_ever.raw_hpwl);
    }

    const int elit_count = std::clamp(config.elit_count, 0, pop_size - 1);
    EvolutionRates rates(config, state.best_ever);
    const size_t num_blocks = context.blocks.size();

    std::vector<size_t> rank(static_cast<size_t>(pop_size));
    std::uniform_real_distribution<double> real_dist(0.0, 1.0);
    const auto select_parent = [&]() -> const Individual& {
        const int index = config.selection == SelectionMethod::ROULETTE
            ? roulette_select(state.individuals, rng)
            : tournament_select(state.individuals, config.tournament_size, rng);
        return state.individuals[static_cast<size_t>(index)];
    };

    // Эволюционный цикл
    for (int gen = 1; gen < total_gen; ++gen) {
        state.current_generation = gen;

        if (elit_count > 0) {
            // Сортируем только индексы особей, которые перейдут в следующее поколение.
            std::iota(rank.begin(), rank.end(), 0);
            std::partial_sort(
                rank.begin(),
                rank.begin() + elit_count,
                rank.end(),
                [&](size_t a, size_t b) {
                    const auto& ia = state.individuals[a];
                    const auto& ib = state.individuals[b];
                    return is_better_individual(ia, ib) ||
                           (!is_better_individual(ib, ia) && a < b);
                });
        }

        // 1. Элитизм: копирование лучших особей
        for (int e = 0; e < elit_count; ++e) {
            state.next_generation[static_cast<size_t>(e)] = state.individuals[rank[static_cast<size_t>(e)]];
        }

        // 2. Рождение потомков
        for (int i = elit_count; i < pop_size; ++i) {
            const auto& p1 = select_parent();
            const auto& p2 = select_parent();
            auto& child = state.next_generation[static_cast<size_t>(i)];

            // Кроссовер
            if (real_dist(rng) < rates.crossover()) {
                if (config.crossover == CrossoverType::PARTIALLY_MAPPED_CROSSOVER) {
                    pmx_crossover(p1.gamma_plus, p2.gamma_plus, child.gamma_plus, rng);
                    pmx_crossover(p1.gamma_minus, p2.gamma_minus, child.gamma_minus, rng);
                } else {
                    order_crossover(p1.gamma_plus, p2.gamma_plus, child.gamma_plus, rng);
                    order_crossover(p1.gamma_minus, p2.gamma_minus, child.gamma_minus, rng);
                }

                // Наследование флагов поворота
                for (size_t b = 0; b < num_blocks; ++b) {
                    child.is_rotated[b] = (real_dist(rng) < 0.5) ? p1.is_rotated[b] : p2.is_rotated[b];
                }
            } else {
                child.gamma_plus = p1.gamma_plus;
                child.gamma_minus = p1.gamma_minus;
                child.is_rotated = p1.is_rotated;
            }

            // Мутации
            if (real_dist(rng) < rates.mutation()) {
                mutate_swap(child.gamma_plus, rng);
            }
            if (real_dist(rng) < rates.mutation()) {
                mutate_swap(child.gamma_minus, rng);
            }
            if (real_dist(rng) < rates.mutation()) {
                mutate_rotate(child.is_rotated, context, rng);
            }
        }

        // 3. Параллельная оценка нового поколения
        evaluate_population_parallel(state.next_generation, context, scratchpads);

        // 4. Двойная буферизация
        std::swap(state.individuals, state.next_generation);

        // Обновление лучшей особи
        for (const auto& ind : state.individuals) {
            if (is_better_individual(ind, state.best_ever)) {
                state.best_ever = ind;
            }
        }
        state.best_fitness_history.push_back(state.best_ever.fitness);

        rates.observe(state.best_ever);

        if (progress_cb) {
            progress_cb(gen + 1, total_gen, state.best_ever.fitness, state.best_ever.raw_hpwl);
        }
    }

    auto end_time = std::chrono::high_resolution_clock::now();
    const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(end_time - start_time).count();

    // Материализация финального размещения
    PlacementResult result;
    result.blocks = decoder_.decode_to_layout(state.best_ever, context);
    result.fitness_history = state.best_fitness_history;

    // Расчет метрик качества
    result.metrics.final_cost = state.best_ever.fitness;
    result.metrics.total_hpwl = state.best_ever.raw_hpwl;
    result.metrics.total_area = state.best_ever.raw_area;

    double max_x = 0.0, max_y = 0.0, sum_blocks_area = 0.0;
    for (const auto& b : result.blocks) {
        max_x = std::max(max_x, b.x + b.width);
        max_y = std::max(max_y, b.y + b.height);
        sum_blocks_area += (b.width * b.height);
    }
    result.metrics.actual_width = max_x;
    result.metrics.actual_height = max_y;
    result.metrics.chip_utilization = (result.metrics.total_area > 0.0)
        ? std::min(1.0, sum_blocks_area / result.metrics.total_area) : 0.0;

    // Телеметрия
    result.stats.elapsed_time_ms = elapsed_ms;
    result.stats.total_generations = total_gen;
    result.stats.convergence_generation = compute_convergence_generation(state.best_fitness_history, total_gen);

    return result;
}

namespace {

struct SequencePairSeed {
    std::vector<int> plus;
    std::vector<int> minus;
    std::vector<uint8_t> rotations;
};

std::vector<SequencePairSeed> build_initial_seeds(const InputContext& context,
                                                const std::vector<int>& base_perm) {
    const size_t n = base_perm.size();

    auto pack_rows = [&](const std::vector<int>& order, bool rotate_all) {
        SequencePairSeed seed;
        seed.rotations.resize(n);
        std::vector<size_t> row_starts{0};
        double x = 0.0;
        double y = 0.0;
        double row_height = 0.0;
        const double grid = context.chip.grid_size;
        const auto align = [grid](double edge) {
            return grid >= 1e-7 && edge > 1e-9 ? std::ceil(edge / grid - 1e-9) * grid : edge;
        };

        for (size_t index = 0; index < n; ++index) {
            const auto id = static_cast<size_t>(order[index]);
            const auto& block = context.blocks[id];
            const bool rotated = rotate_all && context.chip.rotation_allowed && block.rotation_allowed;
            const double width = rotated ? block.height : block.width;
            const double height = rotated ? block.width : block.height;
            if (width > context.chip.width + 1e-9) {
                return SequencePairSeed{};
            }
            if (x > 0.0 && x + width > context.chip.width + 1e-9) {
                row_starts.push_back(index);
                x = 0.0;
                y = align(y + row_height);
                row_height = 0.0;
            }
            if (y + height > context.chip.height + 1e-9) {
                return SequencePairSeed{};
            }
            seed.rotations[id] = static_cast<uint8_t>(rotated);
            x = align(x + width);
            row_height = std::max(row_height, height);
        }

        // Обратный порядок рядов в Gamma− задаёт вертикальный порядок между ними.
        seed.plus = order;
        seed.minus.reserve(n);
        auto row_end = order.end();
        for (auto row = row_starts.rbegin(); row != row_starts.rend(); ++row) {
            const auto row_begin = order.begin() + static_cast<std::ptrdiff_t>(*row);
            seed.minus.insert(seed.minus.end(), row_begin, row_end);
            row_end = row_begin;
        }
        return seed;
    };

    std::vector<SequencePairSeed> seeds;
    seeds.reserve(32);

    auto add_seed = [&](const std::vector<int>& plus, const std::vector<int>& minus,
                        const std::vector<uint8_t>& rotations) {
        if (plus.empty()) {
            return;
        }
        for (const auto& s : seeds) {
            if (s.plus == plus && s.minus == minus && s.rotations == rotations) {
                return;
            }
        }
        seeds.push_back({plus, minus, rotations});
    };

    auto make_rot_all = [&]() {
        std::vector<uint8_t> rot(n, 0);
        if (context.chip.rotation_allowed) {
            for (size_t b = 0; b < n; ++b) {
                if (context.blocks[b].rotation_allowed) {
                    rot[b] = 1;
                }
            }
        }
        return rot;
    };
    auto make_rot_wide = [&]() {
        // Поворот «в ширину» для полочной укладки
        std::vector<uint8_t> rot(n, 0);
        if (!context.chip.rotation_allowed) {
            return rot;
        }
        for (size_t b = 0; b < n; ++b) {
            if (!context.blocks[b].rotation_allowed) {
                continue;
            }
            if (context.blocks[b].height > context.blocks[b].width) {
                rot[b] = 1;
            }
        }
        return rot;
    };

    auto add_order_family = [&](const std::vector<int>& order,
                                const std::vector<uint8_t>& rot) {
        std::vector<int> rev = order;
        std::reverse(rev.begin(), rev.end());
        add_seed(order, order, rot);
        add_seed(order, rev, rot);
        add_seed(rev, order, rot);
    };

    auto add_shelf_pair = [&](const std::vector<int>& order, bool rotate_all) {
        const auto seed = pack_rows(order, rotate_all);
        add_seed(seed.plus, seed.minus, seed.rotations);
        add_seed(seed.minus, seed.plus, seed.rotations);
    };

    auto add_shelf_reversed = [&](const std::vector<int>& order, bool rotate_all) {
        const auto seed = pack_rows(order, rotate_all);
        const std::vector<int> reversed_plus(seed.plus.rbegin(), seed.plus.rend());
        const std::vector<int> reversed_minus(seed.minus.rbegin(), seed.minus.rend());
        add_seed(reversed_plus, reversed_minus, seed.rotations);
        add_seed(seed.plus, reversed_minus, seed.rotations);
    };

    std::vector<int> by_height = base_perm;
    std::stable_sort(by_height.begin(), by_height.end(), [&](int a, int b) {
        return context.blocks[static_cast<size_t>(a)].height >
               context.blocks[static_cast<size_t>(b)].height;
    });
    std::vector<int> by_width = base_perm;
    std::stable_sort(by_width.begin(), by_width.end(), [&](int a, int b) {
        return context.blocks[static_cast<size_t>(a)].width >
               context.blocks[static_cast<size_t>(b)].width;
    });
    std::vector<int> by_area = base_perm;
    std::stable_sort(by_area.begin(), by_area.end(), [&](int a, int b) {
        const double aa = context.blocks[static_cast<size_t>(a)].width *
                          context.blocks[static_cast<size_t>(a)].height;
        const double bb = context.blocks[static_cast<size_t>(b)].width *
                          context.blocks[static_cast<size_t>(b)].height;
        return aa > bb;
    });
    std::vector<int> by_area_asc = by_area;
    std::reverse(by_area_asc.begin(), by_area_asc.end());

    // Короткие цепи дают больший вклад в приоритет связанных блоков.
    std::vector<double> net_score(n, 0.0);
    for (const auto& net : context.nets) {
        const size_t deg = net.connected_block_ids.size();
        if (deg < 2) {
            continue;
        }
        const double share = 1.0 / static_cast<double>(deg - 1);
        for (int id : net.connected_block_ids) {
            if (id < 0 || static_cast<size_t>(id) >= n) {
                continue;
            }
            net_score[static_cast<size_t>(id)] +=
                share * context.blocks[static_cast<size_t>(id)].weight;
        }
    }
    std::vector<int> by_net = base_perm;
    std::stable_sort(by_net.begin(), by_net.end(), [&](int a, int b) {
        const double sa = net_score[static_cast<size_t>(a)];
        const double sb = net_score[static_cast<size_t>(b)];
        if (sa != sb) {
            return sa > sb;
        }
        return context.blocks[static_cast<size_t>(a)].width *
                   context.blocks[static_cast<size_t>(a)].height >
               context.blocks[static_cast<size_t>(b)].width *
                   context.blocks[static_cast<size_t>(b)].height;
    });

    const std::vector<uint8_t> rot0(n, 0);
    const std::vector<uint8_t> rot_all = make_rot_all();
    const std::vector<uint8_t> rot_wide = make_rot_wide();

    const auto height_seed = pack_rows(by_height, false);
    const auto area_seed = pack_rows(by_area, context.chip.rotation_allowed);
    add_seed(height_seed.plus, height_seed.minus, height_seed.rotations);
    add_seed(area_seed.plus, area_seed.minus, area_seed.rotations);
    add_seed(height_seed.minus, height_seed.plus, height_seed.rotations);

    add_shelf_pair(by_width, false);
    add_shelf_pair(by_net, false);
    add_shelf_pair(by_area_asc, false);
    if (context.chip.rotation_allowed) {
        add_shelf_pair(by_height, true);
        add_shelf_pair(by_net, true);
        add_shelf_reversed(by_area, true);
    }
    add_shelf_reversed(by_height, false);
    add_shelf_reversed(by_net, false);

    if (static_cast<int>(seeds.size()) < std::min(3, context.ga_config.population_size)) {
        add_order_family(by_net, rot0);
        add_order_family(by_area, rot0);
        add_order_family(by_height, rot0);
        if (rot_wide != rot0) {
            add_order_family(by_net, rot_wide);
        }
        if (rot_all != rot0 && rot_all != rot_wide) {
            add_order_family(by_area, rot_all);
        }
    }

    return seeds;
}

} // namespace

void GARunner::initialize_population(
    PopulationState& state,
    const InputContext& context,
    std::mt19937& rng) const {
    const size_t n = context.blocks.size();
    const int pop_size = context.ga_config.population_size;

    state.individuals.resize(static_cast<size_t>(pop_size));
    state.next_generation.resize(static_cast<size_t>(pop_size));

    std::vector<int> base_perm(n);
    std::iota(base_perm.begin(), base_perm.end(), 0);
    const auto seeds = build_initial_seeds(context, base_perm);
    const int structured_budget = std::min({3, pop_size, static_cast<int>(seeds.size())});

    for (int i = 0; i < pop_size; ++i) {
        auto& ind = state.individuals[static_cast<size_t>(i)];
        ind.is_rotated.assign(n, 0);

        if (i < structured_budget) {
            const auto& seed = seeds[static_cast<size_t>(i)];
            ind.gamma_plus = seed.plus;
            ind.gamma_minus = seed.minus;
            ind.is_rotated = seed.rotations;
        } else {
            ind.gamma_plus = base_perm;
            ind.gamma_minus = base_perm;
            std::shuffle(ind.gamma_plus.begin(), ind.gamma_plus.end(), rng);
            std::shuffle(ind.gamma_minus.begin(), ind.gamma_minus.end(), rng);

            if (context.chip.rotation_allowed) {
                std::uniform_int_distribution<int> bin_dist(0, 1);
                for (size_t b = 0; b < n; ++b) {
                    if (context.blocks[b].rotation_allowed) {
                        ind.is_rotated[b] = static_cast<uint8_t>(bin_dist(rng));
                    }
                }
            }
        }

        // Предвыделение буферов следующего поколения
        state.next_generation[static_cast<size_t>(i)].gamma_plus.resize(n);
        state.next_generation[static_cast<size_t>(i)].gamma_minus.resize(n);
        state.next_generation[static_cast<size_t>(i)].is_rotated.resize(n);
    }

    // Заменяем несколько случайных особей в хвосте, сохраняя состояние генератора.
    const int extra_cap = static_cast<int>(static_cast<size_t>(pop_size) * 8 / 100);
    const int extra_available = static_cast<int>(seeds.size()) - structured_budget;
    const int extra_slots = pop_size - structured_budget;
    const int extra_n = std::min({extra_cap, extra_available, extra_slots});
    for (int k = 0; k < extra_n; ++k) {
        const int dest = pop_size - 1 - k;
        const auto& seed = seeds[static_cast<size_t>(structured_budget + k)];
        auto& ind = state.individuals[static_cast<size_t>(dest)];
        ind.gamma_plus = seed.plus;
        ind.gamma_minus = seed.minus;
        ind.is_rotated = seed.rotations;
    }
}

void GARunner::evaluate_population_parallel(
    std::vector<Individual>& pop,
    const InputContext& context,
    std::vector<EvaluationScratchpad>& scratchpads) const {

    const int pop_size = static_cast<int>(pop.size());
#ifdef _OPENMP
    const int thread_count = static_cast<int>(scratchpads.size());
    #pragma omp parallel num_threads(thread_count)
#endif
    {
#ifdef _OPENMP
        const int tid = omp_get_thread_num();
#else
        const int tid = 0;
#endif
        auto& local_pad = scratchpads[static_cast<size_t>(tid)];

#ifdef _OPENMP
        #pragma omp for schedule(static)
#endif
        for (int i = 0; i < pop_size; ++i) {
            decoder_.decode_to_scratchpad(pop[static_cast<size_t>(i)], context, local_pad);
            evaluator_.evaluate(pop[static_cast<size_t>(i)], context, local_pad);
        }
    }
}

int GARunner::tournament_select(
    const std::vector<Individual>& pop,
    int tournament_size,
    std::mt19937& rng) const {

    if (pop.empty()) {
        return 0;
    }
    std::uniform_int_distribution<size_t> dist(0, pop.size() - 1);
    int best_idx = static_cast<int>(dist(rng));

    for (int i = 1; i < tournament_size; ++i) {
        const int cand_idx = static_cast<int>(dist(rng));
        if (is_better_individual(pop[static_cast<size_t>(cand_idx)],
                                 pop[static_cast<size_t>(best_idx)])) {
            best_idx = cand_idx;
        }
    }

    return best_idx;
}

void GARunner::order_crossover(
    const std::vector<int>& p1,
    const std::vector<int>& p2,
    std::vector<int>& child,
    std::mt19937& rng) const {

    const size_t n = p1.size();
    if (n <= 1) {
        child = p1;
        return;
    }

    std::uniform_int_distribution<size_t> dist(0, n - 1);
    size_t cut1 = dist(rng);
    size_t cut2 = dist(rng);
    if (cut1 > cut2) {
        std::swap(cut1, cut2);
    }
    if (cut1 == cut2) {
        if (cut2 + 1 < n) cut2++;
        else if (cut1 > 0) cut1--;
    }

    child.assign(n, -1);
    thread_local std::vector<uint8_t> in_child;
    in_child.assign(n, 0);

    for (size_t i = cut1; i <= cut2; ++i) {
        child[i] = p1[i];
        in_child[static_cast<size_t>(p1[i])] = 1;
    }

    size_t child_pos = (cut2 + 1) % n;
    size_t p2_pos = (cut2 + 1) % n;

    for (size_t count = 0; count < n; ++count) {
        const int val = p2[p2_pos];
        if (in_child[static_cast<size_t>(val)] == 0) {
            child[child_pos] = val;
            in_child[static_cast<size_t>(val)] = 1;
            child_pos = (child_pos + 1) % n;
        }
        p2_pos = (p2_pos + 1) % n;
    }
}

void GARunner::pmx_crossover(
    const std::vector<int>& p1,
    const std::vector<int>& p2,
    std::vector<int>& child,
    std::mt19937& rng) const {

    const size_t n = p1.size();
    if (n <= 1) {
        child = p1;
        return;
    }

    std::uniform_int_distribution<size_t> dist(0, n - 1);
    size_t cut1 = dist(rng);
    size_t cut2 = dist(rng);
    if (cut1 > cut2) {
        std::swap(cut1, cut2);
    }
    if (cut1 == cut2) {
        if (cut2 + 1 < n) cut2++;
        else if (cut1 > 0) cut1--;
    }

    child.assign(n, -1);
    thread_local std::vector<int> p2_pos;
    thread_local std::vector<uint8_t> in_cut;
    p2_pos.resize(n);
    in_cut.assign(n, 0);

    for (size_t i = 0; i < n; ++i) {
        p2_pos[static_cast<size_t>(p2[i])] = static_cast<int>(i);
    }

    for (size_t i = cut1; i <= cut2; ++i) {
        child[i] = p1[i];
        in_cut[static_cast<size_t>(p1[i])] = 1;
    }

    for (size_t i = cut1; i <= cut2; ++i) {
        const int val = p2[i];
        if (in_cut[static_cast<size_t>(val)] != 0) {
            continue;
        }
        int pos = static_cast<int>(i);
        size_t steps = 0;
        while (pos >= static_cast<int>(cut1) && pos <= static_cast<int>(cut2) && steps < n) {
            pos = p2_pos[static_cast<size_t>(p1[static_cast<size_t>(pos)])];
            ++steps;
        }
        if (pos >= 0 && static_cast<size_t>(pos) < n) {
            child[static_cast<size_t>(pos)] = val;
        }
    }

    for (size_t i = 0; i < n; ++i) {
        if (child[i] == -1) {
            child[i] = p2[i];
        }
    }
}

void GARunner::mutate_swap(std::vector<int>& perm, std::mt19937& rng) const {
    const size_t n = perm.size();
    if (n < 2) return;
    std::uniform_int_distribution<size_t> dist(0, n - 1);
    size_t i = dist(rng);
    size_t j = dist(rng);
    while (i == j) {
        j = dist(rng);
    }
    std::swap(perm[i], perm[j]);
}

void GARunner::mutate_rotate(
    std::vector<uint8_t>& is_rot,
    const InputContext& context,
    std::mt19937& rng) const {

    if (!context.chip.rotation_allowed || is_rot.empty()) {
        return;
    }
    std::uniform_int_distribution<size_t> dist(0, is_rot.size() - 1);
    const size_t k = dist(rng);
    if (context.blocks[k].rotation_allowed) {
        is_rot[k] = static_cast<uint8_t>(1 - is_rot[k]);
    }
}

int GARunner::compute_convergence_generation(
    const std::vector<double>& history,
    int total_generations) const {

    if (history.empty()) {
        return total_generations;
    }

    const int n_gen = static_cast<int>(history.size());
    const int window = std::min(15, std::max(5, static_cast<int>(0.15 * n_gen)));
    const double eps = 1e-4;

    for (int g = 0; g < n_gen; ++g) {
        const int end_window = std::min(g + window, n_gen - 1);
        bool stable = true;
        const double base_fit = history[static_cast<size_t>(g)];
        const double denom = std::max(1.0, std::abs(base_fit));

        for (int k = g; k <= end_window; ++k) {
            const double diff = std::abs(history[static_cast<size_t>(k)] - base_fit);
            if ((diff / denom) > eps) {
                stable = false;
                break;
            }
        }

        if (stable) {
            return g;
        }
    }

    return total_generations;
}

} // namespace core
