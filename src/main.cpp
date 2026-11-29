#include "cli/AppOptions.hpp"
#include "cli/InteractiveTui.hpp"
#include "cli/RunnerPipeline.hpp"
#include "core/ErrorContract.hpp"

#include <cstdlib>
#include <iostream>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

static std::string escape_json_str(const std::string& input) {
    std::string out;
    out.reserve(input.size() + 8);
    for (unsigned char c : input) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char hex[7];
                    std::snprintf(hex, sizeof(hex), "\\u%04x", static_cast<unsigned int>(c));
                    out += hex;
                } else {
                    out += static_cast<char>(c);
                }
                break;
        }
    }
    return out;
}

static void emit_error(const core::CadError& err, bool json_mode) {
    if (json_mode) {
        std::cerr << "{\"status\":\"error\",\"error\":{"
                  << "\"code\":\"" << core::error_code_to_string(err.code) << "\","
                  << "\"stage\":\"" << escape_json_str(err.stage) << "\","
                  << "\"field\":\"" << escape_json_str(err.field) << "\","
                  << "\"message\":\"" << escape_json_str(err.message) << "\""
                  << "}}\n";
    } else {
        std::cerr << err.to_terminal_string() << std::endl;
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
        emit_error(e.error(), opts.json_errors);
        return EXIT_FAILURE;
    } catch (const std::exception& e) {
        emit_error({core::ErrorCode::INTERNAL_ERROR, "internal", "", e.what()}, opts.json_errors);
        return EXIT_FAILURE;
    } catch (...) {
        emit_error({core::ErrorCode::INTERNAL_ERROR, "internal", "", "Unknown fatal error"}, opts.json_errors);
        return EXIT_FAILURE;
    }
}
