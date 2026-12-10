/**
 * @file InteractiveTui.cpp
 * @brief Реализация Win32 ANSI TUI с нативными диалогами выбора файлов.
 */

#include "cli/InteractiveTui.hpp"
#include "cli/RunnerPipeline.hpp"

#ifdef _WIN32

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <commdlg.h>
#include <conio.h>
#include <io.h>
#include <shobjidl.h>
#include <stdio.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace cli {

namespace {

    constexpr const char* RESET = "\x1b[0m";
    constexpr const char* BOLD = "\x1b[1m";
    constexpr const char* DIM = "\x1b[38;2;100;116;139m";
    constexpr const char* TEXT = "\x1b[38;2;226;232;240m";
    constexpr const char* MUTED = "\x1b[38;2;148;163;184m";
    constexpr const char* ACCENT = "\x1b[38;2;56;189;248m";
    constexpr const char* GREEN = "\x1b[38;2;74;222;128m";
    constexpr const char* RED = "\x1b[38;2;248;113;113m";
    constexpr const char* BG_SEL = "\x1b[48;2;30;41;59m";

    std::string wide_to_utf8(const std::wstring& w)
    {
        if (w.empty())
            return { };
        int size = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
        if (size <= 0)
            return { };
        std::string out(static_cast<size_t>(size), '\0');
        WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), &out[0], size, nullptr, nullptr);
        return out;
    }

    std::string truncate_left(const std::string& s, size_t max_len)
    {
        if (s.size() <= max_len)
            return s;
        if (max_len <= 3)
            return s.substr(s.size() - max_len);
        return "..." + s.substr(s.size() - (max_len - 3));
    }

    bool pick_json_file(std::string& out_path)
    {
        wchar_t buffer[MAX_PATH] = { };
        OPENFILENAMEW ofn { };
        ofn.lStructSize = sizeof(ofn);
        ofn.lpstrFilter = L"JSON Design Files (*.json)\0*.json\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile = buffer;
        ofn.nMaxFile = MAX_PATH;
        ofn.lpstrTitle = L"Select Input Design (JSON)";
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameW(&ofn)) {
            out_path = wide_to_utf8(buffer);
            return true;
        }
        return false;
    }

    bool pick_folder(std::string& out_dir)
    {
        IFileOpenDialog* dialog = nullptr;
        HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&dialog));
        if (FAILED(hr) || !dialog)
            return false;

        DWORD options = 0;
        dialog->GetOptions(&options);
        dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_PATHMUSTEXIST);
        dialog->SetTitle(L"Select Output Directory");

        bool picked = false;
        if (SUCCEEDED(dialog->Show(nullptr))) {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dialog->GetResult(&item)) && item) {
                PWSTR psz_path = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &psz_path)) && psz_path) {
                    out_dir = wide_to_utf8(psz_path);
                    CoTaskMemFree(psz_path);
                    picked = true;
                }
                item->Release();
            }
        }
        dialog->Release();
        return picked;
    }

    std::string get_output_dir_display(const AppOptions& opts)
    {
        std::filesystem::path p = std::filesystem::u8path(opts.output_file);
        auto parent = p.parent_path();
        return parent.empty() ? std::string(".") : parent.u8string();
    }

    void set_output_dir(AppOptions& opts, const std::string& dir)
    {
        std::filesystem::path d = std::filesystem::u8path(dir);
        std::filesystem::path out_name = std::filesystem::u8path(opts.output_file).filename();
        if (out_name.empty())
            out_name = "output.json";
        opts.output_file = (d / out_name).u8string();

        std::filesystem::path svg_name = opts.svg_file.empty()
            ? std::filesystem::path("placement.svg")
            : std::filesystem::u8path(opts.svg_file).filename();
        if (svg_name.empty())
            svg_name = "placement.svg";
        opts.svg_file = (d / svg_name).u8string();
    }

    class ConsoleGuard {
    public:
        ConsoleGuard()
        {
            SetConsoleOutputCP(CP_UTF8);
            SetConsoleCP(CP_UTF8);
            h_out_ = GetStdHandle(STD_OUTPUT_HANDLE);
            GetConsoleMode(h_out_, &orig_mode_);
            SetConsoleMode(h_out_, orig_mode_ | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
            std::cout << "\x1b[?1049h\x1b[?25l" << std::flush;
        }
        ~ConsoleGuard()
        {
            std::cout << "\x1b[?25h\x1b[?1049l" << RESET << std::flush;
            SetConsoleMode(h_out_, orig_mode_);
            CoUninitialize();
        }
        ConsoleGuard(const ConsoleGuard&) = delete;
        ConsoleGuard& operator=(const ConsoleGuard&) = delete;

    private:
        HANDLE h_out_ { };
        DWORD orig_mode_ { };
    };

    enum class Screen { Main, Advanced, Tests, Errors };

    constexpr int main_item_count = 7;
    constexpr int advanced_item_count = 14;
    constexpr int test_item_count = 3;

    struct TuiState {
        Screen screen = Screen::Main;
        int main_sel = 0;
        int adv_sel = 0;
        int test_sel = 0;

        bool running = false;
        int prog_gen = 0;
        int prog_total = 0;
        double prog_cost = 0.0;
        double prog_hpwl = 0.0;

        bool has_result = false;
        std::vector<std::string> errors;
        size_t error_offset = 0;
        PipelineSummary summary;
        std::string status_note = "Ready";
        std::string test_status = "Choose a test suite";
        std::vector<std::string> test_results;
    };

    void draw_card_row(std::ostringstream& out, int width, bool active,
        const std::string& label, const std::string& value,
        bool is_action = false, bool accent_value = false)
    {
        out << "  ";
        if (active)
            out << BG_SEL;

        out << (active ? (std::string(ACCENT) + " ▸ ") : "   ");
        if (is_action) {
            out << (active ? BOLD : "") << ACCENT << label << RESET;
            if (active)
                out << BG_SEL;
            int pad = width - 3 - static_cast<int>(label.size());
            if (pad > 0)
                out << std::string(static_cast<size_t>(pad), ' ');
        } else {
            out << (active ? TEXT : MUTED) << std::left << std::setw(22) << label;
            const std::string val_disp = truncate_left(value, static_cast<size_t>(width - 26));
            out << (active || accent_value ? ACCENT : TEXT)
                << std::left << std::setw(width - 25) << val_disp;
        }
        out << RESET << "\n";
    }

    template <typename T>
    std::string opt_to_str(const std::optional<T>& opt)
    {
        if (!opt.has_value())
            return "auto (from JSON)";
        std::ostringstream oss;
        oss << *opt;
        return oss.str();
    }

    void render_main(std::ostringstream& out, const AppOptions& opts, const TuiState& st)
    {
        constexpr int W = 70;
        draw_card_row(out, W, st.main_sel == 0, "Input design", opts.input_file);
        draw_card_row(out, W, st.main_sel == 1, "Output folder", get_output_dir_display(opts));
        draw_card_row(out, W, st.main_sel == 2, "Random seed", std::to_string(opts.seed));
        draw_card_row(out, W, st.main_sel == 3, "Export SVG",
            opts.no_svg ? "[ ] disabled" : ("[x] " + std::filesystem::u8path(opts.svg_file).filename().u8string()));
        draw_card_row(out, W, st.main_sel == 4, "Advanced (GA & Debug)", "configure overrides ▸");
        draw_card_row(out, W, st.main_sel == 5, "Other (tests)", "fuzz / dataset suite ▸");
        out << "\n";
        const char* run_label = "Run placement";
        if (st.running) {
            run_label = st.prog_total > 0 ? "Running placement..." : "Loading input...";
        }
        draw_card_row(out, W, st.main_sel == 6, run_label, "", true);
        out << "\n";

        if (st.running && st.prog_total > 0) {
            const int pct = (st.prog_gen * 100) / st.prog_total;
            const int filled = (pct * 34) / 100;
            out << "\n  " << ACCENT << "[";
            for (int i = 0; i < 34; ++i)
                out << (i < filled ? "█" : "░");
            out << "] " << TEXT << std::setw(3) << pct << "%  "
                << DIM << "gen " << st.prog_gen << "/" << st.prog_total
                << "  hpwl: " << std::fixed << std::setprecision(1) << st.prog_hpwl << RESET << "\n";
        } else if (!st.errors.empty()) {
            out << "  " << RED << st.errors.size() << " error(s)" << RESET
                << "  Press e to view the report\n";
        } else if (st.has_result) {
            out << "\n";
            std::ostringstream line1;
            line1 << std::fixed << std::setprecision(2)
                  << "Time: " << st.summary.result.stats.elapsed_time_ms << "ms"
                  << "  Area: " << st.summary.result.metrics.total_area
                  << "  HPWL: " << st.summary.result.metrics.total_hpwl
                  << "  Dens: " << (st.summary.result.metrics.chip_utilization * 100.0) << "%";
            out << "  " << GREEN << "● VERIFIED  " << RESET
                << TEXT << std::left << std::setw(W - 13) << line1.str() << RESET << "\n";

            std::string cmd_preview = truncate_left(format_equivalent_cli(opts), W - 7);
            out << "  " << DIM << "CLI: " << MUTED
                << std::left << std::setw(W - 6) << cmd_preview << RESET << "\n";
        }

        out << "\n  " << DIM << "Status: " << MUTED << st.status_note << RESET << "\n";
        out << "  " << DIM << "↑/↓" << MUTED << " navigate   "
            << DIM << "enter" << MUTED << " select / run   "
            << DIM << "space" << MUTED << " toggle   "
            << (st.has_result && st.summary.svg_written ? (std::string(DIM) + "o" + MUTED + " open svg   ") : "")
            << DIM << "q" << MUTED << " quit" << RESET << "\n";
    }

    void render_advanced(std::ostringstream& out, const AppOptions& opts, const TuiState& st)
    {
        constexpr int W = 70;
        auto sel_str = [&]() -> std::string {
            if (!opts.selection)
                return "auto (from JSON)";
            return *opts.selection == core::SelectionMethod::ROULETTE ? "roulette" : "tournament";
        };
        auto cross_str = [&]() -> std::string {
            if (!opts.crossover)
                return "auto (from JSON)";
            return *opts.crossover == core::CrossoverType::PARTIALLY_MAPPED_CROSSOVER ? "pmx" : "ox";
        };
        auto rot_str = [&]() -> std::string {
            if (!opts.rotation_allowed)
                return "auto (from JSON)";
            return *opts.rotation_allowed ? "true" : "false";
        };
        auto thr_str = [&]() -> std::string {
            return opts.threads == 0 ? "auto (OpenMP default)" : std::to_string(opts.threads);
        };

        draw_card_row(out, W, st.adv_sel == 0, "Population size", opt_to_str(opts.population_size));
        draw_card_row(out, W, st.adv_sel == 1, "Generations", opt_to_str(opts.generations));
        draw_card_row(out, W, st.adv_sel == 2, "Tournament size", opt_to_str(opts.tournament_size));
        draw_card_row(out, W, st.adv_sel == 3, "Elit count", opt_to_str(opts.elit_count));
        draw_card_row(out, W, st.adv_sel == 4, "Crossover prob", opt_to_str(opts.crossover_prob));
        draw_card_row(out, W, st.adv_sel == 5, "Mutation prob", opt_to_str(opts.mutation_prob));
        draw_card_row(out, W, st.adv_sel == 6, "HPWL weight", opt_to_str(opts.hpwl_weight));
        draw_card_row(out, W, st.adv_sel == 7, "Area weight", opt_to_str(opts.area_weight));
        draw_card_row(out, W, st.adv_sel == 8, "Selection method", sel_str());
        draw_card_row(out, W, st.adv_sel == 9, "Crossover type", cross_str());
        draw_card_row(out, W, st.adv_sel == 10, "Rotation allowed", rot_str());
        draw_card_row(out, W, st.adv_sel == 11, "OpenMP threads", thr_str());
        draw_card_row(out, W, st.adv_sel == 12, "Dump history CSV", opts.dump_history_csv.empty() ? "disabled" : opts.dump_history_csv);
        out << "\n";
        draw_card_row(out, W, st.adv_sel == 13, "◂ Back to main menu", "", true);
        out << "\n";

        out << "\n  " << DIM << "Status: " << MUTED << st.status_note << RESET << "\n";
        out << "  " << DIM << "↑/↓" << MUTED << " navigate   "
            << DIM << "enter/space" << MUTED << " edit / cycle (empty = auto)   "
            << DIM << "esc" << MUTED << " back" << RESET << "\n";
    }

    void render_tests(std::ostringstream& out, const TuiState& st)
    {
        constexpr int width = 78;
        draw_card_row(out, width, st.test_sel == 0, "Run fuzz tests", "parser and placement edge cases");
        draw_card_row(out, width, st.test_sel == 1, "Run dataset suite", "easy 15 → medium 150 → hard 600 → dense 1000");
        draw_card_row(out, width, st.test_sel == 2, "◂ Back to main menu", "", true);
        out << "\n  " << TEXT << st.test_status << RESET << "\n";
        if (st.running && st.prog_total > 0) {
            out << "  " << MUTED << "Generation " << st.prog_gen << '/' << st.prog_total
                << "  HPWL=" << std::fixed << std::setprecision(1) << st.prog_hpwl
                << "  Cost=" << std::setprecision(4) << st.prog_cost << RESET << "\n";
        }
        for (const auto& result : st.test_results) {
            out << "\n  " << result << RESET << "\n";
        }
        out << "\n  " << DIM << "↑/↓ navigate   enter run   esc back" << RESET << "\n";
    }

    void render_errors(std::ostringstream& out, TuiState& st)
    {
        CONSOLE_SCREEN_BUFFER_INFO console{};
        const bool has_size = GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &console) != 0;
        const int columns = has_size ? console.srWindow.Right - console.srWindow.Left + 1 : 80;
        const int rows = has_size ? console.srWindow.Bottom - console.srWindow.Top + 1 : 24;
        const auto width = static_cast<size_t>(std::max(4, columns - 3));
        const auto visible_rows = static_cast<size_t>(std::max(1, rows - 8));

        std::vector<std::string> lines;
        for (size_t i = 0; i < st.errors.size(); ++i) {
            const std::string text = std::to_string(i + 1) + ". " + st.errors[i];
            size_t start = 0;
            size_t cells = 0;
            size_t last_space = std::string::npos;
            for (size_t pos = 0; pos < text.size();) {
                const auto first_byte = static_cast<unsigned char>(text[pos]);
                const size_t char_width = first_byte < 0x80 ? 1 : 2;
                if (first_byte == ' ') {
                    last_space = pos;
                }
                if (cells + char_width > width) {
                    const bool at_space = last_space != std::string::npos && last_space > start;
                    const size_t end = at_space ? last_space : pos;
                    lines.push_back(text.substr(start, end - start));
                    start = at_space ? end + 1 : end;
                    pos = start;
                    cells = 0;
                    last_space = std::string::npos;
                    continue;
                }
                do {
                    ++pos;
                } while (pos < text.size() && (static_cast<unsigned char>(text[pos]) & 0xc0) == 0x80);
                cells += char_width;
            }
            if (start < text.size()) {
                lines.push_back(text.substr(start));
            }
        }

        const size_t last_offset = lines.size() > visible_rows ? lines.size() - visible_rows : 0;
        st.error_offset = std::min(st.error_offset, last_offset);
        const size_t end = std::min(st.error_offset + visible_rows, lines.size());
        out << "  " << RED << "Run failed (" << st.errors.size() << " error(s))" << RESET << "\n\n";
        for (size_t i = st.error_offset; i < end; ++i) {
            out << "  " << TEXT << lines[i] << RESET << "\n";
        }
        out << "\n  " << DIM << "Lines " << st.error_offset + 1 << "-" << end << "/" << lines.size()
            << "   ↑/↓ scroll   Home/End   Esc back" << RESET;
    }

    void render_screen(const AppOptions& opts, TuiState& st)
    {
        std::ostringstream out;
        out << "\x1b[H\x1b[2J\n";
        const char* title = "main";
        if (st.screen == Screen::Advanced) {
            title = "advanced";
        } else if (st.screen == Screen::Tests) {
            title = "tests";
        } else if (st.screen == Screen::Errors) {
            title = "errors";
        }
        out << "  " << BOLD << TEXT << "ga_sp_topology" << RESET
            << DIM << "  ·  VLSI Macro Placement" << RESET
            << std::string(20, ' ') << DIM << title << RESET << "\n\n";

        if (st.screen == Screen::Main) {
            render_main(out, opts, st);
        } else if (st.screen == Screen::Advanced) {
            render_advanced(out, opts, st);
        } else if (st.screen == Screen::Tests) {
            render_tests(out, st);
        } else {
            render_errors(out, st);
        }
        std::cout << out.str() << std::flush;
    }

    std::string prompt_inline(const std::string& label, const std::string& current)
    {
        std::cout << "\x1b[?25h\n  " << ACCENT << label << " [" << current << "]: " << TEXT << std::flush;
        std::string line;
        std::getline(std::cin, line);
        std::cout << "\x1b[?25l";
        return line;
    }

    void edit_optional_int(std::optional<int>& target, const std::string& label, TuiState& st)
    {
        std::string raw = prompt_inline(label + " (empty=auto)", opt_to_str(target));
        if (raw.empty()) {
            target.reset();
            st.status_note = label + " reset to auto (from JSON)";
            return;
        }
        try {
            size_t pos = 0;
            int val = std::stoi(raw, &pos);
            if (pos == raw.size()) {
                target = val;
                st.status_note = label + " set to " + std::to_string(val);
                return;
            }
        } catch (...) {
        }
        st.status_note = "Invalid integer value";
    }

    void edit_optional_double(std::optional<double>& target, const std::string& label, TuiState& st)
    {
        std::string raw = prompt_inline(label + " (empty=auto)", opt_to_str(target));
        if (raw.empty()) {
            target.reset();
            st.status_note = label + " reset to auto (from JSON)";
            return;
        }
        try {
            size_t pos = 0;
            double val = std::stod(raw, &pos);
            if (pos == raw.size() && std::isfinite(val)) {
                target = val;
                st.status_note = label + " updated";
                return;
            }
        } catch (...) {
        }
        st.status_note = "Invalid floating-point value";
    }

    core::GARunner::ProgressCallback show_progress(const AppOptions& opts, TuiState& st)
    {
        st.prog_gen = 0;
        st.prog_total = 0;
        return [&opts, &st, last_draw = std::chrono::steady_clock::now()]
               (int gen, int total_gen, double best_cost, double best_hpwl) mutable {
            st.prog_gen = gen;
            st.prog_total = total_gen;
            st.prog_cost = best_cost;
            st.prog_hpwl = best_hpwl;

            auto now = std::chrono::steady_clock::now();
            if (gen == 1 || gen == total_gen || now - last_draw >= std::chrono::milliseconds(50)) {
                last_draw = now;
                render_screen(opts, st);
            }
        };
    }

    void run_placement_action(const AppOptions& opts, TuiState& st)
    {
        st.running = true;
        st.has_result = false;
        st.errors.clear();
        st.error_offset = 0;
        st.status_note = "Loading input and preparing placement...";
        auto progress = show_progress(opts, st);
        render_screen(opts, st);
        try {
            st.summary = execute_pipeline(opts, progress, false);
            st.has_result = true;
            st.status_note = "Completed and verified";
        } catch (const core::CadException& e) {
            for (const auto& error : e.errors()) {
                st.errors.push_back(error.to_terminal_string());
            }
        } catch (const std::exception& e) {
            const core::CadError error{core::ErrorCode::INTERNAL_ERROR, "internal", "", e.what()};
            st.errors.push_back(error.to_terminal_string());
        }
        if (!st.errors.empty()) {
            st.screen = Screen::Errors;
            st.status_note = "Run failed";
        }
        st.running = false;
    }

    std::filesystem::path executable_path()
    {
        std::wstring buffer(32768, L'\0');
        const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (length == 0 || length >= buffer.size()) {
            throw std::runtime_error("Cannot locate the executable");
        }
        buffer.resize(length);
        return buffer;
    }

    std::filesystem::path find_suite_directory(const std::filesystem::path& relative)
    {
        for (auto start : {std::filesystem::current_path(), executable_path().parent_path()}) {
            for (auto dir = start; !dir.empty(); dir = dir.parent_path()) {
                if (std::filesystem::is_directory(dir / relative)) {
                    return dir / relative;
                }
                if (dir == dir.root_path()) {
                    break;
                }
            }
        }
        throw std::runtime_error("Test directory not found: " + relative.u8string());
    }

    enum class FuzzResult { Accepted, Rejected, TimedOut, Failed };

    FuzzResult run_fuzz_case(const std::filesystem::path& exe, const std::filesystem::path& input,
        const std::filesystem::path& output, const AppOptions& opts, DWORD timeout_ms)
    {
        // Запускаем CLI в отдельном процессе, чтобы ограничить время одного теста.
        std::wstring args = L"\"" + exe.wstring() + L"\" --input \"" + input.wstring() +
            L"\" --output \"" + output.wstring() + L"\" --no-svg --quiet --seed " + std::to_wstring(opts.seed);
        if (opts.threads > 0) {
            args += L" --threads " + std::to_wstring(opts.threads);
        }

        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        if (!CreateProcessW(exe.c_str(), args.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                nullptr, nullptr, &startup, &process)) {
            return FuzzResult::Failed;
        }
        CloseHandle(process.hThread);
        const DWORD wait = WaitForSingleObject(process.hProcess, timeout_ms);
        DWORD code = 0;
        auto result = FuzzResult::Failed;
        if (wait == WAIT_TIMEOUT) {
            if (TerminateProcess(process.hProcess, 1)) {
                WaitForSingleObject(process.hProcess, 5000);
            }
            result = FuzzResult::TimedOut;
        } else if (wait == WAIT_OBJECT_0 && GetExitCodeProcess(process.hProcess, &code)) {
            if (code == EXIT_SUCCESS) {
                result = FuzzResult::Accepted;
            } else if (code == EXIT_FAILURE) {
                result = FuzzResult::Rejected;
            }
        }
        CloseHandle(process.hProcess);
        return result;
    }

    void run_fuzz_suite(const AppOptions& opts, TuiState& st, const std::filesystem::path& output_dir)
    {
        const auto exe = executable_path();
        const auto inputs_dir = find_suite_directory("tests/fixtures/fuzz");
        std::vector<std::filesystem::path> inputs;
        for (const auto& entry : std::filesystem::directory_iterator(inputs_dir)) {
            if (entry.is_regular_file()) {
                inputs.push_back(entry.path());
            }
        }
        if (inputs.empty()) {
            throw std::runtime_error("No fuzz inputs found");
        }
        std::sort(inputs.begin(), inputs.end());

        size_t accepted = 0, rejected = 0, timeouts = 0, failures = 0;
        for (size_t i = 0; i < inputs.size(); ++i) {
            const auto& input = inputs[i];
            st.test_status = "Fuzz " + std::to_string(i + 1) + '/' + std::to_string(inputs.size()) +
                ": " + input.filename().u8string();
            render_screen(opts, st);
            const auto output = output_dir / (L"out_fuzz_" + input.stem().wstring() + L".json");
            const auto stem = input.stem().u8string();
            const bool stress = stem.rfind("H03_", 0) == 0 || stem.rfind("H04_", 0) == 0;
            switch (run_fuzz_case(exe, input, output, opts, stress ? 60000 : 20000)) {
                case FuzzResult::Accepted: ++accepted; break;
                case FuzzResult::Rejected: ++rejected; break;
                case FuzzResult::TimedOut: ++timeouts; break;
                case FuzzResult::Failed: ++failures; break;
            }
        }
        st.test_status = "Fuzz complete: accepted=" + std::to_string(accepted) +
            "  rejected=" + std::to_string(rejected) + "  timeouts=" + std::to_string(timeouts) +
            "  process errors=" + std::to_string(failures);
    }

    void run_dataset_suite(const AppOptions& opts, TuiState& st, const std::filesystem::path& output_dir)
    {
        const auto data_dir = find_suite_directory("data");
        constexpr std::array datasets{"easy_15", "medium_150", "hard_600", "dense_1000"};
        size_t passed = 0;
        for (const std::string name : datasets) {
            AppOptions run_opts = opts;
            run_opts.input_file = (data_dir / ("test_" + name + ".json")).u8string();
            const auto base = (output_dir / ("out_suite_" + name)).u8string();
            run_opts.output_file = base + ".json";
            run_opts.svg_file = base + ".svg";
            run_opts.open_svg = false;
            if (!opts.dump_history_csv.empty()) {
                run_opts.dump_history_csv = base + ".csv";
            }

            st.test_status = "Running " + name + "...";
            auto progress = show_progress(opts, st);
            render_screen(opts, st);
            std::ostringstream report;
            try {
                const auto summary = execute_pipeline(run_opts, progress, false);
                const auto& metrics = summary.result.metrics;
                const auto& stats = summary.result.stats;
                report << GREEN << "[PASS] " << RESET << name << "  blocks=" << summary.block_count
                    << "  nets=" << summary.net_count << '\n' << std::fixed
                    << "         HPWL=" << std::setprecision(1) << metrics.total_hpwl
                    << "  Area=" << metrics.total_area << " (" << metrics.actual_width << 'x'
                    << metrics.actual_height << ")  Density=" << metrics.chip_utilization * 100 << "%"
                    << "  Cost=" << std::setprecision(4) << metrics.final_cost
                    << "\n         Time=" << stats.elapsed_time_ms << "ms  RAM=" << std::setprecision(1)
                    << stats.peak_memory_mb << "MB  Convergence=" << stats.convergence_generation
                    << '/' << stats.total_generations;
                ++passed;
            } catch (const std::exception& error) {
                report << RED << "[FAIL] " << RESET << name << "  " << truncate_left(error.what(), 56);
            }
            st.test_results.push_back(report.str());
        }
        st.test_status = "Dataset suite: " + std::to_string(passed) + '/' +
            std::to_string(datasets.size()) + " verified";
    }

    void run_test_action(const AppOptions& opts, TuiState& st)
    {
        st.test_results.clear();
        st.prog_total = 0;
        st.running = true;
        try {
            const auto dir = std::filesystem::absolute(std::filesystem::u8path(get_output_dir_display(opts)));
            std::filesystem::create_directories(dir);
            if (st.test_sel == 0) {
                run_fuzz_suite(opts, st, dir);
            } else {
                run_dataset_suite(opts, st, dir);
            }
        } catch (const std::exception& error) {
            st.test_status = std::string("Test suite failed: ") + error.what();
        }
        st.running = false;
    }

} // namespace

