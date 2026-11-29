#pragma once

#include "core/IPlacementDecoder.hpp"

namespace core {

// Декодер Sequence Pair через поиск длиннейших путей в DAG за O(N^2)
class DagPlacementDecoder : public IPlacementDecoder {
public:
    DagPlacementDecoder() = default;
    ~DagPlacementDecoder() override = default;

    void decode_to_scratchpad(
        const Individual& individual,
        const InputContext& context,
        EvaluationScratchpad& scratchpad) const noexcept override;

    std::vector<PlacedBlock> decode_to_layout(
        const Individual& individual,
        const InputContext& context) const override;
};

} // namespace core
