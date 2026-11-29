#include <cstdlib>
#include <iostream>
#include <string>

#include "nlohmann/json.hpp"

int main() {
    std::cout << "[RUN] Running test_skeleton..." << std::endl;

    // Проверка создания и сериализации nlohmann::json
    nlohmann::json test_doc;
    test_doc["project"] = "ga_sp_topology";
    test_doc["stage"] = 0;
    test_doc["status"] = "skeleton_ok";
    test_doc["blocks"] = nlohmann::json::array({1, 2, 3});

    const std::string serialized = test_doc.dump();
    if (serialized.empty()) {
        std::cerr << "[FAIL] Serialized JSON string is empty!" << std::endl;
        return EXIT_FAILURE;
    }

    // Проверка парсинга и валидации полей
    try {
        const auto parsed_doc = nlohmann::json::parse(serialized);

        if (!parsed_doc.contains("project") || parsed_doc["project"] != "ga_sp_topology") {
            std::cerr << "[FAIL] Field 'project' mismatch or missing!" << std::endl;
            return EXIT_FAILURE;
        }

        if (!parsed_doc.contains("stage") || parsed_doc["stage"] != 0) {
            std::cerr << "[FAIL] Field 'stage' mismatch or missing!" << std::endl;
            return EXIT_FAILURE;
        }

        if (!parsed_doc.contains("blocks") || parsed_doc["blocks"].size() != 3) {
            std::cerr << "[FAIL] Field 'blocks' array size mismatch!" << std::endl;
            return EXIT_FAILURE;
        }
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] Exception caught during JSON parsing: " << ex.what() << std::endl;
        return EXIT_FAILURE;
    }

    std::cout << "[PASS] test_skeleton passed successfully. JSON library is operational." << std::endl;
    return EXIT_SUCCESS;
}
