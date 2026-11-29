#pragma once

#include "cli/AppOptions.hpp"
#include "core/GARunner.hpp"
#include "core/PlacementResult.hpp"

#include <string>

namespace cli {

// Сводка результатов выполненного запуска
struct PipelineSummary {
    core::PlacementResult result;
    core::ChipSpec effective_chip;
    core::GAConfig effective_ga;
    size_t block_count = 0;
    size_t net_count = 0;
    bool svg_written = false;
    bool history_written = false;
    std::string svg_warning;
};

// Полный цикл: загрузка JSON -> валидация -> ГА -> верификация -> экспорт
PipelineSummary execute_pipeline(
    const AppOptions& opts,
    const core::GARunner::ProgressCallback& progress_cb = nullptr,
    bool emit_console_logs = true);

// Открывает файл в программе по умолчанию (Windows)
bool open_file_in_os(const std::string& filepath);

} // namespace cli
