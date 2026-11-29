#pragma once

#include "core/FileData.hpp"

#include <unordered_map>
#include <string>
#include <vector>

namespace core {

// Входные данные задачи размещения
struct InputContext {
    ChipSpec chip;
    std::vector<BlockData> blocks;
    std::vector<NetData> nets;
    GAConfig ga_config;

    // Соответствие индексов и строковых имен для ввода/вывода
    std::vector<std::string> index_to_block_name;
    std::unordered_map<std::string, int> block_name_to_index;
    std::vector<std::string> index_to_net_name;
};

} // namespace core
