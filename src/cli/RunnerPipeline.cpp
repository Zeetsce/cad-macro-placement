#include "cli/RunnerPipeline.hpp"

#include "core/DagPlacementDecoder.hpp"
#include "core/StandardCostEvaluator.hpp"
#include "io/JsonIO.hpp"
#include "io/SvgExporter.hpp"
#include "verifier/PlacementVerifier.hpp"

#include <chrono>
#include <fstream>
#include <iomanip>
#include <iostream>

#ifdef _OPENMP
#include <omp.h>
#endif

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <psapi.h>
#include <shellapi.h>
#endif

namespace cli {

namespace {

double get_process_peak_memory_mb() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS pmc;
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
        return static_cast<double>(pmc.PeakWorkingSetSize) / (1024.0 * 1024.0);
    }
#endif
    return 0.0;
}

void dump_history_to_csv(const std::string& filepath, const std::vector<double>& history) {
    std::ofstream out(filepath);
    if (!out.is_open()) {
        throw core::CadException(core::ErrorCode::IO_EXPORT_FAILED, "export", "dump_history",
                                 "Failed to open history CSV file for writing: " + filepath);
    }
    out << "generation,best_fitness\n";
    out << std::setprecision(10);
    for (size_t i = 0; i < history.size(); ++i) {
        out << (i + 1) << "," << history[i] << "\n";
    }
}

} // namespace

