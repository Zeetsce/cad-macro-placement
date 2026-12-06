#include "cli/AppOptions.hpp"

#include <iostream>
#include <sstream>

static bool test_defaults_and_help() {
    cli::AppOptions opts;
    if (opts.input_file != "data/sample_team1.json" ||
        opts.output_file != "output.json" ||
        opts.svg_file != "placement.svg" ||
        opts.no_svg ||
        opts.seed != 42 ||
        opts.threads != 0) {
        std::cerr << "[FAIL] AppOptions defaults mismatch\n";
        return false;
    }

    std::ostringstream oss;
    cli::print_usage(oss, "ga_sp_topology");
    const std::string help = oss.str();
    if (help.find("--input") == std::string::npos ||
        help.find("--generations") == std::string::npos ||
        help.find("--threads") == std::string::npos ||
        help.find("--dump-history") == std::string::npos) {
        std::cerr << "[FAIL] Help output missing expected flags\n";
        return false;
    }
    return true;
}

static bool test_parse_cli_overrides() {
    char arg0[] = "ga_sp_topology";
    char arg1[] = "--input";
    char arg2[] = "design.json";
    char arg3[] = "--generations";
    char arg4[] = "250";
    char arg5[] = "--pop-size";
    char arg6[] = "80";
    char arg7[] = "--selection";
    char arg8[] = "roulette";
    char arg9[] = "--crossover";
    char arg10[] = "pmx";
    char arg11[] = "--rotation";
    char arg12[] = "false";
    char arg13[] = "--threads";
    char arg14[] = "4";
    char arg15[] = "--quiet";
    char* argv[] = {arg0, arg1, arg2, arg3, arg4, arg5, arg6, arg7, arg8, arg9, arg10, arg11, arg12, arg13, arg14, arg15};

    cli::AppOptions opts;
    core::CadError err;
    if (!cli::parse_cli(16, argv, opts, err)) {
        std::cerr << "[FAIL] parse_cli failed: " << err.message << "\n";
        return false;
    }

    if (opts.input_file != "design.json" ||
        !opts.generations.has_value() || *opts.generations != 250 ||
        !opts.population_size.has_value() || *opts.population_size != 80 ||
        !opts.selection.has_value() || *opts.selection != core::SelectionMethod::ROULETTE ||
        !opts.crossover.has_value() || *opts.crossover != core::CrossoverType::PARTIALLY_MAPPED_CROSSOVER ||
        !opts.rotation_allowed.has_value() || *opts.rotation_allowed != false ||
        opts.threads != 4 ||
        opts.verbosity != cli::Verbosity::Quiet) {
        std::cerr << "[FAIL] Parsed CLI overrides mismatch\n";
        return false;
    }

    const std::string cmd = cli::format_equivalent_cli(opts);
    if (cmd.find("--generations 250") == std::string::npos ||
        cmd.find("--selection roulette") == std::string::npos ||
        cmd.find("--rotation false") == std::string::npos ||
        cmd.find("--open-svg") != std::string::npos ||
        cmd.find("--error-format") != std::string::npos) {
        std::cerr << "[FAIL] format_equivalent_cli output mismatch: " << cmd << "\n";
        return false;
    }
    opts.open_svg = true;
    opts.json_errors = true;
    const std::string debug_cmd = cli::format_equivalent_cli(opts);
    if (debug_cmd.find("--open-svg") == std::string::npos ||
        debug_cmd.find("--error-format json") == std::string::npos) {
        std::cerr << "[FAIL] Missing SVG or error format flag: " << debug_cmd << "\n";
        return false;
    }
    return true;
}

static bool test_invalid_cli_args() {
    char arg0[] = "ga_sp_topology";
    char arg1[] = "--unknown-flag";
    char* argv[] = {arg0, arg1};

    cli::AppOptions opts;
    core::CadError err;
    if (cli::parse_cli(2, argv, opts, err)) {
        std::cerr << "[FAIL] Expected parse_cli to fail on --unknown-flag\n";
        return false;
    }
    if (err.code != core::ErrorCode::CLI_INVALID_ARGS) {
        std::cerr << "[FAIL] Expected CLI_INVALID_ARGS error code\n";
        return false;
    }
    return true;
}

static bool test_override_validation_invariants() {
    core::InputContext ctx;
    ctx.chip = {100.0, 100.0, 1.0, true};
    ctx.blocks.push_back({0, 20.0, 80.0, 1.0, true});
    ctx.index_to_block_name = {"B0"};
    ctx.ga_config.population_size = 10;
    ctx.ga_config.tournament_size = 3;

    // Невалидный tournament_size > population_size после override
    {
        cli::AppOptions opts;
        opts.tournament_size = 15;
        bool caught = false;
        try {
            cli::apply_overrides_and_validate(ctx, opts);
        } catch (const core::CadException& e) {
            caught = (e.error().code == core::ErrorCode::VALIDATION_INVALID_GA_CONFIG);
        }
        if (!caught) {
            std::cerr << "[FAIL] Expected VALIDATION_INVALID_GA_CONFIG\n";
            return false;
        }
    }

    // Непомещающийся блок при отключении rotation_allowed
    {
        core::InputContext narrow_ctx = ctx;
        narrow_ctx.chip = {50.0, 100.0, 1.0, true};
        narrow_ctx.blocks[0] = {0, 80.0, 20.0, 1.0, true};
        cli::AppOptions opts;
        opts.rotation_allowed = false;
        bool caught = false;
        try {
            cli::apply_overrides_and_validate(narrow_ctx, opts);
        } catch (const core::CadException& e) {
            caught = (e.error().code == core::ErrorCode::VALIDATION_INFEASIBLE_DESIGN);
        }
        if (!caught) {
            std::cerr << "[FAIL] Expected VALIDATION_INFEASIBLE_DESIGN\n";
            return false;
        }
    }
    return true;
}

int main() {
    if (!test_defaults_and_help() ||
        !test_parse_cli_overrides() ||
        !test_invalid_cli_args() ||
        !test_override_validation_invariants()) {
        return 1;
    }
    std::cout << "[PASS] test_cli_options\n";
    return 0;
}
