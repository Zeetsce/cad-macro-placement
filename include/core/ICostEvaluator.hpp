#pragma once

#include "core/EvaluationScratchpad.hpp"
#include "core/Individual.hpp"
#include "core/InputContext.hpp"

namespace core {

// Интерфейс оценки целевой функции
class ICostEvaluator {
public:
    virtual ~ICostEvaluator() = default;

    virtual double evaluate(
        Individual& individual,
        const InputContext& context,
        const EvaluationScratchpad& scratchpad) const noexcept = 0;
};

} // namespace core
