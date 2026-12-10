#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>

#include "core/ErrorContract.hpp"
#include "io/JsonIO.hpp"
#include "io/SvgExporter.hpp"
#include "nlohmann/json.hpp"

static bool test_parse_sample_file() {
    try {
        std::string sample_path = "data/sample_team1.json";
        std::ifstream check(sample_path);
        if (!check.good()) {
            sample_path = "../data/sample_team1.json";
        }
        const auto context = io::JsonIO::parse_input_file(sample_path);

        if (context.chip.width != 1000.0 || context.chip.height != 800.0 ||
            context.chip.grid_size != 10.0 || !context.chip.rotation_allowed) {
            std::cerr << "[FAIL] Parsed chip spec mismatch!" << std::endl;
            return false;
        }

        if (context.blocks.size() != 3) {
            std::cerr << "[FAIL] Blocks count mismatch: " << context.blocks.size() << std::endl;
            return false;
        }

        if (context.block_name_to_index.at("Cell1") != 0 ||
            context.block_name_to_index.at("Cell2") != 1 ||
            context.block_name_to_index.at("Cell3") != 2) {
            std::cerr << "[FAIL] NameTable mapping mismatch!" << std::endl;
            return false;
        }

        if (context.nets.size() != 2) {
            std::cerr << "[FAIL] Nets count mismatch: " << context.nets.size() << std::endl;
            return false;
        }

        if (context.nets[0].connected_block_ids != std::vector<int>{0, 1} ||
            context.nets[1].connected_block_ids != std::vector<int>{1, 2}) {
            std::cerr << "[FAIL] Net connections mapping mismatch!" << std::endl;
            return false;
        }

        if (context.ga_config.population_size != 60 ||
            context.ga_config.generations != 120 ||
            context.ga_config.crossover != core::CrossoverType::ORDER_CROSSOVER ||
            context.ga_config.selection != core::SelectionMethod::TOURNAMENT) {
            std::cerr << "[FAIL] GA config mismatch!" << std::endl;
            return false;
        }
    } catch (const std::exception& e) {
        std::cerr << "[FAIL] Exception during sample file parsing: " << e.what() << std::endl;
        return false;
    }

    return true;
}

static bool test_output_serialization() {
    core::InputContext context;
    context.index_to_block_name = {"MacroA", "MacroB"};
    context.block_name_to_index["MacroA"] = 0;
    context.block_name_to_index["MacroB"] = 1;

    core::PlacementResult result;
    result.blocks = {
        {0, 0.0, 0.0, 100.0, 50.0, 50.0, 25.0, false},
        {1, 100.0, 0.0, 60.0, 40.0, 130.0, 20.0, true}
    };
    result.metrics.total_hpwl = 80.0;
    result.metrics.total_area = 8000.0;
    result.metrics.actual_width = 160.0;
    result.metrics.actual_height = 50.0;
    result.metrics.chip_utilization = 0.92;
    result.metrics.final_cost = 0.85;

    result.stats.elapsed_time_ms = 150;
    result.stats.peak_memory_mb = 5.2;
    result.stats.total_generations = 100;
    result.stats.convergence_generation = 64;

    result.fitness_history = {500.0, 500.0, 300.0, 150.0, 150.0, 80.0};

    const std::string json_str = io::JsonIO::write_output_string(result, context);

    try {
        const auto root = nlohmann::ordered_json::parse(json_str);

        // Проверка верхнеуровневых полей по ТЗ
        if (!root.contains("hpwl") || std::abs(root["hpwl"].get<double>() - 80.0) > 1e-5) {
            std::cerr << "[FAIL] Top-level 'hpwl' missing or wrong!" << std::endl;
            return false;
        }
        if (!root.contains("area") || std::abs(root["area"].get<double>() - 8000.0) > 1e-5) {
            std::cerr << "[FAIL] Top-level 'area' missing or wrong!" << std::endl;
            return false;
        }
        // Сжатая история: должны остаться только поколения 0 (500), 2 (300), 3 (150), 5 (80)
        if (!root.contains("fitness_history") || root["fitness_history"].size() != 4 ||
            root["fitness_history"][0]["generation"].get<int>() != 0 ||
            root["fitness_history"][1]["generation"].get<int>() != 2 ||
            root["fitness_history"][2]["generation"].get<int>() != 3 ||
            root["fitness_history"][3]["generation"].get<int>() != 5) {
            std::cerr << "[FAIL] Compressed 'fitness_history' missing or mismatch!" << std::endl;
            return false;
        }
        if (!root.contains("blocks") || root["blocks"].size() != 2) {
            std::cerr << "[FAIL] 'blocks' array missing or size mismatch!" << std::endl;
            return false;
        }
        if (root.contains("placement")) {
            std::cerr << "[FAIL] Duplicate 'placement' array should not be present!" << std::endl;
            return false;
        }

        // Проверка имён блоков
        if (root["blocks"][0]["id"] != "MacroA" || root["blocks"][1]["id"] != "MacroB") {
            std::cerr << "[FAIL] Block name serialization mismatch!" << std::endl;
            return false;
        }

        const std::vector<std::string> expected_keys = {"id", "width", "height", "rotated", "x", "y"};
        for (const auto& block : root["blocks"]) {
            std::vector<std::string> keys;
            for (auto it = block.begin(); it != block.end(); ++it) {
                keys.push_back(it.key());
            }
            if (keys != expected_keys) {
                std::cerr << "[FAIL] Block field order mismatch!\n";
                return false;
            }
        }

        // Проверка детальной телеметрии
        if (root["telemetry"]["memory_mb"].get<double>() != 5.2 ||
            root["telemetry"]["convergence_generation"].get<int>() != 64) {
            std::cerr << "[FAIL] Telemetry values mismatch!" << std::endl;
            return false;
        }
    } catch (const std::exception& e) {
        std::cerr << "[FAIL] Failed to parse generated output JSON: " << e.what() << std::endl;
        return false;
    }

    return true;
}

