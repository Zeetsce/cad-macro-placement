#include "io/JsonIO.hpp"
#include "core/ErrorContract.hpp"

#include <array>
#include <cmath>
#include <fstream>
#include <sstream>
#include <stdexcept>

#include "nlohmann/json.hpp"

namespace io {

namespace {

constexpr size_t kMaxJsonDepth = 256;
constexpr double kMaxDimensionValue = 1e100;
constexpr double kMinGridSize = 1e-7;
constexpr double kGeometryEps = 1e-7;

std::string id_value_to_string(const nlohmann::json& val, const std::string& field_path) {
    if (val.is_string()) {
        return val.get<std::string>();
    }
    if (val.is_number_integer()) {
        return std::to_string(val.get<int64_t>());
    }
    throw core::CadException(
        core::ErrorCode::SCHEMA_TYPE_MISMATCH,
        "schema",
        field_path,
        "Identifier must be a string or integer");
}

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
                throw core::CadException(
                    core::ErrorCode::JSON_DEPTH_EXCEEDED,
                    "schema",
                    "input",
                    "JSON nesting depth exceeds maximum allowed limit (256)");
            }
        } else if (ch == '}' || ch == ']') {
            if (depth > 0) {
                --depth;
            }
        }
    }
}

double require_finite_number(
    const nlohmann::json& obj,
    const char* key,
    const std::string& field_path) {
    if (!obj.contains(key)) {
        throw core::CadException(
            core::ErrorCode::SCHEMA_MISSING_FIELD,
            "schema",
            field_path,
            std::string("Missing required field: ") + field_path);
    }
    if (!obj[key].is_number()) {
        throw core::CadException(
            core::ErrorCode::SCHEMA_TYPE_MISMATCH,
            "schema",
            field_path,
            std::string("Field must be a number: ") + field_path);
    }
    const double val = obj[key].get<double>();
    if (!std::isfinite(val)) {
        throw core::CadException(
            core::ErrorCode::VALIDATION_INVALID_CHIP,
            "validation",
            field_path,
            std::string("Field must be finite: ") + field_path);
    }
    return val;
}

int require_integer(const nlohmann::json& val, const std::string& field_path) {
    if (!val.is_number_integer()) {
        throw core::CadException(
            core::ErrorCode::SCHEMA_TYPE_MISMATCH,
            "schema",
            field_path,
            std::string("Field must be an integer: ") + field_path);
    }
    const int64_t v = val.get<int64_t>();
    if (v < std::numeric_limits<int>::min() || v > std::numeric_limits<int>::max()) {
        throw core::CadException(
            core::ErrorCode::VALIDATION_INVALID_GA_CONFIG,
            "validation",
            field_path,
            std::string("Integer out of 32-bit range: ") + field_path);
    }
    return static_cast<int>(v);
}

void parse_design(const nlohmann::json& root, core::InputContext& context) {
    if (!root.contains("design") || !root["design"].is_object()) {
        throw core::CadException(
            core::ErrorCode::SCHEMA_MISSING_FIELD,
            "schema",
            "design",
            "Missing or invalid 'design' object in input JSON");
    }
    const auto& design = root["design"];
    context.chip.width = require_finite_number(design, "chip_width", "design.chip_width");
    context.chip.height = require_finite_number(design, "chip_height", "design.chip_height");
    if (context.chip.width <= 0.0 || context.chip.width > kMaxDimensionValue ||
        context.chip.height <= 0.0 || context.chip.height > kMaxDimensionValue) {
        throw core::CadException(
            core::ErrorCode::VALIDATION_INVALID_CHIP,
            "validation",
            "design",
            "chip_width and chip_height must be in (0, 1e100]");
    }

    if (design.contains("grid_size")) {
        context.chip.grid_size = require_finite_number(design, "grid_size", "design.grid_size");
        if (context.chip.grid_size < kMinGridSize || context.chip.grid_size > kMaxDimensionValue) {
            throw core::CadException(
                core::ErrorCode::VALIDATION_INVALID_CHIP,
                "validation",
                "design.grid_size",
                "grid_size must be in [1e-7, 1e100]");
        }
    }
    if (design.contains("rotation_allowed")) {
        if (!design["rotation_allowed"].is_boolean()) {
            throw core::CadException(
                core::ErrorCode::SCHEMA_TYPE_MISMATCH,
                "schema",
                "design.rotation_allowed",
                "design.rotation_allowed must be a boolean");
        }
        context.chip.rotation_allowed = design["rotation_allowed"].get<bool>();
    }

}