bool is_interactive_terminal()
{
    return _isatty(_fileno(stdin)) != 0 && _isatty(_fileno(stdout)) != 0;
}

int run_interactive_tui(AppOptions& opts)
{
    ConsoleGuard guard;
    TuiState st;

    while (true) {
        render_screen(opts, st);
        const int ch = _getch();

        if (ch == 0 || ch == 224) {
            const int ext = _getch();
            const int step = ext == 72 ? -1 : ext == 80 ? 1 : 0;
            if (st.screen == Screen::Main) {
                st.main_sel = (st.main_sel + main_item_count + step) % main_item_count;
            } else if (st.screen == Screen::Advanced) {
                st.adv_sel = (st.adv_sel + advanced_item_count + step) % advanced_item_count;
            } else if (st.screen == Screen::Tests) {
                st.test_sel = (st.test_sel + test_item_count + step) % test_item_count;
            } else if (ext == 71) {
                st.error_offset = 0;
            } else if (ext == 79) {
                st.error_offset = std::numeric_limits<size_t>::max();
            } else if (step > 0) {
                ++st.error_offset;
            } else if (step < 0 && st.error_offset > 0) {
                --st.error_offset;
            }
            continue;
        }

        if (ch == 'q' || ch == 'Q') {
            if (st.screen == Screen::Main)
                break;
            st.screen = Screen::Main;
            continue;
        }
        if (ch == 27) { // Esc
            if (st.screen != Screen::Main) {
                st.screen = Screen::Main;
                continue;
            }
            break;
        }

        if (st.screen == Screen::Main) {
            if (ch == ' ' && st.main_sel == 3) {
                opts.no_svg = !opts.no_svg;
                st.status_note = opts.no_svg ? "SVG export disabled" : "SVG export enabled";
            } else if ((ch == 'e' || ch == 'E') && !st.errors.empty()) {
                st.screen = Screen::Errors;
            } else if ((ch == 'o' || ch == 'O') && st.has_result && st.summary.svg_written) {
                if (open_file_in_os(opts.svg_file)) {
                    st.status_note = "Opened " + opts.svg_file;
                } else {
                    st.status_note = "Failed to open " + opts.svg_file;
                }
            } else if (ch == '\r') {
                switch (st.main_sel) {
                case 0:
                    if (pick_json_file(opts.input_file)) {
                        st.errors.clear();
                        st.status_note = "Input file updated";
                    } else {
                        st.status_note = "Cancelled";
                    }
                    break;
                case 1: {
                    std::string dir = get_output_dir_display(opts);
                    if (pick_folder(dir)) {
                        set_output_dir(opts, dir);
                        st.status_note = "Output directory updated";
                    } else {
                        st.status_note = "Cancelled";
                    }
                    break;
                }
                case 2: {
                    std::string raw = prompt_inline("Random seed", std::to_string(opts.seed));
                    if (!raw.empty()) {
                        st.status_note = parse_seed(raw, opts.seed) ? "Seed updated" : "Invalid seed";
                    }
                    break;
                }
                case 3:
                    opts.no_svg = !opts.no_svg;
                    st.status_note = opts.no_svg ? "SVG export disabled" : "SVG export enabled";
                    break;
                case 4:
                    st.screen = Screen::Advanced;
                    st.status_note = "Editing GA & Debug overrides";
                    break;
                case 5:
                    st.screen = Screen::Tests;
                    break;
                case 6:
                    run_placement_action(opts, st);
                    break;
                default:
                    break;
                }
            }
        } else if (st.screen == Screen::Tests) {
            if (ch == '\r' || ch == ' ') {
                if (st.test_sel == test_item_count - 1) {
                    st.screen = Screen::Main;
                } else {
                    run_test_action(opts, st);
                }
            }
        } else if (st.screen == Screen::Advanced) {
            if (ch == '\r' || ch == ' ') {
                switch (st.adv_sel) {
                case 0:
                    edit_optional_int(opts.population_size, "Population size", st);
                    break;
                case 1:
                    edit_optional_int(opts.generations, "Generations", st);
                    break;
                case 2:
                    edit_optional_int(opts.tournament_size, "Tournament size", st);
                    break;
                case 3:
                    edit_optional_int(opts.elit_count, "Elit count", st);
                    break;
                case 4:
                    edit_optional_double(opts.crossover_prob, "Crossover prob", st);
                    break;
                case 5:
                    edit_optional_double(opts.mutation_prob, "Mutation prob", st);
                    break;
                case 6:
                    edit_optional_double(opts.hpwl_weight, "HPWL weight", st);
                    break;
                case 7:
                    edit_optional_double(opts.area_weight, "Area weight", st);
                    break;
                case 8:
                    if (!opts.selection)
                        opts.selection = core::SelectionMethod::TOURNAMENT;
                    else if (*opts.selection == core::SelectionMethod::TOURNAMENT)
                        opts.selection = core::SelectionMethod::ROULETTE;
                    else
                        opts.selection.reset();
                    st.status_note = "Selection method cycled";
                    break;
                case 9:
                    if (!opts.crossover)
                        opts.crossover = core::CrossoverType::ORDER_CROSSOVER;
                    else if (*opts.crossover == core::CrossoverType::ORDER_CROSSOVER)
                        opts.crossover = core::CrossoverType::PARTIALLY_MAPPED_CROSSOVER;
                    else
                        opts.crossover.reset();
                    st.status_note = "Crossover type cycled";
                    break;
                case 10:
                    if (!opts.rotation_allowed)
                        opts.rotation_allowed = true;
                    else if (*opts.rotation_allowed)
                        opts.rotation_allowed = false;
                    else
                        opts.rotation_allowed.reset();
                    st.status_note = "Rotation override cycled";
                    break;
                case 11: {
                    std::string raw = prompt_inline("OpenMP threads (0=auto)", std::to_string(opts.threads));
                    if (!raw.empty()) {
                        try {
                            size_t pos = 0;
                            int v = std::stoi(raw, &pos);
                            if (pos == raw.size() && v >= 0) {
                                opts.threads = v;
                                st.status_note = "Threads updated";
                            } else {
                                st.status_note = "Invalid threads count";
                            }
                        } catch (...) {
                            st.status_note = "Invalid threads count";
                        }
                    }
                    break;
                }
                case 12: {
                    std::string raw = prompt_inline("Dump history CSV path (empty=disable)", opts.dump_history_csv);
                    opts.dump_history_csv = raw;
                    st.status_note = raw.empty() ? "History CSV disabled" : "History CSV path updated";
                    break;
                }
                case 13:
                    st.screen = Screen::Main;
                    st.status_note = "Ready";
                    break;
                default:
                    break;
                }
            }
        }
    }

    return 0;
}

} // namespace cli

#else

namespace cli {

bool is_interactive_terminal()
{
    return false;
}

int run_interactive_tui(AppOptions&)
{
    return 0;
}

} // namespace cli

#endif