static bool test_error_handling() {
    // 1. Невалидный JSON
    try {
        io::JsonIO::parse_input_string("{ invalid json syntax }");
        std::cerr << "[FAIL] Expected exception for syntax error, but none was thrown!" << std::endl;
        return false;
    } catch (const core::CadException& e) {
        if (e.errors().size() != 1 || e.error().code != core::ErrorCode::JSON_SYNTAX_ERROR) {
            std::cerr << "[FAIL] Expected a single JSON syntax diagnostic\n";
            return false;
        }
    }

    // 2. Ссылка на несуществующий блок в цепи
    const std::string bad_net_json = R"({
        "design": { "chip_width": 100, "chip_height": 100 },
        "blocks": [ { "id": "B1", "width": 10, "height": 10 } ],
        "nets": [ { "net_id": "N1", "block_ids": ["B1", "UNKNOWN_BLOCK"] } ]
    })";

    try {
        io::JsonIO::parse_input_string(bad_net_json);
        std::cerr << "[FAIL] Expected exception for unknown block in net, but none was thrown!" << std::endl;
        return false;
    } catch (const std::runtime_error&) {
        // Ожидаемо
    }

    // 3. Отсутствие секции design
    const std::string missing_design_json = R"({
        "blocks": [ { "id": "B1", "width": 10, "height": 10 } ]
    })";

    try {
        io::JsonIO::parse_input_string(missing_design_json);
        std::cerr << "[FAIL] Expected exception for missing design, but none was thrown!" << std::endl;
        return false;
    } catch (const std::runtime_error&) {
        // Ожидаемо
    }

    // 4. Невалидные значения, типы, схемы и параметры ГА
    const std::vector<std::string> invalid_inputs = {
        R"({"design": {"chip_width": 0.0, "chip_height": 100.0}, "blocks": [{"id": "B1", "width": 10, "height": 10}]})",
        R"({"design": {"chip_width": 100.0, "chip_height": -5.0}, "blocks": [{"id": "B1", "width": 10, "height": 10}]})",
        R"({"design": {"chip_width": 100.0, "chip_height": 100.0, "grid_size": 0.0}, "blocks": [{"id": "B1", "width": 10, "height": 10}]})",
        R"({"design": {"chip_width": 100.0, "chip_height": 100.0, "grid_size": "10"}, "blocks": [{"id": "B1", "width": 10, "height": 10}]})",
        R"({"design": {"chip_width": 100.0, "chip_height": 100.0, "rotation_allowed": 1}, "blocks": [{"id": "B1", "width": 10, "height": 10}]})",
        R"({"design": {"chip_width": 100.0, "chip_height": 100.0}, "blocks": []})",
        R"({"design": {"chip_width": 100.0, "chip_height": 100.0}, "blocks": [123]})",
        R"({"design": {"chip_width": 100.0, "chip_height": 100.0}, "blocks": [{"id": "", "width": 10, "height": 10}]})",
        R"({"design": {"chip_width": 100.0, "chip_height": 100.0}, "blocks": [{"id": "B1", "width": 0.0, "height": 10}]})",
        R"({"design": {"chip_width": 100.0, "chip_height": 100.0}, "blocks": [{"id": "B1", "width": 10, "height": 10, "weight": 0.0}]})",
        R"({"design": {"chip_width": 100.0, "chip_height": 100.0}, "blocks": [{"id": "B1", "width": 200, "height": 10}]})",
        R"({"design": {"chip_width": 100.0, "chip_height": 100.0}, "blocks": [{"id": "B1", "width": 80, "height": 80}, {"id": "B2", "width": 80, "height": 80}]})",
        R"({"design": {"chip_width": 100.0, "chip_height": 100.0}, "blocks": [{"id": "B1", "width": 10, "height": 10}], "nets": {}})",
        R"({"design": {"chip_width": 100.0, "chip_height": 100.0}, "blocks": [{"id": "B1", "width": 10, "height": 10}], "nets": ["N1"]})",
        R"({"design": {"chip_width": 100.0, "chip_height": 100.0}, "blocks": [{"id": "B1", "width": 10, "height": 10}], "nets": [{"net_id": "N1", "block_ids": "B1"}]})",
        R"({"design": {"chip_width": 100.0, "chip_height": 100.0}, "blocks": [{"id": "B1", "width": 10, "height": 10}], "ga_params": []})",
        R"({"design": {"chip_width": 100.0, "chip_height": 100.0}, "blocks": [{"id": "B1", "width": 10, "height": 10}], "ga_params": {"population_size": 3}})",
        R"({"design": {"chip_width": 100.0, "chip_height": 100.0}, "blocks": [{"id": "B1", "width": 10, "height": 10}], "ga_params": {"population_size": 10, "elit_count": 10}})",
        R"({"design": {"chip_width": 100.0, "chip_height": 100.0}, "blocks": [{"id": "B1", "width": 10, "height": 10}], "ga_params": {"tournament_size": 1}})",
        R"({"design": {"chip_width": 100.0, "chip_height": 100.0}, "blocks": [{"id": "B1", "width": 10, "height": 10}], "ga_params": {"population_size": 10, "tournament_size": 11}})",
        R"({"design": {"chip_width": 100.0, "chip_height": 100.0}, "blocks": [{"id": "B1", "width": 10, "height": 10}], "ga_params": {"crossover_type": "nonsense"}})",
        R"({"design": {"chip_width": 100.0, "chip_height": 100.0}, "blocks": [{"id": "B1", "width": 10, "height": 10}], "ga_params": {"selection_method": "unknown"}})",
        R"({"design": {"chip_width": 100.0, "chip_height": 100.0}, "blocks": [{"id": "B1", "width": 10, "height": 10}], "ga_params": {"fitness_weights": {"hpwl": 0.0, "area": 0.0}}})",
        R"({"design": {"chip_width": 1e200, "chip_height": 100.0}, "blocks": [{"id": "B1", "width": 10, "height": 10}]})"
    };

    for (size_t i = 0; i < invalid_inputs.size(); ++i) {
        try {
            io::JsonIO::parse_input_string(invalid_inputs[i]);
            std::cerr << "[FAIL] Expected exception for invalid input case #" << i << std::endl;
            return false;
        } catch (const core::CadException& e) {
            if (e.error().to_terminal_string().empty()) {
                std::cerr << "[FAIL] Empty CadError terminal string!" << std::endl;
                return false;
            }
        }
    }

    // 5. Защита от глубокой вложенности JSON (DoS / stack overflow)
    const std::string deep_json = std::string(300, '[') + std::string(300, ']');
    try {
        io::JsonIO::parse_input_string(deep_json);
        std::cerr << "[FAIL] Expected JSON_DEPTH_EXCEEDED for deeply nested JSON!" << std::endl;
        return false;
    } catch (const core::CadException& e) {
        if (e.error().code != core::ErrorCode::JSON_DEPTH_EXCEEDED) {
            std::cerr << "[FAIL] Wrong error code for deep JSON: "
                      << core::error_code_to_string(e.error().code) << std::endl;
            return false;
        }
    }

    // 6. Валидный elit_count == 0 должен приниматься
    try {
        const auto ctx = io::JsonIO::parse_input_string(
            R"({"design": {"chip_width": 100.0, "chip_height": 100.0}, "blocks": [{"id": "B1", "width": 10, "height": 10}], "ga_params": {"elit_count": 0}})");
        if (ctx.ga_config.elit_count != 0) {
            std::cerr << "[FAIL] elit_count=0 was altered!" << std::endl;
            return false;
        }
    } catch (const std::exception& e) {
        std::cerr << "[FAIL] Valid elit_count=0 was rejected: " << e.what() << std::endl;
        return false;
    }

    return true;
}