void parse_blocks(const nlohmann::json& root, core::InputContext& context) {
    if (!root.contains("blocks") || !root["blocks"].is_array() || root["blocks"].empty()) {
        throw core::CadException(
            core::ErrorCode::SCHEMA_MISSING_FIELD,
            "schema",
            "blocks",
            "Missing, invalid, or empty 'blocks' array in input JSON");
    }

    double total_blocks_area = 0.0;
    int block_idx = 0;
    for (const auto& b : root["blocks"]) {
        const std::string prefix = "blocks[" + std::to_string(block_idx) + "]";
        if (!b.is_object()) {
            throw core::CadException(
                core::ErrorCode::SCHEMA_TYPE_MISMATCH,
                "schema",
                prefix,
                "Block entry must be a JSON object");
        }
        if (!b.contains("id")) {
            throw core::CadException(
                core::ErrorCode::SCHEMA_MISSING_FIELD,
                "schema",
                prefix + ".id",
                "Block definition missing 'id'");
        }

        const std::string name = id_value_to_string(b["id"], prefix + ".id");
        if (name.empty()) {
            throw core::CadException(
                core::ErrorCode::VALIDATION_INVALID_BLOCK,
                "validation",
                prefix + ".id",
                "Block id must not be empty");
        }
        if (context.block_name_to_index.find(name) != context.block_name_to_index.end()) {
            throw core::CadException(
                core::ErrorCode::VALIDATION_INVALID_BLOCK,
                "validation",
                prefix + ".id",
                "Duplicate block id in input JSON: " + name);
        }

        core::BlockData block;
        block.id = block_idx;
        block.width = require_finite_number(b, "width", prefix + ".width");
        block.height = require_finite_number(b, "height", prefix + ".height");
        if (block.width <= 0.0 || block.width > kMaxDimensionValue ||
            block.height <= 0.0 || block.height > kMaxDimensionValue) {
            throw core::CadException(
                core::ErrorCode::VALIDATION_INVALID_BLOCK,
                "validation",
                prefix,
                "Block dimensions must be in (0, 1e100] for block: " + name);
        }

        if (b.contains("rotation_allowed")) {
            if (!b["rotation_allowed"].is_boolean()) {
                throw core::CadException(
                    core::ErrorCode::SCHEMA_TYPE_MISMATCH,
                    "schema",
                    prefix + ".rotation_allowed",
                    "Block rotation_allowed must be a boolean");
            }
            block.rotation_allowed = b["rotation_allowed"].get<bool>();
        } else {
            block.rotation_allowed = context.chip.rotation_allowed;
        }

        if (b.contains("weight")) {
            block.weight = require_finite_number(b, "weight", prefix + ".weight");
            if (block.weight <= 0.0 || block.weight > kMaxDimensionValue) {
                throw core::CadException(
                    core::ErrorCode::VALIDATION_INVALID_BLOCK,
                    "validation",
                    prefix + ".weight",
                    "Block weight must be strictly positive (0, 1e100] for block: " + name);
            }
        } else {
            block.weight = 1.0;
        }

        // Проверка физической вместимости блока на кристалл до запуска ГА
        const bool can_rotate = context.chip.rotation_allowed && block.rotation_allowed;
        const bool fits_normal = (block.width <= context.chip.width + kGeometryEps) &&
                                 (block.height <= context.chip.height + kGeometryEps);
        const bool fits_rotated = can_rotate &&
                                  (block.height <= context.chip.width + kGeometryEps) &&
                                  (block.width <= context.chip.height + kGeometryEps);
        if (!fits_normal && !fits_rotated) {
            throw core::CadException(
                core::ErrorCode::VALIDATION_INFEASIBLE_DESIGN,
                "validation",
                prefix,
                "Block '" + name + "' exceeds chip dimensions even with allowed rotation");
        }
        total_blocks_area += block.width * block.height;

        context.blocks.push_back(block);
        context.index_to_block_name.push_back(name);
        context.block_name_to_index[name] = block_idx;
        ++block_idx;
    }

    const double chip_area = context.chip.width * context.chip.height;
    if (std::isfinite(chip_area) && std::isfinite(total_blocks_area) &&
        total_blocks_area > chip_area + kGeometryEps) {
        throw core::CadException(
            core::ErrorCode::VALIDATION_INFEASIBLE_DESIGN,
            "validation",
            "blocks",
            "Total area of all blocks exceeds chip area");
    }

}

