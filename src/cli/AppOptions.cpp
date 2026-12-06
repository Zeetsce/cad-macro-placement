#include "cli/AppOptions.hpp"

#include <cmath>
#include <iomanip>
#include <limits>
#include <ostream>
#include <sstream>

namespace cli {

bool parse_seed(const std::string& s, uint32_t& out) {
    const auto start = s.find_first_not_of(" \t\r\n\f\v");
    if (start == std::string::npos || s[start] == '-') return false;
    try {
        size_t pos = 0;
        const auto val = std::stoull(s, &pos, 10);
        if (pos != s.size() || val > std::numeric_limits<uint32_t>::max()) return false;
        out = static_cast<uint32_t>(val);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

namespace {

bool parse_int_strict(const std::string& s, int& out) {
    if (s.empty()) return false;
    try {
        size_t pos = 0;
        const long long val = std::stoll(s, &pos, 10);
        if (pos != s.size() || val < std::numeric_limits<int>::min() || val > std::numeric_limits<int>::max()) {
            return false;
        }
        out = static_cast<int>(val);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool parse_double_strict(const std::string& s, double& out) {
    if (s.empty()) return false;
    try {
        size_t pos = 0;
        const double val = std::stod(s, &pos);
        if (pos != s.size() || !std::isfinite(val)) return false;
        out = val;
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool parse_bool_strict(const std::string& s, bool& out) {
    if (s == "true" || s == "1" || s == "yes" || s == "on") {
        out = true;
        return true;
    }
    if (s == "false" || s == "0" || s == "no" || s == "off") {
        out = false;
        return true;
    }
    return false;
}

std::string quote_arg_if_needed(const std::string& arg) {
    if (arg.empty() || arg.find_first_of(" \t\"") != std::string::npos) {
        return "\"" + arg + "\"";
    }
    return arg;
}

const char* category_title(OptionCategory cat) {
    switch (cat) {
        case OptionCategory::IO:        return "Input / Output";
        case OptionCategory::GA:        return "Genetic Algorithm Overrides";
        case OptionCategory::Objective: return "Objective Weights Overrides";
        case OptionCategory::Chip:      return "Chip Constraints Overrides";
        case OptionCategory::Debug:     return "Debug & Performance";
    }
    return "Other";
}

} // namespace

const std::vector<OptionDescriptor>& get_option_descriptors() {
    static const std::vector<OptionDescriptor> kDescriptors = {
        {"--input", "-i", "<path>", "Input design", "Path to input JSON design (default: data/sample_team1.json)", OptionCategory::IO, OptionValueType::String},
        {"--output", "-o", "<path>", "Output JSON", "Path to output JSON result (default: output.json)", OptionCategory::IO, OptionValueType::String},
        {"--svg", nullptr, "<path>", "Output SVG", "Path to output SVG visualization (default: placement.svg)", OptionCategory::IO, OptionValueType::String},
        {"--no-svg", nullptr, nullptr, "Disable SVG", "Disable SVG export", OptionCategory::IO, OptionValueType::Bool},
        {"--seed", "-s", "<int>", "Random seed", "Random seed for GA reproducibility (default: 42)", OptionCategory::IO, OptionValueType::Int},
        {"--error-format", nullptr, "<mode>", "Error format", "Error output format: text (default) or json", OptionCategory::IO, OptionValueType::Enum},

        {"--pop-size", "-p", "<int>", "Population size", "Override GA population size (>= 4)", OptionCategory::GA, OptionValueType::Int},
        {"--generations", "-g", "<int>", "Generations", "Override GA generations count (>= 1)", OptionCategory::GA, OptionValueType::Int},
        {"--tournament", nullptr, "<int>", "Tournament size", "Override tournament selection size [2, pop_size]", OptionCategory::GA, OptionValueType::Int},
        {"--elit", nullptr, "<int>", "Elit count", "Override elite individuals count [0, pop_size - 1]", OptionCategory::GA, OptionValueType::Int},
        {"--crossover-prob", nullptr, "<float>", "Crossover prob", "Override crossover probability [0.0, 1.0]", OptionCategory::GA, OptionValueType::Double},
        {"--mutation-prob", nullptr, "<float>", "Mutation prob", "Override mutation probability [0.0, 1.0]", OptionCategory::GA, OptionValueType::Double},
        {"--selection", nullptr, "<mode>", "Selection method", "Override selection: tournament | roulette", OptionCategory::GA, OptionValueType::Enum},
        {"--crossover", nullptr, "<mode>", "Crossover type", "Override crossover: ox | pmx", OptionCategory::GA, OptionValueType::Enum},

        {"--hpwl-weight", nullptr, "<float>", "HPWL weight", "Override HPWL weight in objective (>= 0.0)", OptionCategory::Objective, OptionValueType::Double},
        {"--area-weight", nullptr, "<float>", "Area weight", "Override area weight in objective (>= 0.0)", OptionCategory::Objective, OptionValueType::Double},

        {"--rotation", nullptr, "<bool>", "Rotation allowed", "Override global chip rotation_allowed (true|false)", OptionCategory::Chip, OptionValueType::Bool},

        {"--threads", "-t", "<int>", "OpenMP threads", "Number of OpenMP threads (0 = auto)", OptionCategory::Debug, OptionValueType::Int},
        {"--quiet", "-q", nullptr, "Quiet mode", "Minimal output (errors and summary only)", OptionCategory::Debug, OptionValueType::Bool},
        {"--verbose", "-v", nullptr, "Verbose mode", "Print per-generation convergence progress", OptionCategory::Debug, OptionValueType::Bool},
        {"--dump-history", nullptr, "<csv>", "Dump history CSV", "Write generation best-fitness curve to CSV file", OptionCategory::Debug, OptionValueType::String},
        {"--open-svg", nullptr, nullptr, "Open SVG", "Open generated SVG in default browser (Windows)", OptionCategory::Debug, OptionValueType::Bool},
        {"--help", "-h", nullptr, "Help", "Print this help message", OptionCategory::Debug, OptionValueType::Bool},
    };
    return kDescriptors;
}

void print_usage(std::ostream& os, const char* prog_name) {
    os << "Usage: " << (prog_name ? prog_name : "ga_sp_topology") << " [options]\n"
       << "Run with no arguments in an interactive terminal to open the TUI.\n";

    const auto& descs = get_option_descriptors();
    const OptionCategory categories[] = {
        OptionCategory::IO,
        OptionCategory::GA,
        OptionCategory::Objective,
        OptionCategory::Chip,
        OptionCategory::Debug
    };

    for (OptionCategory cat : categories) {
        os << "\n" << category_title(cat) << ":\n";
        for (const auto& d : descs) {
            if (d.category != cat) continue;
            std::ostringstream left;
            left << "  " << d.flag;
            if (d.short_flag) {
                left << ", " << d.short_flag;
            }
            if (d.value_hint) {
                left << " " << d.value_hint;
            }
            os << std::left << std::setw(30) << left.str() << d.description << "\n";
        }
    }
}

bool parse_cli(int argc, char* argv[], AppOptions& out, core::CadError& err) {
    // Предварительный поиск --error-format для корректного формата ошибок самого парсера
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--error-format" && i + 1 < argc) {
            const std::string mode = argv[i + 1];
            if (mode == "json") {
                out.json_errors = true;
            } else if (mode != "text") {
                err = {core::ErrorCode::CLI_INVALID_ARGS, "cli", "--error-format",
                       "Invalid --error-format value (expected 'text' or 'json'): " + mode};
                return false;
            }
        }
    }

    auto require_value = [&](int& i, const std::string& flag, std::string& val) -> bool {
        if (i + 1 >= argc) {
            err = {core::ErrorCode::CLI_INVALID_ARGS, "cli", flag, "Missing value for " + flag};
            return false;
        }
        val = argv[++i];
        return true;
    };

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        std::string val;

        if (arg == "--help" || arg == "-h") {
            out.show_help = true;
            return true;
        } else if (arg == "--input" || arg == "-i") {
            if (!require_value(i, arg, out.input_file)) return false;
        } else if (arg == "--output" || arg == "-o") {
            if (!require_value(i, arg, out.output_file)) return false;
        } else if (arg == "--svg") {
            if (!require_value(i, arg, out.svg_file)) return false;
            out.no_svg = out.svg_file.empty();
        } else if (arg == "--no-svg") {
            out.no_svg = true;
        } else if (arg == "--open-svg") {
            out.open_svg = true;
        } else if (arg == "--quiet" || arg == "-q") {
            out.verbosity = Verbosity::Quiet;
        } else if (arg == "--verbose" || arg == "-v") {
            out.verbosity = Verbosity::Verbose;
        } else if (arg == "--dump-history") {
            if (!require_value(i, arg, out.dump_history_csv)) return false;
        } else if (arg == "--error-format") {
            if (!require_value(i, arg, val)) return false;
            if (val == "json") out.json_errors = true;
            else if (val == "text") out.json_errors = false;
            else {
                err = {core::ErrorCode::CLI_INVALID_ARGS, "cli", arg, "Expected 'text' or 'json'"};
                return false;
            }
        } else if (arg == "--seed" || arg == "-s") {
            if (!require_value(i, arg, val)) return false;
            if (!parse_seed(val, out.seed)) {
                err = {core::ErrorCode::CLI_INVALID_ARGS, "cli", arg, "Invalid --seed value: " + val};
                return false;
            }
        } else if (arg == "--pop-size" || arg == "-p") {
            if (!require_value(i, arg, val)) return false;
            int v = 0;
            if (!parse_int_strict(val, v)) {
                err = {core::ErrorCode::CLI_INVALID_ARGS, "cli", arg, "Invalid integer for --pop-size: " + val};
                return false;
            }
            out.population_size = v;
        } else if (arg == "--generations" || arg == "-g") {
            if (!require_value(i, arg, val)) return false;
            int v = 0;
            if (!parse_int_strict(val, v)) {
                err = {core::ErrorCode::CLI_INVALID_ARGS, "cli", arg, "Invalid integer for --generations: " + val};
                return false;
            }
            out.generations = v;
        } else if (arg == "--tournament") {
            if (!require_value(i, arg, val)) return false;
            int v = 0;
            if (!parse_int_strict(val, v)) {
                err = {core::ErrorCode::CLI_INVALID_ARGS, "cli", arg, "Invalid integer for --tournament: " + val};
                return false;
            }
            out.tournament_size = v;
        } else if (arg == "--elit") {
            if (!require_value(i, arg, val)) return false;
            int v = 0;
            if (!parse_int_strict(val, v)) {
                err = {core::ErrorCode::CLI_INVALID_ARGS, "cli", arg, "Invalid integer for --elit: " + val};
                return false;
            }
            out.elit_count = v;
        } else if (arg == "--crossover-prob") {
            if (!require_value(i, arg, val)) return false;
            double v = 0.0;
            if (!parse_double_strict(val, v)) {
                err = {core::ErrorCode::CLI_INVALID_ARGS, "cli", arg, "Invalid float for --crossover-prob: " + val};
                return false;
            }
            out.crossover_prob = v;
        } else if (arg == "--mutation-prob") {
            if (!require_value(i, arg, val)) return false;
            double v = 0.0;
            if (!parse_double_strict(val, v)) {
                err = {core::ErrorCode::CLI_INVALID_ARGS, "cli", arg, "Invalid float for --mutation-prob: " + val};
                return false;
            }
            out.mutation_prob = v;
        } else if (arg == "--hpwl-weight") {
            if (!require_value(i, arg, val)) return false;
            double v = 0.0;
            if (!parse_double_strict(val, v)) {
                err = {core::ErrorCode::CLI_INVALID_ARGS, "cli", arg, "Invalid float for --hpwl-weight: " + val};
                return false;
            }
            out.hpwl_weight = v;
        } else if (arg == "--area-weight") {
            if (!require_value(i, arg, val)) return false;
            double v = 0.0;
            if (!parse_double_strict(val, v)) {
                err = {core::ErrorCode::CLI_INVALID_ARGS, "cli", arg, "Invalid float for --area-weight: " + val};
                return false;
            }
            out.area_weight = v;
        } else if (arg == "--selection") {
            if (!require_value(i, arg, val)) return false;
            if (val == "tournament") out.selection = core::SelectionMethod::TOURNAMENT;
            else if (val == "roulette") out.selection = core::SelectionMethod::ROULETTE;
            else {
                err = {core::ErrorCode::CLI_INVALID_ARGS, "cli", arg, "Expected 'tournament' or 'roulette'"};
                return false;
            }
        } else if (arg == "--crossover") {
            if (!require_value(i, arg, val)) return false;
            if (val == "ox" || val == "order_crossover") out.crossover = core::CrossoverType::ORDER_CROSSOVER;
            else if (val == "pmx" || val == "partially_mapped_crossover") out.crossover = core::CrossoverType::PARTIALLY_MAPPED_CROSSOVER;
            else {
                err = {core::ErrorCode::CLI_INVALID_ARGS, "cli", arg, "Expected 'ox' or 'pmx'"};
                return false;
            }
        } else if (arg == "--rotation") {
            if (!require_value(i, arg, val)) return false;
            bool b = false;
            if (!parse_bool_strict(val, b)) {
                err = {core::ErrorCode::CLI_INVALID_ARGS, "cli", arg, "Expected boolean (true|false) for --rotation"};
                return false;
            }
            out.rotation_allowed = b;
        } else if (arg == "--threads" || arg == "-t") {
            if (!require_value(i, arg, val)) return false;
            int v = 0;
            if (!parse_int_strict(val, v) || v < 0) {
                err = {core::ErrorCode::CLI_INVALID_ARGS, "cli", arg, "Invalid non-negative integer for --threads: " + val};
                return false;
            }
            out.threads = v;
        } else {
            err = {core::ErrorCode::CLI_INVALID_ARGS, "cli", arg, "Unknown option: " + arg};
            return false;
        }
    }

    return true;
}

void apply_overrides_and_validate(core::InputContext& ctx, const AppOptions& opts) {
    core::GAConfig ga = ctx.ga_config;
    core::ChipSpec chip = ctx.chip;

    if (opts.population_size) ga.population_size = *opts.population_size;
    if (opts.generations)     ga.generations = *opts.generations;
    if (opts.tournament_size) ga.tournament_size = *opts.tournament_size;
    if (opts.elit_count)      ga.elit_count = *opts.elit_count;
    if (opts.crossover_prob)  ga.crossover_prob = *opts.crossover_prob;
    if (opts.mutation_prob)   ga.mutation_prob = *opts.mutation_prob;
    if (opts.hpwl_weight)     ga.hpwl_weight = *opts.hpwl_weight;
    if (opts.area_weight)     ga.area_weight = *opts.area_weight;
    if (opts.selection)       ga.selection = *opts.selection;
    if (opts.crossover)       ga.crossover = *opts.crossover;
    if (opts.rotation_allowed) {
        chip.rotation_allowed = *opts.rotation_allowed;
    }

    if (ga.population_size < 4) {
        throw core::CadException(core::ErrorCode::VALIDATION_INVALID_GA_CONFIG, "validation",
                                 "ga_params.population_size", "population_size must be >= 4");
    }
    if (ga.generations < 1) {
        throw core::CadException(core::ErrorCode::VALIDATION_INVALID_GA_CONFIG, "validation",
                                 "ga_params.generations", "generations must be >= 1");
    }
    if (ga.tournament_size < 2 || ga.tournament_size > ga.population_size) {
        throw core::CadException(core::ErrorCode::VALIDATION_INVALID_GA_CONFIG, "validation",
                                 "ga_params.tournament_size", "tournament_size must be in [2, population_size]");
    }
    if (ga.elit_count < 0 || ga.elit_count >= ga.population_size) {
        throw core::CadException(core::ErrorCode::VALIDATION_INVALID_GA_CONFIG, "validation",
                                 "ga_params.elit_count", "elit_count must be in [0, population_size - 1]");
    }
    if (!std::isfinite(ga.crossover_prob) || ga.crossover_prob < 0.0 || ga.crossover_prob > 1.0) {
        throw core::CadException(core::ErrorCode::VALIDATION_INVALID_GA_CONFIG, "validation",
                                 "ga_params.crossover_prob", "crossover_prob must be in [0.0, 1.0]");
    }
    if (!std::isfinite(ga.mutation_prob) || ga.mutation_prob < 0.0 || ga.mutation_prob > 1.0) {
        throw core::CadException(core::ErrorCode::VALIDATION_INVALID_GA_CONFIG, "validation",
                                 "ga_params.mutation_prob", "mutation_prob must be in [0.0, 1.0]");
    }
    if (!std::isfinite(ga.hpwl_weight) || ga.hpwl_weight < 0.0 ||
        !std::isfinite(ga.area_weight) || ga.area_weight < 0.0 ||
        (ga.hpwl_weight + ga.area_weight) <= 0.0) {
        throw core::CadException(core::ErrorCode::VALIDATION_INVALID_GA_CONFIG, "validation",
                                 "ga_params.fitness_weights", "hpwl_weight and area_weight must be >= 0 with positive sum");
    }

    // При переопределении rotation_allowed заново проверяем помещаемость блоков в кристалл
    if (opts.rotation_allowed.has_value()) {
        for (size_t i = 0; i < ctx.blocks.size(); ++i) {
            const auto& b = ctx.blocks[i];
            const bool fits_normal = (b.width <= chip.width && b.height <= chip.height);
            const bool can_rotate = chip.rotation_allowed && b.rotation_allowed;
            const bool fits_rot = can_rotate && (b.height <= chip.width && b.width <= chip.height);
            if (!fits_normal && !fits_rot) {
                const std::string name = (i < ctx.index_to_block_name.size())
                    ? ctx.index_to_block_name[i]
                    : std::to_string(b.id);
                throw core::CadException(core::ErrorCode::VALIDATION_INFEASIBLE_DESIGN, "validation",
                                         "blocks." + name,
                                         "Block '" + name + "' does not fit inside chip dimensions with current rotation_allowed");
            }
        }
    }

    // Commit validated overrides (strong exception safety)
    ctx.ga_config = ga;
    ctx.chip = chip;
}

std::string format_equivalent_cli(const AppOptions& opts, const std::string& prog_name) {
    std::ostringstream oss;
    oss << quote_arg_if_needed(prog_name);
    oss << " --input " << quote_arg_if_needed(opts.input_file);
    oss << " --output " << quote_arg_if_needed(opts.output_file);
    if (opts.no_svg) {
        oss << " --no-svg";
    } else if (!opts.svg_file.empty()) {
        oss << " --svg " << quote_arg_if_needed(opts.svg_file);
    }
    oss << " --seed " << opts.seed;

    if (opts.population_size) oss << " --pop-size " << *opts.population_size;
    if (opts.generations)     oss << " --generations " << *opts.generations;
    if (opts.tournament_size) oss << " --tournament " << *opts.tournament_size;
    if (opts.elit_count)      oss << " --elit " << *opts.elit_count;
    if (opts.crossover_prob)  oss << " --crossover-prob " << *opts.crossover_prob;
    if (opts.mutation_prob)   oss << " --mutation-prob " << *opts.mutation_prob;
    if (opts.hpwl_weight)     oss << " --hpwl-weight " << *opts.hpwl_weight;
    if (opts.area_weight)     oss << " --area-weight " << *opts.area_weight;
    if (opts.selection) {
        oss << " --selection " << (*opts.selection == core::SelectionMethod::ROULETTE ? "roulette" : "tournament");
    }
    if (opts.crossover) {
        oss << " --crossover " << (*opts.crossover == core::CrossoverType::PARTIALLY_MAPPED_CROSSOVER ? "pmx" : "ox");
    }
    if (opts.rotation_allowed) {
        oss << " --rotation " << (*opts.rotation_allowed ? "true" : "false");
    }
    if (opts.threads > 0) {
        oss << " --threads " << opts.threads;
    }
    if (opts.verbosity == Verbosity::Quiet) oss << " --quiet";
    else if (opts.verbosity == Verbosity::Verbose) oss << " --verbose";
    if (!opts.dump_history_csv.empty()) {
        oss << " --dump-history " << quote_arg_if_needed(opts.dump_history_csv);
    }
    if (opts.open_svg) {
        oss << " --open-svg";
    }
    if (opts.json_errors) {
        oss << " --error-format json";
    }
    return oss.str();
}

} // namespace cli