static bool test_multiple_input_errors() {
    using core::ErrorCode;
    const std::vector<std::pair<std::string, ErrorCode>> expected = {
        {"design.chip_width", ErrorCode::VALIDATION_INVALID_CHIP},
        {"design.chip_height", ErrorCode::SCHEMA_TYPE_MISMATCH},
        {"design.grid_size", ErrorCode::VALIDATION_INVALID_CHIP},
        {"blocks[0].width", ErrorCode::SCHEMA_TYPE_MISMATCH},
        {"blocks[0].height", ErrorCode::VALIDATION_INVALID_BLOCK},
        {"blocks[0].weight", ErrorCode::VALIDATION_INVALID_BLOCK},
        {"blocks[1].id", ErrorCode::VALIDATION_INVALID_BLOCK},
        {"blocks[2].id", ErrorCode::SCHEMA_MISSING_FIELD},
        {"nets[0].net_id", ErrorCode::SCHEMA_TYPE_MISMATCH},
        {"nets[0].block_ids[1]", ErrorCode::VALIDATION_INVALID_NET},
        {"nets[0].block_ids[2]", ErrorCode::SCHEMA_TYPE_MISMATCH},
        {"nets[0].block_ids[3]", ErrorCode::VALIDATION_INVALID_NET},
        {"nets[1].block_ids", ErrorCode::SCHEMA_TYPE_MISMATCH},
        {"ga_params.population_size", ErrorCode::SCHEMA_TYPE_MISMATCH},
        {"ga_params.generations", ErrorCode::VALIDATION_INVALID_GA_CONFIG},
        {"ga_params.mutation_prob", ErrorCode::VALIDATION_INVALID_GA_CONFIG},
        {"ga_params.fitness_weights.hpwl", ErrorCode::VALIDATION_INVALID_GA_CONFIG},
        {"ga_params.fitness_weights.area", ErrorCode::SCHEMA_TYPE_MISMATCH},
        {"ga_params.crossover_type", ErrorCode::VALIDATION_INVALID_GA_CONFIG}
    };
    try {
        io::JsonIO::parse_input_file("tests/fixtures/invalid_multiple.json");
    } catch (const core::CadException& e) {
        const auto& errors = e.errors();
        if (errors.size() != expected.size()) {
            std::cerr << "[FAIL] Expected " << expected.size() << " input errors, got " << errors.size() << '\n';
            for (const auto& error : errors) {
                std::cerr << error.to_terminal_string() << '\n';
            }
            return false;
        }
        for (size_t i = 0; i < errors.size(); ++i) {
            if (errors[i].field != expected[i].first || errors[i].code != expected[i].second) {
                std::cerr << "[FAIL] Expected diagnostic for " << expected[i].first
                          << ", got " << errors[i].to_terminal_string() << '\n';
                return false;
            }
        }
        std::cout << "[PASS] Collected " << errors.size() << " input errors across all four sections\n";
        return true;
    }
    std::cerr << "[FAIL] Accepted file with multiple input errors\n";
    return false;
}

