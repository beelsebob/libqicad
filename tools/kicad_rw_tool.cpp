// kicad_rw_tool: validate or round-trip KiCad files.
//
//   kicad_rw_tool validate [--lenient] FILE|DIRECTORY...
//   kicad_rw_tool roundtrip [--lenient] INPUT OUTPUT
//
// FILE / INPUT / OUTPUT must end in .kicad_pro, .kicad_prl, .kicad_pcb, .kicad_mod, .kicad_sch,
// .kicad_sym, .kicad_dru, .kicad_wks, .kicad_jobset or .kicad_dbl, be named fp-lib-table or sym-lib-table, or be a
// directory: a design block if its name ends in .kicad_block, a design-block library if it ends in
// .kicad_blocks, a symbol library if it ends in .kicad_symdir, a footprint library otherwise.  A
// footprint file is round-tripped with its board-instance members; a footprint library's items are
// written in library context into OUTPUT (created if missing), leaving other files there alone.  A
// symbol library is written into OUTPUT (created if missing) member by member, leaving other files
// there alone.  A design block is written as OUTPUT (named after it); a design-block library's blocks
// are written into OUTPUT (created if missing), leaving other entries there alone.  A block with
// problems (lenient mode) is reported and not written.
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
                     "  kicad_rw_tool validate [--lenient] FILE|DIRECTORY...\n"
                     "  kicad_rw_tool roundtrip [--lenient] INPUT OUTPUT\n";
        return 2;
    }

    template <class T>
    void print_diagnostics(const fs::path& file, const kicad::ReadResult<T>& result) {
        for (const auto& diagnostic : result.diagnostics) {
            std::cerr << file.string() << ": warning: " << kicad::to_string(diagnostic.code) << ": " << diagnostic.message << '\n';
        }
    }

    /// Reads `input`; writes it to `output` when given.  Returns success.
    template <class Doc, class Reader, class Writer>
    bool process_file(const fs::path& input, const std::optional<fs::path>& output, const kicad::ReadOptions& options, Reader read, Writer write) {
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

    /// Reads the library at `input`; writes its items into `output` when given.
    /// Returns success: members that could not be read (lenient mode) are failures.
    bool process_library(const fs::path& input, const std::optional<fs::path>& output, const kicad::ReadOptions& options) {
        auto result = kicad::read_footprint_library(input, options);
        if (!result) {
            print_error(input, result.error());
            return false;
        }
        print_diagnostics(input, *result);
        bool ok = true;
        for (const auto& failure : result->value.failures()) {
            print_error(failure.path, failure.error);
            ok = false;
        }
        if (!output) {
            if (ok) {
                std::cout << input.string() << ": OK (" << result->value.items().size() << " item(s))";
                if (!result->diagnostics.empty()) {
                    std::cout << " (" << result->diagnostics.size() << " problem(s) skipped)";
                }
                std::cout << '\n';
            }
            return ok;
        }
        std::error_code ec;
        if (!fs::is_directory(*output, ec)) {
            if (auto created = kicad::create_footprint_library(*output); !created) {
                print_error(*output, created.error());
                return false;
            }
        }
        const kicad::WriteOptions write_options{.validation = options.validation};
        for (const auto& item : result->value.items()) {
            if (auto written = kicad::write_footprint_library_item(*output, item.name, item.file, write_options); !written) {
                print_error(*output, written.error());
                ok = false;
            }
        }
        if (ok) {
            std::cout << input.string() << " -> " << output->string() << '\n';
        }
        return ok;
    }

    /// Reads the symbol library directory at `input`; writes it to `output` when
    /// given.  Returns success: members that could not be read (lenient mode) are
    /// failures.
    bool process_symbol_directory(const fs::path& input, const std::optional<fs::path>& output, const kicad::ReadOptions& options) {
        auto result = kicad::read_symbol_library_directory(input, options);
        if (!result) {
            print_error(input, result.error());
            return false;
        }
        print_diagnostics(input, *result);
        bool ok = true;
        for (const auto& failure : result->value.failures()) {
            print_error(input / failure.file_name, failure.error);
            ok = false;
        }
        if (!output) {
            if (ok) {
                std::cout << input.string() << ": OK (" << result->value.symbol_names().size() << " symbol(s) in " << result->value.members().size()
                          << " member(s))";
                if (!result->diagnostics.empty()) {
                    std::cout << " (" << result->diagnostics.size() << " problem(s) skipped)";
                }
                std::cout << '\n';
            }
            return ok;
        }
        std::error_code ec;
        if (!fs::is_directory(*output, ec)) {
            if (auto created = kicad::create_symbol_library_directory(*output); !created) {
                print_error(*output, created.error());
                return false;
            }
        }
        const kicad::WriteOptions write_options{.validation = options.validation};
        if (auto written = kicad::write_symbol_library_directory(*output, result->value, write_options); !written) {
            print_error(*output, written.error());
            return false;
        }
        if (ok) {
            std::cout << input.string() << " -> " << output->string() << '\n';
        }
        return ok;
    }

    /// The name of a directory, even when the path ends in a separator.
    fs::path directory_name(const fs::path& path) {
        return path.has_filename() ? path.filename() : path.parent_path().filename();
    }

    /// Prints a block's problems.  Returns whether it had none.
    bool report_block(const kicad::design_block_library::Item& item) {
        for (const auto& problem : item.problems) {
            print_error(item.path, problem.error);
        }
        return item.problems.empty();
    }

    /// Reads the design block at `input`; writes it as `output` when given.
    bool process_design_block(const fs::path& input, const std::optional<fs::path>& output, const kicad::ReadOptions& options) {
        auto result = kicad::read_design_block(input, options);
        if (!result) {
            print_error(input, result.error());
            return false;
        }
        print_diagnostics(input, *result);
        if (!report_block(result->value)) {
            return false;
        }
        if (!output) {
            std::cout << input.string() << ": OK";
            if (!result->diagnostics.empty()) {
                std::cout << " (" << result->diagnostics.size() << " problem(s) skipped)";
            }
            std::cout << '\n';
            return true;
        }
        const std::string name = directory_name(*output).stem().string();
        const fs::path library = output->has_filename() ? output->parent_path() : output->parent_path().parent_path();
        const kicad::WriteOptions write_options{.validation = options.validation};
        if (auto written = kicad::write_design_block(library.empty() ? fs::path(".") : library, name, result->value.block, write_options); !written) {
            print_error(*output, written.error());
            return false;
        }
        std::cout << input.string() << " -> " << output->string() << '\n';
        return true;
    }

    /// Reads the design-block library at `input`; writes its blocks into `output`
    /// when given.  Returns success: blocks that could not be read, or only in
    /// part (lenient mode), are failures and are not written.
    bool process_design_block_library(const fs::path& input, const std::optional<fs::path>& output, const kicad::ReadOptions& options) {
        auto result = kicad::read_design_block_library(input, options);
        if (!result) {
            print_error(input, result.error());
            return false;
        }
        print_diagnostics(input, *result);
        for (const auto& warning : result->value.portability_warnings()) {
            std::cerr << input.string() << ": warning: " << kicad::to_string(warning.code) << ": " << warning.message << '\n';
        }
        bool ok = true;
        for (const auto& failure : result->value.failures()) {
            print_error(failure.path, failure.error);
            ok = false;
        }
        for (const auto& item : result->value.items()) {
            ok = report_block(item) && ok;
        }
        if (!output) {
            if (ok) {
                std::cout << input.string() << ": OK (" << result->value.items().size() << " design block(s))";
                if (!result->diagnostics.empty()) {
                    std::cout << " (" << result->diagnostics.size() << " problem(s) skipped)";
                }
                std::cout << '\n';
            }
            return ok;
        }
        std::error_code ec;
        if (!fs::is_directory(*output, ec)) {
            if (auto created = kicad::create_design_block_library(*output); !created) {
                print_error(*output, created.error());
                return false;
            }
        }
        const kicad::WriteOptions write_options{.validation = options.validation};
        for (const auto& item : result->value.items()) {
            if (!item.problems.empty()) {
                continue;
            }
            if (auto written = kicad::write_design_block(*output, item.name, item.block, write_options); !written) {
                print_error(*output, written.error());
                ok = false;
            }
        }
        if (ok) {
            std::cout << input.string() << " -> " << output->string() << '\n';
        }
        return ok;
    }

    bool handle(const fs::path& input, const std::optional<fs::path>& output, const kicad::ReadOptions& options) {
        if (std::error_code ec; fs::is_directory(input, ec)) {
            if (directory_name(input).extension() == kicad::design_block_suffix) {
                return process_design_block(input, output, options);
            }
            if (directory_name(input).extension() == kicad::design_block_library_suffix) {
                return process_design_block_library(input, output, options);
            }
            if (input.extension() == kicad::symbol_library_directory_suffix ||
                (!input.has_filename() && input.parent_path().extension() == kicad::symbol_library_directory_suffix)) {
                return process_symbol_directory(input, output, options);
            }
            return process_library(input, output, options);
        }
        if (const auto kind = kicad::library_table::kind_of(input)) {
            return process_file<kicad::LibraryTable>(
                input, output, options, [kind](const fs::path& p, const kicad::ReadOptions& o) { return kicad::read_library_table(p, *kind, o); },
                [](const fs::path& p, const kicad::LibraryTable& v, const kicad::WriteOptions& o) { return kicad::write_library_table(p, v, o); });
        }
        const auto extension = input.extension();
        if (extension == ".kicad_pro") {
            return process_file<kicad::Project>(
                input, output, options, [](const fs::path& p, const kicad::ReadOptions& o) { return kicad::read_project(p, o); },
                [](const fs::path& p, const kicad::Project& v, const kicad::WriteOptions& o) { return kicad::write_project(p, v, o); });
        }
        if (extension == ".kicad_prl") {
            return process_file<kicad::LocalState>(
                input, output, options, [](const fs::path& p, const kicad::ReadOptions& o) { return kicad::read_local_state(p, o); },
                [](const fs::path& p, const kicad::LocalState& v, const kicad::WriteOptions& o) { return kicad::write_local_state(p, v, o); });
        }
        if (extension == ".kicad_pcb") {
            return process_file<kicad::Board>(
                input, output, options, [](const fs::path& p, const kicad::ReadOptions& o) { return kicad::read_board(p, o); },
                [](const fs::path& p, const kicad::Board& v, const kicad::WriteOptions& o) { return kicad::write_board(p, v, o); });
        }
        if (extension == ".kicad_mod") {
            return process_file<kicad::FootprintFile>(
                input, output, options, [](const fs::path& p, const kicad::ReadOptions& o) { return kicad::read_footprint(p, o); },
                [](const fs::path& p, const kicad::FootprintFile& v, kicad::WriteOptions o) {
                    o.keep_board_instance_data = true;
                    return kicad::write_footprint(p, v, o);
                });
        }
        if (extension == ".kicad_sch") {
            return process_file<kicad::Schematic>(
                input, output, options, [](const fs::path& p, const kicad::ReadOptions& o) { return kicad::read_schematic(p, o); },
                [](const fs::path& p, const kicad::Schematic& v, const kicad::WriteOptions& o) { return kicad::write_schematic(p, v, o); });
        }
        if (extension == ".kicad_sym") {
            return process_file<kicad::SymbolLibrary>(
                input, output, options, [](const fs::path& p, const kicad::ReadOptions& o) { return kicad::read_symbol_library(p, o); },
                [](const fs::path& p, const kicad::SymbolLibrary& v, const kicad::WriteOptions& o) { return kicad::write_symbol_library(p, v, o); });
        }
        if (extension == ".kicad_dru") {
            return process_file<kicad::CustomRules>(
                input, output, options, [](const fs::path& p, const kicad::ReadOptions& o) { return kicad::read_custom_rules(p, o); },
                [](const fs::path& p, const kicad::CustomRules& v, const kicad::WriteOptions& o) { return kicad::write_custom_rules(p, v, o); });
        }
        if (extension == ".kicad_wks") {
            return process_file<kicad::Worksheet>(
                input, output, options, [](const fs::path& p, const kicad::ReadOptions& o) { return kicad::read_worksheet(p, o); },
                [](const fs::path& p, const kicad::Worksheet& v, const kicad::WriteOptions& o) { return kicad::write_worksheet(p, v, o); });
        }
        if (extension == ".kicad_jobset") {
            return process_file<kicad::Jobset>(
                input, output, options, [](const fs::path& p, const kicad::ReadOptions& o) { return kicad::read_jobset(p, o); },
                [](const fs::path& p, const kicad::Jobset& v, const kicad::WriteOptions& o) { return kicad::write_jobset(p, v, o); });
        }
        if (extension == ".kicad_dbl") {
            return process_file<kicad::DatabaseLibrary>(
                input, output, options, [](const fs::path& p, const kicad::ReadOptions& o) { return kicad::read_database_library(p, o); },
                [](const fs::path& p, const kicad::DatabaseLibrary& v, const kicad::WriteOptions& o) { return kicad::write_database_library(p, v, o); });
        }
        std::cerr << input.string()
                  << ": not a .kicad_pro, .kicad_prl, .kicad_pcb, .kicad_mod, .kicad_sch, .kicad_sym, .kicad_dru, "
                     ".kicad_wks, .kicad_jobset or .kicad_dbl file, "
                     "a library table (fp-lib-table, sym-lib-table) or a library directory\n";
        return false;
    }

}  // namespace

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
        if (directory_name(input).extension() != directory_name(output).extension() ||
            kicad::library_table::kind_of(input) != kicad::library_table::kind_of(output)) {
            std::cerr << "input and output must be files of the same type\n";
            return EXIT_FAILURE;
        }
        return handle(input, output, options) ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    return usage();
}
