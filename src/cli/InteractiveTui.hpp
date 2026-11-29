#pragma once

#include "cli/AppOptions.hpp"

namespace cli {

// Проверка запуска в интерактивном терминале
bool is_interactive_terminal();

// Запуск интерактивного TUI-режима
int run_interactive_tui(AppOptions& opts);

} // namespace cli