bool open_file_in_os(const std::string& filepath) {
#ifdef _WIN32
    if (filepath.empty()) return false;
    int size = MultiByteToWideChar(CP_UTF8, 0, filepath.c_str(), static_cast<int>(filepath.size()), nullptr, 0);
    if (size <= 0) return false;
    std::wstring wpath(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, filepath.c_str(), static_cast<int>(filepath.size()), &wpath[0], size);
    HINSTANCE res = ShellExecuteW(nullptr, L"open", wpath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<INT_PTR>(res) > 32;
#else
    (void)filepath;
    return false;
#endif
}

PipelineSummary execute_pipeline(
    const AppOptions& opts,
    const core::GARunner::ProgressCallback& progress_cb,
    bool emit_console_logs) {

    const bool log_normal = emit_console_logs && (opts.verbosity != Verbosity::Quiet);
    const bool log_verbose = emit_console_logs && (opts.verbosity == Verbosity::Verbose);

#ifdef _OPENMP
    if (opts.threads > 0) {
        omp_set_num_threads(opts.threads);
    }
#endif

    if (log_normal) {
        std::cout << "===================================================================\n";
        std::cout << "   САПР ТОПОЛОГИЧЕСКОГО РАЗМЕЩЕНИЯ МАКРОБЛОКОВ СБИС (КОМАНДА 1)   \n";
        std::cout << "       Sequence Pair & Genetic Algorithm Engine (C++17/OpenMP)      \n";
        std::cout << "===================================================================\n\n";
        std::cout << "[1/5] Loading input design from: " << opts.input_file << " ...\n";
    }

    core::InputContext context = io::JsonIO::parse_input_file(opts.input_file);
    apply_overrides_and_validate(context, opts);

    PipelineSummary summary;
    summary.effective_chip = context.chip;
    summary.effective_ga = context.ga_config;
    summary.block_count = context.blocks.size();
    summary.net_count = context.nets.size();

    if (log_normal) {
        std::cout << "      Chip dimensions: " << context.chip.width << " x " << context.chip.height
                  << " (grid: " << context.chip.grid_size << ", rotation: "
                  << (context.chip.rotation_allowed ? "ENABLED" : "DISABLED") << ")\n";
        std::cout << "      Macroblocks count: " << context.blocks.size() << "\n";
        std::cout << "      Nets (hyperedges) count: " << context.nets.size() << "\n";
        std::cout << "      GA settings: pop_size=" << context.ga_config.population_size
                  << ", generations=" << context.ga_config.generations
                  << ", crossover=" << (context.ga_config.crossover == core::CrossoverType::ORDER_CROSSOVER ? "OX" : "PMX")
                  << ", seed=" << opts.seed << "\n\n";
        std::cout << "[2/5] Initializing zero-allocation core engine...\n";
    }

    core::DagPlacementDecoder decoder;
    core::StandardCostEvaluator evaluator;
    core::GARunner runner(decoder, evaluator);

    if (log_normal) {
        std::cout << "[3/5] Running evolutionary placement optimization...\n";
    }

    core::GARunner::ProgressCallback effective_cb = progress_cb;
    if (!effective_cb && log_verbose) {
        effective_cb = [](int gen, int total_gen, double best_cost, double best_hpwl) {
            const int step = std::max(1, total_gen / 10);
            if (gen == 1 || gen == total_gen || (gen % step) == 0) {
                std::cout << "      [gen " << gen << "/" << total_gen
                          << "] best_cost=" << std::fixed << std::setprecision(4) << best_cost
                          << ", hpwl=" << std::setprecision(2) << best_hpwl << "\n";
            }
        };
    }

    auto start_time = std::chrono::high_resolution_clock::now();
    summary.result = runner.run_with_progress(context, opts.seed, effective_cb);
    auto end_time = std::chrono::high_resolution_clock::now();

    const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(end_time - start_time).count();
    summary.result.stats.elapsed_time_ms = elapsed_ms;

    const double peak_mem = get_process_peak_memory_mb();
    if (peak_mem > 0.0) {
        summary.result.stats.peak_memory_mb = peak_mem;
    }

    if (log_normal) {
        std::cout << "      Optimization finished in " << elapsed_ms << " ms.\n\n";
        std::cout << "[4/5] Running independent geometry and connectivity audit...\n";
    }

    verifier::PlacementVerifier verifier;
    auto report = verifier.verify(context, summary.result.blocks, summary.result.metrics.total_hpwl);
    summary.result.verification = report;

    if (!report.is_valid) {
        if (emit_console_logs && !opts.json_errors) {
            std::cerr << "      [VERIFIER VERDICT] >>> TOPOLOGY VIOLATIONS DETECTED <<<\n";
            std::cerr << report.to_string() << "\n";
        }
        throw core::CadException(core::ErrorCode::VERIFIER_TOPOLOGY_INVALID, "verifier", "placement",
                                 "Placement failed independent verification. Aborting export.");
    }

    if (log_normal) {
        std::cout << "      [VERIFIER VERDICT] >>> VALID TOPOLOGY (100% CORRECT) <<<\n";
        std::cout << "      No overlaps, no boundary escapes, strict grid alignment confirmed.\n";
        std::cout << "      HPWL recalculated audit matches claimed metric exactly.\n\n";
        std::cout << "[5/5] Exporting placement results...\n";
    }

    io::JsonIO::write_output_file(opts.output_file, summary.result, context);
    if (log_normal) {
        std::cout << "      Output JSON saved to: " << opts.output_file << "\n";
    }

    if (!opts.no_svg && !opts.svg_file.empty()) {
        try {
            io::SvgExporter::export_to_svg(opts.svg_file, summary.result, context);
            summary.svg_written = true;
            if (log_normal) {
                std::cout << "      Vector SVG topology saved to: " << opts.svg_file << "\n";
            }
            if (opts.open_svg) {
                open_file_in_os(opts.svg_file);
            }
        } catch (const std::exception& e) {
            summary.svg_warning = e.what();
            if (emit_console_logs && !opts.json_errors) {
                std::cerr << "[WARNING] Failed to generate SVG: " << e.what() << std::endl;
            }
        }
    }

    if (!opts.dump_history_csv.empty()) {
        dump_history_to_csv(opts.dump_history_csv, summary.result.fitness_history);
        summary.history_written = true;
        if (log_normal) {
            std::cout << "      Fitness history CSV saved to: " << opts.dump_history_csv << "\n";
        }
    }

    if (log_normal) {
        std::cout << "\n===================================================================\n";
        std::cout << "                      ИТОГОВЫЙ ОТЧЕТ РАЗМЕЩЕНИЯ                    \n";
        std::cout << "===================================================================\n";
        std::cout << std::fixed << std::setprecision(2);
        std::cout << "  Суммарная длина связей (HPWL):       " << summary.result.metrics.total_hpwl << "\n";
        std::cout << "  Площадь размещения (Area):           " << summary.result.metrics.total_area << " (W="
                  << summary.result.metrics.actual_width << ", H=" << summary.result.metrics.actual_height << ")\n";
        std::cout << "  Коэффициент заполнения (Density):    " << (summary.result.metrics.chip_utilization * 100.0) << " %\n";
        std::cout << "  Финальное значение целевой функции:  " << summary.result.metrics.final_cost << "\n";
        std::cout << "  Время вычислений (Runtime):          " << summary.result.stats.elapsed_time_ms << " ms\n";
        std::cout << "  Пиковая память (RAM):                " << summary.result.stats.peak_memory_mb << " MB\n";
        std::cout << "  Поколение сходимости:                " << summary.result.stats.convergence_generation
                  << " из " << summary.result.stats.total_generations << "\n";
        std::cout << "  Статус верификатора:                 УСПЕШНО (VALID)\n";
        std::cout << "===================================================================\n";
    }

    return summary;
}

} // namespace cli
