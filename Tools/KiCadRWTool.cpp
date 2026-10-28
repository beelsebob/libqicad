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

#include "KiCad/Board.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/CustomRules.hpp"
#include "KiCad/DatabaseLibrary.hpp"
#include "KiCad/DesignBlock.hpp"
#include "KiCad/DesignBlockLibrary.hpp"
#include "KiCad/DesignBlockLibrary/Members.hpp"
#include "KiCad/Footprint.hpp"
#include "KiCad/FootprintLibrary.hpp"
#include "KiCad/Jobset.hpp"
#include "KiCad/LibraryTable.hpp"
#include "KiCad/LibraryTable/Kind.hpp"
#include "KiCad/LocalState.hpp"
#include "KiCad/Project.hpp"
#include "KiCad/Schematic.hpp"
#include "KiCad/SymbolLibrary.hpp"
#include "KiCad/SymbolLibraryDirectory.hpp"
#include "KiCad/Worksheet.hpp"

namespace {

    namespace fs = std::filesystem;

    void printError(const fs::path& file, const kicad::Error& error) {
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
    void printDiagnostics(const fs::path& file, const kicad::ReadResult<T>& result) {
        for (const auto& diagnostic : result.diagnostics) {
            std::cerr << file.string() << ": warning: " << kicad::to_string(diagnostic.code) << ": " << diagnostic.message << '\n';
        }
    }

    /// Reads `input`; writes it to `output` when given.  Returns success.
    template <class Doc, class Reader, class Writer>
    bool processFile(const fs::path& input, const std::optional<fs::path>& output, const kicad::ReadOptions& options, Reader read, Writer write) {
        auto result = read(input, options);
        if (!result) {
            printError(input, result.error());
            return false;
        }
        printDiagnostics(input, *result);
        if (!output) {
            std::cout << input.string() << ": OK";
            if (!result->diagnostics.empty()) {
                std::cout << " (" << result->diagnostics.size() << " problem(s) skipped)";
            }
            std::cout << '\n';
            return true;
        }
        const kicad::WriteOptions writeOptions{.validation = options.validation};
        if (auto written = write(*output, result->value, writeOptions); !written) {
            printError(*output, written.error());
            return false;
        }
        std::cout << input.string() << " -> " << output->string() << '\n';
        return true;
    }

    /// Reads the library at `input`; writes its items into `output` when given.
    /// Returns success: members that could not be read (lenient mode) are failures.
    bool processLibrary(const fs::path& input, const std::optional<fs::path>& output, const kicad::ReadOptions& options) {
        auto result = kicad::FootprintLibrary::read(input, options);
        if (!result) {
            printError(input, result.error());
            return false;
        }
        printDiagnostics(input, *result);
        bool ok = true;
        for (const auto& failure : result->value.failures()) {
            printError(failure.path, failure.error);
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
            if (auto created = kicad::FootprintLibrary::create(*output); !created) {
                printError(*output, created.error());
                return false;
            }
        }
        const kicad::WriteOptions writeOptions{.validation = options.validation};
        for (const auto& item : result->value.items()) {
            if (auto written = kicad::Footprint(item.file).writeToLibrary(*output, item.name, writeOptions); !written) {
                printError(*output, written.error());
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
    bool processSymbolDirectory(const fs::path& input, const std::optional<fs::path>& output, const kicad::ReadOptions& options) {
        auto result = kicad::SymbolLibraryDirectory::read(input, options);
        if (!result) {
            printError(input, result.error());
            return false;
        }
        printDiagnostics(input, *result);
        bool ok = true;
        for (const auto& failure : result->value.failures()) {
            printError(input / failure.fileName, failure.error);
            ok = false;
        }
        if (!output) {
            if (ok) {
                std::cout << input.string() << ": OK (" << result->value.symbolNames().size() << " symbol(s) in " << result->value.members().size()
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
            if (auto created = kicad::SymbolLibraryDirectory::create(*output); !created) {
                printError(*output, created.error());
                return false;
            }
        }
        const kicad::WriteOptions writeOptions{.validation = options.validation};
        if (auto written = result->value.write(*output, writeOptions); !written) {
            printError(*output, written.error());
            return false;
        }
        if (ok) {
            std::cout << input.string() << " -> " << output->string() << '\n';
        }
        return ok;
    }

    /// The name of a directory, even when the path ends in a separator.
    fs::path directoryName(const fs::path& path) {
        return path.has_filename() ? path.filename() : path.parent_path().filename();
    }

    /// Prints a block's problems.  Returns whether it had none.
    bool reportBlock(const kicad::designBlockLibrary::Item& item) {
        for (const auto& problem : item.problems) {
            printError(item.path, problem.error);
        }
        return item.problems.empty();
    }

    /// Reads the design block at `input`; writes it as `output` when given.
    bool processDesignBlock(const fs::path& input, const std::optional<fs::path>& output, const kicad::ReadOptions& options) {
        auto result = kicad::DesignBlock::read(input, options);
        if (!result) {
            printError(input, result.error());
            return false;
        }
        printDiagnostics(input, *result);
        if (!reportBlock(result->value)) {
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
        const std::string name = directoryName(*output).stem().string();
        const fs::path library = output->has_filename() ? output->parent_path() : output->parent_path().parent_path();
        const kicad::WriteOptions writeOptions{.validation = options.validation};
        if (auto written = kicad::DesignBlock(result->value.block).writeToLibrary(library.empty() ? fs::path(".") : library, name, writeOptions); !written) {
            printError(*output, written.error());
            return false;
        }
        std::cout << input.string() << " -> " << output->string() << '\n';
        return true;
    }

    /// Reads the design-block library at `input`; writes its blocks into `output`
    /// when given.  Returns success: blocks that could not be read, or only in
    /// part (lenient mode), are failures and are not written.
    bool processDesignBlockLibrary(const fs::path& input, const std::optional<fs::path>& output, const kicad::ReadOptions& options) {
        auto result = kicad::DesignBlockLibrary::read(input, options);
        if (!result) {
            printError(input, result.error());
            return false;
        }
        printDiagnostics(input, *result);
        for (const auto& warning : result->value.portabilityWarnings()) {
            std::cerr << input.string() << ": warning: " << kicad::to_string(warning.code) << ": " << warning.message << '\n';
        }
        bool ok = true;
        for (const auto& failure : result->value.failures()) {
            printError(failure.path, failure.error);
            ok = false;
        }
        for (const auto& item : result->value.items()) {
            ok = reportBlock(item) && ok;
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
            if (auto created = kicad::DesignBlockLibrary::create(*output); !created) {
                printError(*output, created.error());
                return false;
            }
        }
        const kicad::WriteOptions writeOptions{.validation = options.validation};
        for (const auto& item : result->value.items()) {
            if (!item.problems.empty()) {
                continue;
            }
            if (auto written = kicad::DesignBlock(item.block).writeToLibrary(*output, item.name, writeOptions); !written) {
                printError(*output, written.error());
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
            if (directoryName(input).extension() == kicad::designBlockSuffix) {
                return processDesignBlock(input, output, options);
            }
            if (directoryName(input).extension() == kicad::designBlockLibrarySuffix) {
                return processDesignBlockLibrary(input, output, options);
            }
            if (input.extension() == kicad::symbolLibraryDirectorySuffix ||
                (!input.has_filename() && input.parent_path().extension() == kicad::symbolLibraryDirectorySuffix)) {
                return processSymbolDirectory(input, output, options);
            }
            return processLibrary(input, output, options);
        }
        if (const auto kind = kicad::libraryTable::kindOf(input)) {
            return processFile<kicad::LibraryTable>(
                input, output, options, [kind](const fs::path& p, const kicad::ReadOptions& o) { return kicad::LibraryTable::read(p, *kind, o); },
                [](const fs::path& p, const kicad::LibraryTable& v, const kicad::WriteOptions& o) { return v.write(p, o); });
        }
        const auto extension = input.extension();
        if (extension == ".kicad_pro") {
            return processFile<kicad::Project>(
                input, output, options, [](const fs::path& p, const kicad::ReadOptions& o) { return kicad::Project::read(p, o); },
                [](const fs::path& p, const kicad::Project& v, const kicad::WriteOptions& o) { return v.write(p, o); });
        }
        if (extension == ".kicad_prl") {
            return processFile<kicad::LocalState>(
                input, output, options, [](const fs::path& p, const kicad::ReadOptions& o) { return kicad::LocalState::read(p, o); },
                [](const fs::path& p, const kicad::LocalState& v, const kicad::WriteOptions& o) { return v.write(p, o); });
        }
        if (extension == ".kicad_pcb") {
            return processFile<kicad::Board>(
                input, output, options, [](const fs::path& p, const kicad::ReadOptions& o) { return kicad::Board::read(p, o); },
                [](const fs::path& p, const kicad::Board& v, const kicad::WriteOptions& o) { return v.write(p, o); });
        }
        if (extension == ".kicad_mod") {
            return processFile<kicad::Footprint>(
                input, output, options, [](const fs::path& p, const kicad::ReadOptions& o) { return kicad::Footprint::read(p, o); },
                [](const fs::path& p, const kicad::Footprint& v, kicad::WriteOptions o) {
                    o.keepBoardInstanceData = true;
                    return v.write(p, o);
                });
        }
        if (extension == ".kicad_sch") {
            return processFile<kicad::Schematic>(
                input, output, options, [](const fs::path& p, const kicad::ReadOptions& o) { return kicad::Schematic::read(p, o); },
                [](const fs::path& p, const kicad::Schematic& v, const kicad::WriteOptions& o) { return v.write(p, o); });
        }
        if (extension == ".kicad_sym") {
            return processFile<kicad::SymbolLibrary>(
                input, output, options, [](const fs::path& p, const kicad::ReadOptions& o) { return kicad::SymbolLibrary::read(p, o); },
                [](const fs::path& p, const kicad::SymbolLibrary& v, const kicad::WriteOptions& o) { return v.write(p, o); });
        }
        if (extension == ".kicad_dru") {
            return processFile<kicad::CustomRules>(
                input, output, options, [](const fs::path& p, const kicad::ReadOptions& o) { return kicad::CustomRules::read(p, o); },
                [](const fs::path& p, const kicad::CustomRules& v, const kicad::WriteOptions& o) { return v.write(p, o); });
        }
        if (extension == ".kicad_wks") {
            return processFile<kicad::Worksheet>(
                input, output, options, [](const fs::path& p, const kicad::ReadOptions& o) { return kicad::Worksheet::read(p, o); },
                [](const fs::path& p, const kicad::Worksheet& v, const kicad::WriteOptions& o) { return v.write(p, o); });
        }
        if (extension == ".kicad_jobset") {
            return processFile<kicad::Jobset>(
                input, output, options, [](const fs::path& p, const kicad::ReadOptions& o) { return kicad::Jobset::read(p, o); },
                [](const fs::path& p, const kicad::Jobset& v, const kicad::WriteOptions& o) { return v.write(p, o); });
        }
        if (extension == ".kicad_dbl") {
            return processFile<kicad::DatabaseLibrary>(
                input, output, options, [](const fs::path& p, const kicad::ReadOptions& o) { return kicad::DatabaseLibrary::read(p, o); },
                [](const fs::path& p, const kicad::DatabaseLibrary& v, const kicad::WriteOptions& o) { return v.write(p, o); });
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
    const std::span<char*> rawArgs(argv, static_cast<std::size_t>(argc));
    std::vector<std::string_view> args(rawArgs.begin() + 1, rawArgs.end());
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
        if (directoryName(input).extension() != directoryName(output).extension() ||
            kicad::libraryTable::kindOf(input) != kicad::libraryTable::kindOf(output)) {
            std::cerr << "input and output must be files of the same type\n";
            return EXIT_FAILURE;
        }
        return handle(input, output, options) ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    return usage();
}