void parse_nets(const nlohmann::json& root, core::InputContext& context) {
    if (root.contains("nets")) {
        if (!root["nets"].is_array()) {
            throw core::CadException(
                core::ErrorCode::SCHEMA_TYPE_MISMATCH,
                "schema",
                "nets",
                "'nets' section must be an array");
        }

        int net_idx = 0;
        for (const auto& n : root["nets"]) {
            const std::string net_prefix = "nets[" + std::to_string(net_idx) + "]";
            if (!n.is_object()) {
                throw core::CadException(
                    core::ErrorCode::SCHEMA_TYPE_MISMATCH,
                    "schema",
                    net_prefix,
                    "Net entry must be a JSON object");
            }

            std::string net_name = n.contains("net_id")
                ? id_value_to_string(n["net_id"], net_prefix + ".net_id")
                : std::to_string(net_idx);

            core::NetData net;
            net.id = net_idx;

            if (n.contains("block_ids")) {
                if (!n["block_ids"].is_array()) {
                    throw core::CadException(
                        core::ErrorCode::SCHEMA_TYPE_MISMATCH,
                        "schema",
                        net_prefix + ".block_ids",
                        "'block_ids' must be an array");
                }
                for (size_t pin_idx = 0; pin_idx < n["block_ids"].size(); ++pin_idx) {
                    const std::string blk_name = id_value_to_string(
                        n["block_ids"][pin_idx],
                        net_prefix + ".block_ids[" + std::to_string(pin_idx) + "]");
                    auto it = context.block_name_to_index.find(blk_name);
                    if (it == context.block_name_to_index.end()) {
                        throw core::CadException(
                            core::ErrorCode::VALIDATION_INVALID_NET,
                            "validation",
                            net_prefix + ".block_ids",
                            "Net references unknown block id: " + blk_name);
                    }
                    net.connected_block_ids.push_back(it->second);
                }
            }

            context.nets.push_back(net);
            context.index_to_net_name.push_back(net_name);
            ++net_idx;
        }
    }

}

