#pragma once

#include "core/ICostEvaluator.hpp"

namespace core {

// Взвешенная оценка HPWL и площади со штрафом за выход за границы кристалла
class StandardCostEvaluator : public ICostEvaluator {
public:
    StandardCostEvaluator() = default;
    ~StandardCostEvaluator() override = default;

    double evaluate(
        Individual& individual,
        const InputContext& context,
        const EvaluationScratchpad& scratchpad) const noexcept override;

    static constexpr double kBarrierPenalty = 10000.0;
    static constexpr double kPenaltyCoeff = 50.0;
    static constexpr double kEpsilon = 1e-7;
};

} // namespace core
