// kicad_rw_tool: validate or round-trip KiCad files.
//
//   kicad_rw_tool validate [--lenient] FILE...
//   kicad_rw_tool roundtrip [--lenient] INPUT OUTPUT
//
// FILE / INPUT / OUTPUT must end in .kicad_pro, .kicad_prl, .kicad_pcb, .kicad_mod, .kicad_sch,
// .kicad_sym or .kicad_dru.  A footprint is round-tripped with its board-instance members.
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "kicad/kicad.hpp"

namespace {

namespace fs = std::filesystem;

void print_error(const fs::path& file, const kicad::Error& error) {
    // File-level errors already name the file in their message.
    const std::string name = file.string();
    if (error.message.find(name) == std::string::npos) {
        std::cerr << name << ": ";
    }
    std::cerr << kicad::to_string(error.code) << ": " << error.message << '\n';
}

int usage() {
    std::cerr << "usage:\n"
                 "  kicad_rw_tool validate [--lenient] FILE...\n"
                 "  kicad_rw_tool roundtrip [--lenient] INPUT OUTPUT\n";
    return 2;
}

template <class T>
void print_diagnostics(const fs::path& file, const kicad::ReadResult<T>& result) {
    for (const auto& diagnostic : result.diagnostics) {
        std::cerr << file.string() << ": warning: " << kicad::to_string(diagnostic.code) << ": "
                  << diagnostic.message << '\n';
    }
}

/// Reads `input`; writes it to `output` when given.  Returns success.
template <class Doc, class Reader, class Writer>
bool process_file(const fs::path& input, const std::optional<fs::path>& output, const kicad::ReadOptions& options,
                  Reader read, Writer write) {
    auto result = read(input, options);
    if (!result) {
        print_error(input, result.error());
        return false;
    }
    print_diagnostics(input, *result);
    if (!output) {
        std::cout << input.string() << ": OK";
        if (!result->diagnostics.empty()) {
            std::cout << " (" << result->diagnostics.size() << " problem(s) skipped)";
        }
        std::cout << '\n';
        return true;
    }
    const kicad::WriteOptions write_options{.validation = options.validation};
    if (auto written = write(*output, result->value, write_options); !written) {
        print_error(*output, written.error());
        return false;
    }
    std::cout << input.string() << " -> " << output->string() << '\n';
    return true;
}

bool handle(const fs::path& input, const std::optional<fs::path>& output, const kicad::ReadOptions& options) {
    const auto extension = input.extension();
    if (extension == ".kicad_pro") {
        return process_file<kicad::Project>(
            input, output, options,
            [](const fs::path& p, const kicad::ReadOptions& o) { return kicad::read_project(p, o); },
            [](const fs::path& p, const kicad::Project& v, const kicad::WriteOptions& o) {
                return kicad::write_project(p, v, o);
            });
    }
    if (extension == ".kicad_prl") {
        return process_file<kicad::LocalState>(
            input, output, options,
            [](const fs::path& p, const kicad::ReadOptions& o) { return kicad::read_local_state(p, o); },
            [](const fs::path& p, const kicad::LocalState& v, const kicad::WriteOptions& o) {
                return kicad::write_local_state(p, v, o);
            });
    }
    if (extension == ".kicad_pcb") {
        return process_file<kicad::Board>(
            input, output, options,
            [](const fs::path& p, const kicad::ReadOptions& o) { return kicad::read_board(p, o); },
            [](const fs::path& p, const kicad::Board& v, const kicad::WriteOptions& o) {
                return kicad::write_board(p, v, o);
            });
    }
    if (extension == ".kicad_mod") {
        return process_file<kicad::FootprintFile>(
            input, output, options,
            [](const fs::path& p, const kicad::ReadOptions& o) { return kicad::read_footprint(p, o); },
            [](const fs::path& p, const kicad::FootprintFile& v, kicad::WriteOptions o) {
                o.keep_board_instance_data = true;
                return kicad::write_footprint(p, v, o);
            });
    }
    if (extension == ".kicad_sch") {
        return process_file<kicad::Schematic>(
            input, output, options,
            [](const fs::path& p, const kicad::ReadOptions& o) { return kicad::read_schematic(p, o); },
            [](const fs::path& p, const kicad::Schematic& v, const kicad::WriteOptions& o) {
                return kicad::write_schematic(p, v, o);
            });
    }
    if (extension == ".kicad_sym") {
        return process_file<kicad::SymbolLibrary>(
            input, output, options,
            [](const fs::path& p, const kicad::ReadOptions& o) { return kicad::read_symbol_library(p, o); },
            [](const fs::path& p, const kicad::SymbolLibrary& v, const kicad::WriteOptions& o) {
                return kicad::write_symbol_library(p, v, o);
            });
    }
    if (extension == ".kicad_dru") {
        return process_file<kicad::CustomRules>(
            input, output, options,
            [](const fs::path& p, const kicad::ReadOptions& o) { return kicad::read_custom_rules(p, o); },
            [](const fs::path& p, const kicad::CustomRules& v, const kicad::WriteOptions& o) {
                return kicad::write_custom_rules(p, v, o);
            });
    }
    std::cerr << input.string()
              << ": not a .kicad_pro, .kicad_prl, .kicad_pcb, .kicad_mod, .kicad_sch, .kicad_sym or .kicad_dru file\n";
    return false;
}

} // namespace

int main(int argc, char* argv[]) {
    // argv is the one place a C pointer array is unavoidable; view it safely.
    const std::span<char*> raw_args(argv, static_cast<std::size_t>(argc));
    std::vector<std::string_view> args(raw_args.begin() + 1, raw_args.end());
    if (args.empty()) {
        return usage();
    }
    const std::string_view command = args.front();
    args.erase(args.begin());

    kicad::ReadOptions options;
    if (!args.empty() && args.front() == "--lenient") {
        options.validation = kicad::Validation::Lenient;
        args.erase(args.begin());
    }

    if (command == "validate" && !args.empty()) {
        bool ok = true;
        for (const auto arg : args) {
            ok = handle(fs::path(arg), std::nullopt, options) && ok;
        }
        return ok ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    if (command == "roundtrip" && args.size() == 2) {
        const fs::path input(args[0]);
        const fs::path output(args[1]);
        if (input.extension() != output.extension()) {
            std::cerr << "input and output must have the same extension\n";
            return EXIT_FAILURE;
        }
        return handle(input, output, options) ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    return usage();
}
