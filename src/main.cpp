#include "cli/AppOptions.hpp"
#include "cli/InteractiveTui.hpp"
#include "cli/RunnerPipeline.hpp"
#include "core/ErrorContract.hpp"
#include "nlohmann/json.hpp"

#include <cstdlib>
#include <iostream>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

static nlohmann::ordered_json error_json(const core::CadError& err) {
    return {{"code", core::error_code_to_string(err.code)}, {"stage", err.stage},
            {"field", err.field}, {"message", err.message}};
}

static void emit_error(const core::CadError& err, bool json_mode) {
    if (json_mode) {
        const nlohmann::ordered_json report = {{"status", "error"}, {"error", error_json(err)}};
        std::cerr << report.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace) << '\n';
    } else {
        std::cerr << err.to_terminal_string() << std::endl;
    }
}

static void emit_errors(const core::CadException& exception, const cli::AppOptions& opts) {
    const auto& errors = exception.errors();
    if (opts.json_errors) {
        nlohmann::ordered_json report = {{"status", "error"}, {"error", error_json(exception.error())}};
        auto& details = report["errors"] = nlohmann::ordered_json::array();
        for (const auto& error : errors) {
            details.push_back(error_json(error));
        }
        std::cerr << report.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace) << '\n';
    } else if (errors.size() == 1) {
        emit_error(exception.error(), false);
    } else {
        std::cerr << "\nInput rejected: " << opts.input_file << '\n'
                  << errors.size() << " errors found. Placement was not started.\n\n";
        for (size_t i = 0; i < errors.size(); ++i) {
            std::cerr << "  " << i + 1 << ". " << errors[i].to_terminal_string() << '\n';
        }
    }
}

int main(int argc, char* argv[]) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif

    cli::AppOptions opts;

    // Интерактивный TUI включается только при запуске без аргументов в живом терминале
    if (argc == 1 && cli::is_interactive_terminal()) {
        return cli::run_interactive_tui(opts);
    }

    core::CadError parse_err;
    if (!cli::parse_cli(argc, argv, opts, parse_err)) {
        emit_error(parse_err, opts.json_errors);
        return EXIT_FAILURE;
    }

    if (opts.show_help) {
        cli::print_usage(std::cout, argv[0]);
        return EXIT_SUCCESS;
    }

    try {
        cli::execute_pipeline(opts, nullptr, true);
        return EXIT_SUCCESS;
    } catch (const core::CadException& e) {
        emit_errors(e, opts);
        return EXIT_FAILURE;
    } catch (const std::exception& e) {
        emit_error({core::ErrorCode::INTERNAL_ERROR, "internal", "", e.what()}, opts.json_errors);
        return EXIT_FAILURE;
    } catch (...) {
        emit_error({core::ErrorCode::INTERNAL_ERROR, "internal", "", "Unknown fatal error"}, opts.json_errors);
        return EXIT_FAILURE;
    }
}