void parse_ga_params(const nlohmann::json& root, core::InputContext& context) {
    if (root.contains("ga_params")) {
        if (!root["ga_params"].is_object()) {
            throw core::CadException(
                core::ErrorCode::SCHEMA_TYPE_MISMATCH,
                "schema",
                "ga_params",
                "'ga_params' section must be a JSON object");
        }
        const auto& ga = root["ga_params"];

        if (ga.contains("population_size")) {
            context.ga_config.population_size = require_integer(ga["population_size"], "ga_params.population_size");
        }
        if (ga.contains("generations")) {
            context.ga_config.generations = require_integer(ga["generations"], "ga_params.generations");
        }
        if (ga.contains("tournament_size")) {
            context.ga_config.tournament_size = require_integer(ga["tournament_size"], "ga_params.tournament_size");
        }
        if (ga.contains("elit_count")) {
            context.ga_config.elit_count = require_integer(ga["elit_count"], "ga_params.elit_count");
        }

        if (ga.contains("crossover_probability")) {
            context.ga_config.crossover_prob = require_finite_number(ga, "crossover_probability", "ga_params.crossover_probability");
        } else if (ga.contains("crossover_prob")) {
            context.ga_config.crossover_prob = require_finite_number(ga, "crossover_prob", "ga_params.crossover_prob");
        }
        if (ga.contains("mutation_probability")) {
            context.ga_config.mutation_prob = require_finite_number(ga, "mutation_probability", "ga_params.mutation_probability");
        } else if (ga.contains("mutation_prob")) {
            context.ga_config.mutation_prob = require_finite_number(ga, "mutation_prob", "ga_params.mutation_prob");
        }

        if (ga.contains("fitness_weights")) {
            if (!ga["fitness_weights"].is_object()) {
                throw core::CadException(
                    core::ErrorCode::SCHEMA_TYPE_MISMATCH,
                    "schema",
                    "ga_params.fitness_weights",
                    "'ga_params.fitness_weights' must be an object");
            }
            const auto& fw = ga["fitness_weights"];
            if (fw.contains("hpwl")) {
                context.ga_config.hpwl_weight = require_finite_number(fw, "hpwl", "ga_params.fitness_weights.hpwl");
            }
            if (fw.contains("area")) {
                context.ga_config.area_weight = require_finite_number(fw, "area", "ga_params.fitness_weights.area");
            }
        }

        if (ga.contains("selection_method")) {
            if (!ga["selection_method"].is_string()) {
                throw core::CadException(
                    core::ErrorCode::SCHEMA_TYPE_MISMATCH,
                    "schema",
                    "ga_params.selection_method",
                    "selection_method must be a string");
            }
            const std::string sm = ga["selection_method"].get<std::string>();
            if (sm == "roulette") {
                context.ga_config.selection = core::SelectionMethod::ROULETTE;
            } else if (sm == "tournament") {
                context.ga_config.selection = core::SelectionMethod::TOURNAMENT;
            } else {
                throw core::CadException(
                    core::ErrorCode::VALIDATION_INVALID_GA_CONFIG,
                    "validation",
                    "ga_params.selection_method",
                    "Unknown selection_method: " + sm);
            }
        }

        if (ga.contains("crossover_type")) {
            if (!ga["crossover_type"].is_string()) {
                throw core::CadException(
                    core::ErrorCode::SCHEMA_TYPE_MISMATCH,
                    "schema",
                    "ga_params.crossover_type",
                    "crossover_type must be a string");
            }
            const std::string ct = ga["crossover_type"].get<std::string>();
            if (ct == "pmx" || ct == "partially_mapped_crossover") {
                context.ga_config.crossover = core::CrossoverType::PARTIALLY_MAPPED_CROSSOVER;
            } else if (ct == "sequence_pair" || ct == "ox" || ct == "order_crossover") {
                context.ga_config.crossover = core::CrossoverType::ORDER_CROSSOVER;
            } else {
                throw core::CadException(
                    core::ErrorCode::VALIDATION_INVALID_GA_CONFIG,
                    "validation",
                    "ga_params.crossover_type",
                    "Unknown crossover_type: " + ct);
            }
        }

        if (context.ga_config.population_size < 4) {
            throw core::CadException(
                core::ErrorCode::VALIDATION_INVALID_GA_CONFIG,
                "validation",
                "ga_params.population_size",
                "ga_params.population_size must be >= 4");
        }
        if (context.ga_config.generations < 1) {
            throw core::CadException(
                core::ErrorCode::VALIDATION_INVALID_GA_CONFIG,
                "validation",
                "ga_params.generations",
                "ga_params.generations must be >= 1");
        }
        if (context.ga_config.tournament_size < 2 ||
            context.ga_config.tournament_size > context.ga_config.population_size) {
            throw core::CadException(
                core::ErrorCode::VALIDATION_INVALID_GA_CONFIG,
                "validation",
                "ga_params.tournament_size",
                "ga_params.tournament_size must be in [2, population_size]");
        }
        if (context.ga_config.elit_count < 0 ||
            context.ga_config.elit_count >= context.ga_config.population_size) {
            throw core::CadException(
                core::ErrorCode::VALIDATION_INVALID_GA_CONFIG,
                "validation",
                "ga_params.elit_count",
                "ga_params.elit_count must be in [0, population_size - 1]");
        }
        if (context.ga_config.crossover_prob < 0.0 || context.ga_config.crossover_prob > 1.0) {
            throw core::CadException(
                core::ErrorCode::VALIDATION_INVALID_GA_CONFIG,
                "validation",
                "ga_params.crossover_probability",
                "ga_params.crossover_probability must be in [0.0, 1.0]");
        }
        if (context.ga_config.mutation_prob < 0.0 || context.ga_config.mutation_prob > 1.0) {
            throw core::CadException(
                core::ErrorCode::VALIDATION_INVALID_GA_CONFIG,
                "validation",
                "ga_params.mutation_probability",
                "ga_params.mutation_probability must be in [0.0, 1.0]");
        }
        if (context.ga_config.hpwl_weight < 0.0 || context.ga_config.area_weight < 0.0 ||
            (context.ga_config.hpwl_weight + context.ga_config.area_weight) <= 0.0) {
            throw core::CadException(
                core::ErrorCode::VALIDATION_INVALID_GA_CONFIG,
                "validation",
                "ga_params.fitness_weights",
                "ga_params.fitness_weights must be non-negative and sum to > 0");
        }
    }

}

} // namespace

core::InputContext JsonIO::parse_input_file(const std::string& filepath) {
    std::ifstream file(filepath, std::ios::binary);
    if (!file.is_open()) {
        throw core::CadException(
            core::ErrorCode::IO_FILE_OPEN,
            "io",
            "input",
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
        throw core::CadException(
            core::ErrorCode::IO_FILE_READ,
            "io",
            "input",
            "I/O error while reading input JSON file: " + filepath);
    }

    return parse_input_string(content);
}

core::InputContext JsonIO::parse_input_string(const std::string& json_str) {
    validate_json_limits(json_str);

    nlohmann::json root;
    try {
        root = nlohmann::json::parse(json_str);
    } catch (const std::exception& e) {
        throw core::CadException(
            core::ErrorCode::JSON_SYNTAX_ERROR,
            "schema",
            "input",
            std::string("JSON parse error: ") + e.what());
    }

    if (!root.is_object()) {
        throw core::CadException(
            core::ErrorCode::SCHEMA_TYPE_MISMATCH,
            "schema",
            "root",
            "Root JSON value must be an object");
    }

    core::InputContext context;
    parse_design(root, context);
    parse_blocks(root, context); // Цепи используют индексы, присвоенные блокам здесь.
    parse_nets(root, context);
    parse_ga_params(root, context);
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
