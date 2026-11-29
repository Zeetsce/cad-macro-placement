#pragma once

#include "core/EvaluationScratchpad.hpp"
#include "core/Individual.hpp"
#include "core/InputContext.hpp"
#include "core/PlacedBlock.hpp"

#include <vector>

namespace core {

// Интерфейс декодера Sequence Pair в координаты блоков
class IPlacementDecoder {
public:
    virtual ~IPlacementDecoder() = default;

    virtual void decode_to_scratchpad(
        const Individual& individual,
        const InputContext& context,
        EvaluationScratchpad& scratchpad) const noexcept = 0;

    virtual std::vector<PlacedBlock> decode_to_layout(
        const Individual& individual,
        const InputContext& context) const = 0;
};

} // namespace core
