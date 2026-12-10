#include "io/JsonIO.hpp"
#include "core/ErrorContract.hpp"

#include <array>
#include <cmath>
#include <fstream>
#include <limits>
#include <optional>

#include "nlohmann/json.hpp"

namespace io {

namespace {

using core::ErrorCode;
using Errors = std::vector<core::CadError>;
using Json = nlohmann::json;

constexpr size_t kMaxJsonDepth = 256;
constexpr double kMaxDimensionValue = 1e100;
constexpr double kMinGridSize = 1e-7;
constexpr double kGeometryEps = 1e-7;

void validate_json_limits(const std::string& json_str) {
    size_t depth = 0;
    bool in_string = false;
    bool escaped = false;

    for (char ch : json_str) {
        if (in_string) {
            if (escaped) {
                escaped = false;
            } else if (ch == '\\') {
                escaped = true;
            } else if (ch == '"') {
                in_string = false;
            }
            continue;
        }

        if (ch == '"') {
            in_string = true;
        } else if (ch == '{' || ch == '[') {
            ++depth;
            if (depth > kMaxJsonDepth) {
                throw core::CadException(ErrorCode::JSON_DEPTH_EXCEEDED, "schema", "input",
                    "JSON nesting depth exceeds maximum allowed limit (256)");
            }
        } else if ((ch == '}' || ch == ']') && depth > 0) {
            --depth;
        }
    }
}

std::optional<std::string> read_id(const Json& value, const std::string& field, Errors& errors) {
    if (value.is_string()) {
        return value.get<std::string>();
    }
    if (value.is_number_unsigned()) {
        return std::to_string(value.get<uint64_t>());
    }
    if (value.is_number_integer()) {
        return std::to_string(value.get<int64_t>());
    }
    errors.push_back({ErrorCode::SCHEMA_TYPE_MISMATCH, "schema", field,
        "Identifier must be a string or integer"});
    return std::nullopt;
}

std::optional<double> read_number(const Json& object, const char* key, const std::string& field,
    Errors& errors, ErrorCode code, double min, double max, const char* range_message) {
    const auto value = object.find(key);
    if (value == object.end()) {
        errors.push_back({ErrorCode::SCHEMA_MISSING_FIELD, "schema", field, "Missing required field"});
        return std::nullopt;
    }
    if (!value->is_number()) {
        errors.push_back({ErrorCode::SCHEMA_TYPE_MISMATCH, "schema", field, "Field must be a number"});
        return std::nullopt;
    }
    const double number = value->get<double>();
    if (!std::isfinite(number) || number < min || number > max) {
        errors.push_back({code, "validation", field, range_message});
        return std::nullopt;
    }
    return number;
}

std::optional<int> read_ga_integer(const Json& ga, const char* key, int default_value,
    int min, const char* range_message, Errors& errors) {
    const auto value = ga.find(key);
    if (value == ga.end()) {
        return default_value;
    }
    const std::string field = std::string("ga_params.") + key;
    if (!value->is_number_integer()) {
        errors.push_back({ErrorCode::SCHEMA_TYPE_MISMATCH, "schema", field, "Field must be an integer"});
        return std::nullopt;
    }
    if ((value->is_number_unsigned() && value->get<uint64_t>() > std::numeric_limits<int>::max()) ||
        value->get<int64_t>() > std::numeric_limits<int>::max() ||
        value->get<int64_t>() < std::numeric_limits<int>::min()) {
        errors.push_back({ErrorCode::VALIDATION_INVALID_GA_CONFIG, "validation", field,
            "Integer out of 32-bit range"});
        return std::nullopt;
    }
    const int number = value->get<int>();
    if (number < min) {
        errors.push_back({ErrorCode::VALIDATION_INVALID_GA_CONFIG, "validation", field, range_message});
        return std::nullopt;
    }
    return number;
}

std::optional<bool> read_rotation(const Json& object, const std::string& field,
    std::optional<bool> default_value, Errors& errors) {
    const auto value = object.find("rotation_allowed");
    if (value == object.end()) {
        return default_value;
    }
    if (!value->is_boolean()) {
        errors.push_back({ErrorCode::SCHEMA_TYPE_MISMATCH, "schema", field, "Field must be a boolean"});
        return std::nullopt;
    }
    return value->get<bool>();
}

std::optional<bool> parse_design(const Json& root, core::ChipSpec& chip, Errors& errors) {
    if (!root.contains("design") || !root["design"].is_object()) {
        errors.push_back({ErrorCode::SCHEMA_MISSING_FIELD, "schema", "design",
            "Missing or invalid 'design' object in input JSON"});
        return std::nullopt;
    }
    const auto& design = root["design"];
    const double positive_min = std::numeric_limits<double>::denorm_min();
    chip.width = read_number(design, "chip_width", "design.chip_width", errors,
        ErrorCode::VALIDATION_INVALID_CHIP, positive_min, kMaxDimensionValue,
        "Chip width must be in (0, 1e100]").value_or(0.0);
    chip.height = read_number(design, "chip_height", "design.chip_height", errors,
        ErrorCode::VALIDATION_INVALID_CHIP, positive_min, kMaxDimensionValue,
        "Chip height must be in (0, 1e100]").value_or(0.0);
    if (design.contains("grid_size")) {
        chip.grid_size = read_number(design, "grid_size", "design.grid_size", errors,
            ErrorCode::VALIDATION_INVALID_CHIP, kMinGridSize, kMaxDimensionValue,
            "Grid size must be in [1e-7, 1e100]").value_or(chip.grid_size);
    }
    const auto rotation = read_rotation(design, "design.rotation_allowed", chip.rotation_allowed, errors);
    chip.rotation_allowed = rotation.value_or(false);
    return rotation;
}

bool parse_blocks(const Json& root, core::InputContext& context, std::optional<bool> chip_rotation,
    Errors& errors) {
    if (!root.contains("blocks") || !root["blocks"].is_array() || root["blocks"].empty()) {
        errors.push_back({ErrorCode::SCHEMA_MISSING_FIELD, "schema", "blocks",
            "Missing, invalid, or empty 'blocks' array in input JSON"});
        return false;
    }

    const auto& blocks = root["blocks"];
    const auto& chip = context.chip;
    const bool chip_dimensions_valid = chip.width > 0.0 && chip.height > 0.0;
    const double positive_min = std::numeric_limits<double>::denorm_min();
    double total_area = 0.0;
    for (size_t i = 0; i < blocks.size(); ++i) {
        const auto& entry = blocks[i];
        const std::string field = "blocks[" + std::to_string(i) + "]";
        if (!entry.is_object()) {
            errors.push_back({ErrorCode::SCHEMA_TYPE_MISMATCH, "schema", field,
                "Block entry must be a JSON object"});
            continue;
        }

        core::BlockData block;
        block.id = static_cast<int>(i);
        const auto id = entry.find("id");
        std::optional<std::string> name;
        if (id == entry.end()) {
            errors.push_back({ErrorCode::SCHEMA_MISSING_FIELD, "schema", field + ".id",
                "Block definition missing 'id'"});
        } else {
            name = read_id(*id, field + ".id", errors);
        }
        if (name && name->empty()) {
            errors.push_back({ErrorCode::VALIDATION_INVALID_BLOCK, "validation", field + ".id",
                "Block id must not be empty"});
        } else if (name && !context.block_name_to_index.emplace(*name, block.id).second) {
            errors.push_back({ErrorCode::VALIDATION_INVALID_BLOCK, "validation", field + ".id",
                "Duplicate block id in input JSON: " + *name});
        }

        const auto width = read_number(entry, "width", field + ".width", errors,
            ErrorCode::VALIDATION_INVALID_BLOCK, positive_min, kMaxDimensionValue,
            "Block width must be in (0, 1e100]");
        const auto height = read_number(entry, "height", field + ".height", errors,
            ErrorCode::VALIDATION_INVALID_BLOCK, positive_min, kMaxDimensionValue,
            "Block height must be in (0, 1e100]");
        const auto rotation = read_rotation(entry, field + ".rotation_allowed", chip_rotation, errors);
        block.rotation_allowed = rotation.value_or(false);
        if (entry.contains("weight")) {
            block.weight = read_number(entry, "weight", field + ".weight", errors,
                ErrorCode::VALIDATION_INVALID_BLOCK, positive_min, kMaxDimensionValue,
                "Block weight must be in (0, 1e100]").value_or(block.weight);
        }

        if (width && height) {
            block.width = *width;
            block.height = *height;
            total_area += *width * *height;
            // При неизвестном флаге проверяем, помещается ли блок хотя бы при повороте.
            const bool may_rotate = chip_rotation.value_or(true) && rotation.value_or(true);
            const bool fits_normal = *width <= chip.width + kGeometryEps && *height <= chip.height + kGeometryEps;
            const bool fits_rotated = may_rotate && *height <= chip.width + kGeometryEps &&
                *width <= chip.height + kGeometryEps;
            if (chip_dimensions_valid && !fits_normal && !fits_rotated) {
                errors.push_back({ErrorCode::VALIDATION_INFEASIBLE_DESIGN, "validation", field,
                    "Block exceeds chip dimensions even with allowed rotation"});
            }
        }
        context.blocks.push_back(block);
        context.index_to_block_name.push_back(name.value_or(""));
    }
    if (chip_dimensions_valid && total_area > chip.width * chip.height + kGeometryEps) {
        errors.push_back({ErrorCode::VALIDATION_INFEASIBLE_DESIGN, "validation", "blocks",
            "Total area of all blocks exceeds chip area"});
    }
    return true;
}

void parse_nets(const Json& root, core::InputContext& context, bool blocks_available, Errors& errors) {
    if (!root.contains("nets")) {
        return;
    }
    const auto& nets = root["nets"];
    if (!nets.is_array()) {
        errors.push_back({ErrorCode::SCHEMA_TYPE_MISMATCH, "schema", "nets", "'nets' section must be an array"});
        return;
    }

    for (size_t i = 0; i < nets.size(); ++i) {
        const auto& entry = nets[i];
        const std::string field = "nets[" + std::to_string(i) + "]";
        if (!entry.is_object()) {
            errors.push_back({ErrorCode::SCHEMA_TYPE_MISMATCH, "schema", field, "Net entry must be a JSON object"});
            continue;
        }
        std::string name = std::to_string(i);
        if (entry.contains("net_id")) {
            name = read_id(entry["net_id"], field + ".net_id", errors).value_or(name);
        }

        core::NetData net;
        net.id = static_cast<int>(i);
        if (entry.contains("block_ids")) {
            const auto& pins = entry["block_ids"];
            if (!pins.is_array()) {
                errors.push_back({ErrorCode::SCHEMA_TYPE_MISMATCH, "schema", field + ".block_ids",
                    "'block_ids' must be an array"});
            } else {
                for (size_t j = 0; j < pins.size(); ++j) {
                    const std::string pin_field = field + ".block_ids[" + std::to_string(j) + "]";
                    const auto block_name = read_id(pins[j], pin_field, errors);
                    if (!block_name) {
                        continue;
                    }
                    const auto block = context.block_name_to_index.find(*block_name);
                    if (block != context.block_name_to_index.end()) {
                        net.connected_block_ids.push_back(block->second);
                    } else if (blocks_available) {
                        errors.push_back({ErrorCode::VALIDATION_INVALID_NET, "validation", pin_field,
                            "Net references unknown block id: " + *block_name});
                    }
                }
            }
        }
        context.nets.push_back(std::move(net));
        context.index_to_net_name.push_back(std::move(name));
    }
}

void parse_ga_params(const Json& root, core::GAConfig& config, Errors& errors) {
    if (!root.contains("ga_params")) {
        return;
    }
    const auto& ga = root["ga_params"];
    if (!ga.is_object()) {
        errors.push_back({ErrorCode::SCHEMA_TYPE_MISMATCH, "schema", "ga_params",
            "'ga_params' section must be a JSON object"});
        return;
    }

    const auto population = read_ga_integer(ga, "population_size", config.population_size, 4,
        "Population size must be >= 4", errors);
    const auto generations = read_ga_integer(ga, "generations", config.generations, 1,
        "Generations must be >= 1", errors);
    const auto tournament = read_ga_integer(ga, "tournament_size", config.tournament_size, 2,
        "Tournament size must be >= 2", errors);
    const auto elit = read_ga_integer(ga, "elit_count", config.elit_count, 0,
        "Elit count must be >= 0", errors);
    if (population && tournament && *tournament > *population) {
        errors.push_back({ErrorCode::VALIDATION_INVALID_GA_CONFIG, "validation", "ga_params.tournament_size",
            "Tournament size must be <= population size"});
    }
    if (population && elit && *elit >= *population) {
        errors.push_back({ErrorCode::VALIDATION_INVALID_GA_CONFIG, "validation", "ga_params.elit_count",
            "Elit count must be < population size"});
    }
    config.population_size = population.value_or(config.population_size);
    config.generations = generations.value_or(config.generations);
    config.tournament_size = tournament.value_or(config.tournament_size);
    config.elit_count = elit.value_or(config.elit_count);

    const auto read_probability = [&](const char* key, const char* alias, double default_value) {
        const char* selected = ga.contains(key) ? key : alias;
        if (!ga.contains(selected)) {
            return default_value;
        }
        return read_number(ga, selected, std::string("ga_params.") + selected, errors,
            ErrorCode::VALIDATION_INVALID_GA_CONFIG, 0.0, 1.0,
            "Probability must be in [0, 1]").value_or(default_value);
    };
    config.crossover_prob = read_probability("crossover_probability", "crossover_prob", config.crossover_prob);
    config.mutation_prob = read_probability("mutation_probability", "mutation_prob", config.mutation_prob);

    if (ga.contains("fitness_weights")) {
        const auto& weights = ga["fitness_weights"];
        if (!weights.is_object()) {
            errors.push_back({ErrorCode::SCHEMA_TYPE_MISMATCH, "schema", "ga_params.fitness_weights",
                "'ga_params.fitness_weights' must be an object"});
        } else {
            const auto read_weight = [&](const char* key, double default_value) -> std::optional<double> {
                if (!weights.contains(key)) {
                    return default_value;
                }
                return read_number(weights, key, std::string("ga_params.fitness_weights.") + key, errors,
                    ErrorCode::VALIDATION_INVALID_GA_CONFIG, 0.0, std::numeric_limits<double>::max(),
                    "Fitness weight must be non-negative");
            };
            const auto hpwl = read_weight("hpwl", config.hpwl_weight);
            const auto area = read_weight("area", config.area_weight);
            if (hpwl && area && *hpwl == 0.0 && *area == 0.0) {
                errors.push_back({ErrorCode::VALIDATION_INVALID_GA_CONFIG, "validation", "ga_params.fitness_weights",
                    "Fitness weights must sum to > 0"});
            }
            config.hpwl_weight = hpwl.value_or(config.hpwl_weight);
            config.area_weight = area.value_or(config.area_weight);
        }
    }

    if (ga.contains("selection_method")) {
        const auto& value = ga["selection_method"];
        if (!value.is_string()) {
            errors.push_back({ErrorCode::SCHEMA_TYPE_MISMATCH, "schema", "ga_params.selection_method",
                "Selection method must be a string"});
        } else if (value == "roulette") {
            config.selection = core::SelectionMethod::ROULETTE;
        } else if (value == "tournament") {
            config.selection = core::SelectionMethod::TOURNAMENT;
        } else {
            errors.push_back({ErrorCode::VALIDATION_INVALID_GA_CONFIG, "validation", "ga_params.selection_method",
                "Unknown selection method: " + value.get<std::string>()});
        }
    }
    if (ga.contains("crossover_type")) {
        const auto& value = ga["crossover_type"];
        if (!value.is_string()) {
            errors.push_back({ErrorCode::SCHEMA_TYPE_MISMATCH, "schema", "ga_params.crossover_type",
                "Crossover type must be a string"});
        } else if (value == "pmx" || value == "partially_mapped_crossover") {
            config.crossover = core::CrossoverType::PARTIALLY_MAPPED_CROSSOVER;
        } else if (value == "sequence_pair" || value == "ox" || value == "order_crossover") {
            config.crossover = core::CrossoverType::ORDER_CROSSOVER;
        } else {
            errors.push_back({ErrorCode::VALIDATION_INVALID_GA_CONFIG, "validation", "ga_params.crossover_type",
                "Unknown crossover type: " + value.get<std::string>()});
        }
    }
}

} // namespace

core::InputContext JsonIO::parse_input_file(const std::string& filepath) {
    std::ifstream file(filepath, std::ios::binary);
    if (!file.is_open()) {
        throw core::CadException(ErrorCode::IO_FILE_OPEN, "io", "input",
            "Cannot open input JSON file: " + filepath);
    }

    std::string content;
    std::array<char, 65536> buf{};
    while (file.read(buf.data(), static_cast<std::streamsize>(buf.size())) || file.gcount() > 0) {
        content.append(buf.data(), static_cast<size_t>(file.gcount()));
        if (file.eof()) {
            break;
        }
    }

    if (file.bad()) {
        throw core::CadException(ErrorCode::IO_FILE_READ, "io", "input",
            "I/O error while reading input JSON file: " + filepath);
    }

    return parse_input_string(content);
}

core::InputContext JsonIO::parse_input_string(const std::string& json_str) {
    validate_json_limits(json_str);

    Json root;
    try {
        root = Json::parse(json_str);
    } catch (const Json::exception& e) {
        throw core::CadException(ErrorCode::JSON_SYNTAX_ERROR, "schema", "input",
            std::string("JSON parse error: ") + e.what());
    }

    if (!root.is_object()) {
        throw core::CadException(ErrorCode::SCHEMA_TYPE_MISMATCH, "schema", "root",
            "Root JSON value must be an object");
    }

    core::InputContext context;
    Errors errors;
    const auto chip_rotation = parse_design(root, context.chip, errors);
    const bool blocks_available = parse_blocks(root, context, chip_rotation, errors);
    parse_nets(root, context, blocks_available, errors);
    parse_ga_params(root, context.ga_config, errors);
    if (!errors.empty()) {
        throw core::CadException(std::move(errors));
    }
    return context;
}

void JsonIO::write_output_file(
    const std::string& filepath,
    const core::PlacementResult& result,
    const core::InputContext& context) {

    const std::string content = write_output_string(result, context);
    std::ofstream file(filepath);
    if (!file.is_open()) {
        throw core::CadException(
            core::ErrorCode::IO_EXPORT_FAILED,
            "export",
            "output",
            "Cannot open output JSON file for writing: " + filepath);
    }
    file << content;
    if (!file.good()) {
        throw core::CadException(
            core::ErrorCode::IO_EXPORT_FAILED,
            "export",
            "output",
            "Failed while writing output JSON file: " + filepath);
    }
}

std::string JsonIO::write_output_string(
    const core::PlacementResult& result,
    const core::InputContext& context) {

    using Json = nlohmann::ordered_json;
    Json root;

    // 1. Верхнеуровневые поля ТЗ
    root["hpwl"] = result.metrics.total_hpwl;
    root["area"] = result.metrics.total_area;

    // Сжатая история фитнеса: фиксируем только поколения с изменением лучшего значения
    auto& history = root["fitness_history"] = Json::array();
    for (size_t gen = 0; gen < result.fitness_history.size(); ++gen) {
        const double val = result.fitness_history[gen];
        if (gen == 0 || std::abs(val - result.fitness_history[gen - 1]) > 1e-12) {
            history.push_back({{"generation", gen}, {"fitness", val}});
        }
    }
    // 2. Массив размещенных блоков
    auto& blocks = root["blocks"] = Json::array();
    for (const auto& b : result.blocks) {
        std::string name = (b.block_id >= 0 && static_cast<size_t>(b.block_id) < context.index_to_block_name.size())
            ? context.index_to_block_name[static_cast<size_t>(b.block_id)]
            : std::to_string(b.block_id);

        blocks.push_back({
            {"id", name}, {"width", b.width}, {"height", b.height},
            {"rotated", b.is_rotated}, {"x", b.x}, {"y", b.y}
        });
    }

    // 3. Детализированные метрики
    root["metrics"]["total_hpwl"] = result.metrics.total_hpwl;
    root["metrics"]["total_area"] = result.metrics.total_area;
    root["metrics"]["actual_width"] = result.metrics.actual_width;
    root["metrics"]["actual_height"] = result.metrics.actual_height;
    root["metrics"]["chip_utilization"] = result.metrics.chip_utilization;
    root["metrics"]["final_cost"] = result.metrics.final_cost;

    // 4. Телеметрия выполнения
    root["telemetry"]["runtime_ms"] = result.stats.elapsed_time_ms;
    root["telemetry"]["memory_mb"] = result.stats.peak_memory_mb;
    root["telemetry"]["generations_completed"] = result.stats.total_generations;
    root["telemetry"]["convergence_generation"] = result.stats.convergence_generation;

    return root.dump(2);
}

} // namespace io