static bool test_svg_exporter() {
    core::InputContext context;
    context.chip = {200.0, 200.0, 10.0, false};
    context.index_to_block_name = {"Cell<1>&A", "Cell2"};
    context.nets = {{0, {0, 1}}};

    core::PlacementResult result;
    result.blocks = {
        {0, 0.0, 0.0, 50.0, 50.0, 25.0, 25.0, false},
        {1, 60.0, 0.0, 50.0, 50.0, 85.0, 25.0, false}
    };

    const std::string svg = io::SvgExporter::generate_svg_string(result, context);
    if (svg.find("Cell&lt;1&gt;&amp;A") == std::string::npos) {
        std::cerr << "[FAIL] SVG XML escaping failed!" << std::endl;
        return false;
    }
    if (svg.find("fill=\"#4A90E2\"") != std::string::npos) {
        std::cerr << "[FAIL] Legacy multicolor palette still present in SVG!" << std::endl;
        return false;
    }
    if (svg.find("class=\"net-line\"") == std::string::npos) {
        std::cerr << "[FAIL] Net lines missing from SVG!" << std::endl;
        return false;
    }

    // Проверка ошибки при нулевом чипе
    context.chip.width = 0.0;
    try {
        io::SvgExporter::generate_svg_string(result, context);
        std::cerr << "[FAIL] Expected exception for zero chip width in SvgExporter!" << std::endl;
        return false;
    } catch (const std::runtime_error&) {
        // Ожидаемо
    }

    return true;
}

int main() {
    std::cout << "[RUN] Running test_json_io..." << std::endl;

    if (!test_parse_sample_file()) return EXIT_FAILURE;
    if (!test_output_serialization()) return EXIT_FAILURE;
    if (!test_error_handling()) return EXIT_FAILURE;
    if (!test_multiple_input_errors()) return EXIT_FAILURE;
    if (!test_svg_exporter()) return EXIT_FAILURE;

    std::cout << "[PASS] All test_json_io scenarios passed successfully." << std::endl;
    return EXIT_SUCCESS;
}
