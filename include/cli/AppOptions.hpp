#pragma once

#include "core/ErrorContract.hpp"
#include "core/FileData.hpp"
#include "core/InputContext.hpp"

#include <cstdint>
#include <iosfwd>
#include <optional>
#include <string>
#include <vector>

namespace cli {

enum class Verbosity {
    Quiet,
    Normal,
    Verbose
};

enum class OptionCategory {
    IO,
    GA,
    Objective,
    Chip,
    Debug
};

enum class OptionValueType {
    String,
    Int,
    Double,
    Bool,
    Enum
};

// Описание параметра командной строки и TUI
struct OptionDescriptor {
    const char* flag;
    const char* short_flag;
    const char* value_hint;
    const char* label;
    const char* description;
    OptionCategory category;
    OptionValueType value_type;
};

// Настройки запуска (CLI / TUI / переопределения параметров JSON)
struct AppOptions {
    std::string input_file = "data/sample_team1.json";
    std::string output_file = "output.json";
    std::string svg_file = "placement.svg";
    bool no_svg = false;
    uint32_t seed = 42;
    bool json_errors = false;

    // Переопределения GAConfig (nullopt — брать из входного JSON)
    std::optional<int> population_size;
    std::optional<int> generations;
    std::optional<int> tournament_size;
    std::optional<int> elit_count;
    std::optional<double> crossover_prob;
    std::optional<double> mutation_prob;
    std::optional<double> hpwl_weight;
    std::optional<double> area_weight;
    std::optional<core::SelectionMethod> selection;
    std::optional<core::CrossoverType> crossover;

    std::optional<bool> rotation_allowed;

    int threads = 0; // 0 = значение OpenMP по умолчанию
    Verbosity verbosity = Verbosity::Normal;
    std::string dump_history_csv;
    bool open_svg = false;
    bool show_help = false;
};

const std::vector<OptionDescriptor>& get_option_descriptors();
bool parse_seed(const std::string& text, uint32_t& seed);
void print_usage(std::ostream& os, const char* prog_name);
bool parse_cli(int argc, char* argv[], AppOptions& out, core::CadError& err);
void apply_overrides_and_validate(core::InputContext& ctx, const AppOptions& opts);
std::string format_equivalent_cli(const AppOptions& opts, const std::string& prog_name = "ga_sp_topology");

} // namespace cli
