#pragma once

#include "core/InputContext.hpp"
#include "core/PlacementResult.hpp"

#include <string>

namespace io {

// Чтение входных данных и запись результатов в JSON
class JsonIO {
public:
    static core::InputContext parse_input_file(const std::string& filepath);
    static core::InputContext parse_input_string(const std::string& json_str);

    static void write_output_file(
        const std::string& filepath,
        const core::PlacementResult& result,
        const core::InputContext& context);

    static std::string write_output_string(
        const core::PlacementResult& result,
        const core::InputContext& context);
};

} // namespace io
