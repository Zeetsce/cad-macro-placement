#pragma once

#include "core/InputContext.hpp"
#include "core/PlacementResult.hpp"

#include <string>

namespace io {

// Экспорт итогового размещения в SVG
class SvgExporter {
public:
    static void export_to_svg(
        const std::string& filepath,
        const core::PlacementResult& result,
        const core::InputContext& context);

    static std::string generate_svg_string(
        const core::PlacementResult& result,
        const core::InputContext& context);
};

} // namespace io
