#pragma once

#include "core/InputContext.hpp"
#include "core/PlacementResult.hpp"

#include <cstdint>

namespace core {

// Интерфейс движка генетического алгоритма
class IGAEngine {
public:
    virtual ~IGAEngine() = default;

    virtual PlacementResult run(const InputContext& context, uint32_t seed = 42) = 0;
};

} // namespace core
