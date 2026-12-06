// kicad_rw_tool: validate or round-trip KiCad files, draw a board to PDF,
// PostScript, SVG or PNG, or check its design rules.
//
//   kicad_rw_tool [--timing] COMMAND ...
//
// where COMMAND is one of:
//
//   validate [--lenient] FILE|DIRECTORY...
//   roundtrip [--lenient] INPUT OUTPUT
//   exportPdf [--lenient] [--refill-zones] [--net-colours]
//             [--project FILE.kicad_pro] [--stylesheet FILE.json] BOARD.kicad_pcb OUTPUT.pdf
//   exportPdf [--lenient] [--project FILE.kicad_pro] [--stylesheet FILE.json]
//             SCHEMATIC.kicad_sch OUTPUT.pdf
//   exportPs [--lenient] [--refill-zones] [--net-colours]
//            [--project FILE.kicad_pro] [--stylesheet FILE.json] BOARD.kicad_pcb OUTPUT.ps
//   exportSvg [--lenient] [--refill-zones] [--net-colours]
//             [--project FILE.kicad_pro] [--stylesheet FILE.json] [--page N]
//             BOARD.kicad_pcb OUTPUT.svg
//   exportPng [--lenient] [--refill-zones] [--net-colours]
//             [--project FILE.kicad_pro] [--stylesheet FILE.json] [--page N] [--dpi DPI]
//             BOARD.kicad_pcb OUTPUT.png
//   drc [--lenient] [--refill-zones] [--json | --rpt] [--all] [--colour auto|always|never]
//       [--kicad-quirk NAME]... [--kicad-quirks]
//       [--project FILE.kicad_pro] [--rules FILE.kicad_dru] BOARD.kicad_pcb
//   erc [--lenient] [--json | --rpt | --rpt-json] [--units mm|in|mils] [--all]
//       [--colour auto|always|never] [--project FILE.kicad_pro]
//       [--sym-lib-table FILE] [--fp-lib-table FILE] [--var NAME=VALUE]... [--no-libraries]
//       SCHEMATIC.kicad_sch
//
// Progress, warnings and errors are logged on standard error, a line each
// giving the time, the level, the component (read, write, zones, export, drc or
// timing) and the message.
//
// `--timing`, an option of the tool that comes before the command, logs the
// wall-clock time each stage took as it ends (reading each file, filling zones,
// drawing and writing the drawing, checking design rules, writing each output),
// then the whole run's.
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
//
// `exportPdf` draws the zone fills cached in the file.  With `--refill-zones` it
// first refills every zone (Board::refillZones()), so the plot shows the
// fills this library makes rather than those cached in the file (hatched
// and thieving zones, which it does not fill yet, keep theirs), under
// the project (FILE.kicad_pro, else the board's namesake beside it, if there
// is one) and the custom rules beside the board (its namesake .kicad_dru, if
// there is one).  Drawing a board with and without it compares KiCad's
// fills with this library's.  It then writes the board's copper with
// Board::exportPdf: a white page for each copper layer, in stack order, at
// one scale across the pages, each layer filled in the plain copper colour,
// vias in it too, and non-plated holes in dark grey (plated holes show the
// page).
// `exportPdf` of a schematic draws its hierarchy, it the root, with
// Schematic::exportPdf: a page for each use of a sheet, in the stylesheet's
// schematic styles (the library's defaults without `--stylesheet`), under the
// project (FILE.kicad_pro, else the schematic's namesake beside it, if there
// is one).  `--refill-zones` and `--net-colours` do not apply.
// `exportPs` draws the same as PostScript with Board::exportPostScript.
// `exportSvg` draws page `--page` (from 0, default 0) of the same as an SVG
// with Board::exportSvg.
// `exportPng` draws the same, then renders one page of it with
// Board::exportPng: page `--page` (from 0, default 0) at `--dpi` dots per
// inch (default 300).
// `--stylesheet` draws in the styles of a stylesheet file (see
// Stylesheet.hpp) instead: its pages, layer groups, colours and drawing
// settings.  Zones it asks to be refilled are refilled as `--refill-zones`
// refills them, and it is read leniently under `--lenient`.
// `--net-colours` fills each part on a net, vias included, in that net's
// colour from the project's `net_colors`, else in its net class's
// `pcb_color`; a fully transparent colour counts as none (this tool's
// convention).  The project is FILE.kicad_pro, or the board's namesake
// beside it.  A net colour wins over a layer colour.
//
// `drc` checks the board's design rules and writes what it finds to standard
// output: errors first, then a summary saying how many of each there are and how
// many checks ran, as not all are implemented yet.  Violations of one check between
// the same nets are grouped, even just the one: a line with the file's name, the check
// and the nets, less the path they share, and then an indented line for each, by layer
// in the board's order and then by x and y, and a blank line after them.  Each gives its
// position to 0.01 mm, padded for
// any position on the board to line up, and its items by the last component of their
// nets, in the order of the nets above, then its layer, by the name the board's layer
// table gives it to show, F.Silkscreen for F.SilkS, say.  Text is quoted as it is
// drawn, its variables expanded, up to the end of its first line and twenty characters,
// with `...` if that leaves some out.  A clearance adds two lines
// under that, its figures, to two places or as many more as tell them apart, and what
// required it.  It
// checks under the project (FILE.kicad_pro, else the board's namesake beside it, if
// there is one) and the custom rules (FILE.kicad_dru, else the board's namesake).
// It measures the zone fills stored in the file, as KiCad's own check does, so the
// results compare with KiCad's; with `--refill-zones` it fills every zone first,
// and says so, as those results do not.  Violations at ignore severity, excluded
// ones and checks that did not run are only counted, unless `--all` lists them too.
// `--json` writes the whole report instead (see drc::encode()), with the board's
// path as `board`.  `--rpt` writes it as a report file in the form KiCad writes one
// (see drc::reportFile()), created at the local time, listing the checks the rules
// ignore; with `--all`, ignored and excluded violations too.
//
// `--kicad-quirk NAME` reproduces one of KiCad's defects that the check otherwise
// does not, so that its results compare with KiCad's (see drc::KiCadQuirk);
// `--kicad-quirks` reproduces all of them.  Their names: `courtyard-inset`.
//
// On a terminal, errors are labelled in red and warnings in yellow.  Net names are bold,
// on their colour from the project if they have one, and layer names bold, on the colour
// the default stylesheet draws them in, each as near as the terminal can show it (by
// COLORTERM and TERM), in black or white as reads better.  `--colour`
// says when: `auto`, the default, if standard output is a terminal, NO_COLOR is unset
// or empty and TERM is not "dumb"; `always`, whatever those say; or `never`.
//
// Its exit status is 0 if the board has no errors, 1 if it has, and 2 if it could not
// be checked.  Warnings, ignored and excluded violations do not make it fail.
//
// `erc` checks the electrical rules of the hierarchy with SCHEMATIC as its root,
// under the project (FILE.kicad_pro, else the schematic's namesake beside it), the
// annotation checks included, and writes what it finds to standard output: by sheet
// in page order, errors then warnings, a line each with the file's name, its label,
// its position to 0.01 mm, the sheet's path and the violation (erc::describe());
// then a summary as `drc`'s.  `--all` lists ignored and excluded violations, and
// the checks that could not run, too; `--json` writes the whole report instead (see
// erc::encode()), with the schematic's path as `schematic`.  `--rpt` writes it as a
// report file in the text form KiCad writes one (see erc::reportFile()), and
// `--rpt-json` in its JSON form (erc::reportJson()), each created at the local time,
// positioned in `--units` (millimetres unless asked), listing the checks the rules
// ignore; with `--all`, excluded violations too.  Its exit status is as `drc`'s.
//
// `erc` compares each placed symbol's embedded definition with its library's
// (lib_symbol_issues, lib_symbol_mismatch) and checks its variants' symbol
// overrides (variant_symbol_invalid, variant_symbol_incompatible), finding
// the libraries through the global symbol library table (`--sym-lib-table`,
// else `sym-lib-table` in KiCad's settings directory: KICAD_CONFIG_HOME/10.0,
// else the platform's) and the project's (`sym-lib-table` beside the
// project).  It looks footprints up likewise (footprint_link_issues,
// pin_map_bad_pad, pin_map_unmapped_pin) through `--fp-lib-table`, else the
// settings directory's `fp-lib-table`, and the project's.  Their paths expand
// KiCad's path variables (the process environment, `kicad_common.json` and the
// stock defaults, libraryPaths::pathVariables(), historical names falling back
// on current ones), then the project's text variables, then each `--var`;
// KIPRJMOD is the project's directory.
// `--no-libraries` reads no table, and so does not run those checks.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <format>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "KiCad/Board.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/CustomRules.hpp"
#include "KiCad/DatabaseLibrary.hpp"
#include "KiCad/DesignBlock.hpp"
#include "KiCad/DesignBlockLibrary.hpp"
#include "KiCad/DesignBlockLibrary/Members.hpp"
#include "KiCad/DesignRules.hpp"
#include "KiCad/ElectricalRules.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Footprint.hpp"
#include "KiCad/FootprintLibraries.hpp"
#include "KiCad/FootprintLibrary.hpp"
#include "KiCad/Jobset.hpp"
#include "KiCad/LibraryPaths.hpp"
#include "KiCad/LibraryTable.hpp"
#include "KiCad/LibraryTable/Kind.hpp"
#include "KiCad/LocalState.hpp"
#include "KiCad/Project.hpp"
#include "KiCad/Schematic.hpp"
#include "KiCad/SymbolLibraries.hpp"
#include "KiCad/SymbolLibrary.hpp"
#include "KiCad/Stylesheet.hpp"
#include "KiCad/SymbolLibraryDirectory.hpp"
#include "KiCad/Worksheet.hpp"

#include "Detail/Copper.hpp"
#include "Detail/Logger.hpp"

namespace {

    namespace fs = std::filesystem;
    using kicad::detail::Logger;

    const Logger readLogger("read");
    const Logger writeLogger("write");
    const Logger zonesLogger("zones");
    const Logger exportLogger("export");
    const Logger drcLogger("drc");
    const Logger ercLogger("erc");
    const Logger timingLogger("timing");

    /// Whether to report how long each stage takes (`--timing`).
    bool reportTimings = false;

    /// Times a stage from its construction until it stops, at the latest when
    /// it is destroyed, and then reports the stage under `--timing`.
    class StageTimer {
    public:
        explicit StageTimer(std::string stage) : _stage(std::move(stage)) {}
        StageTimer(const StageTimer&) = delete;
        StageTimer& operator=(const StageTimer&) = delete;
        ~StageTimer() { stop(); }

        /// Ends the stage, if it has not ended, and reports it.
        void stop() {
            if (_stopped) {
                return;
            }
            _stopped = true;
            if (reportTimings) {
                const std::chrono::duration<double, std::milli> elapsed = std::chrono::steady_clock::now() - _start;
                timingLogger.info("{:10.1f} ms  {}", elapsed.count(), _stage);
            }
        }

    private:
        std::string _stage;
        std::chrono::steady_clock::time_point _start = std::chrono::steady_clock::now();
        bool _stopped = false;
    };

    /// `run()`'s result, the time it took reported as `stage`.
    template <class Run>
    decltype(auto) timed(std::string stage, Run&& run) {
        const StageTimer timer(std::move(stage));
        return std::forward<Run>(run)();
    }

    /// Logs `error`, about `file`, from `logger`.
    void logError(const Logger& logger, const fs::path& file, const kicad::Error& error) {
        // File-level errors already name the file in their message.
        const std::string name = file.string();
        if (error.message.find(name) == std::string::npos) {
            logger.error("{}: {}: {}", name, kicad::to_string(error.code), error.message);
        } else {
            logger.error("{}: {}", kicad::to_string(error.code), error.message);
        }
    }

    /// What follows "OK" when `problems` problems were skipped.
    std::string skipped(std::size_t problems) {
        return problems == 0 ? std::string() : std::format(" ({} problem(s) skipped)", problems);
    }

    int usage() {
        std::cerr << "usage: kicad_rw_tool [--timing] COMMAND ...\n"
                     "commands:\n"
                     "  validate [--lenient] FILE|DIRECTORY...\n"
                     "  roundtrip [--lenient] INPUT OUTPUT\n"
                     "  exportPdf [--lenient] [--refill-zones] [--net-colours]\n"
                     "            [--project FILE.kicad_pro] [--stylesheet FILE.json] BOARD.kicad_pcb OUTPUT.pdf\n"
                     "  exportPdf [--lenient] [--project FILE.kicad_pro] [--stylesheet FILE.json]\n"
                     "            SCHEMATIC.kicad_sch OUTPUT.pdf\n"
                     "  exportPs [--lenient] [--refill-zones] [--net-colours]\n"
                     "           [--project FILE.kicad_pro] [--stylesheet FILE.json] BOARD.kicad_pcb OUTPUT.ps\n"
                     "  exportSvg [--lenient] [--refill-zones] [--net-colours]\n"
                     "            [--project FILE.kicad_pro] [--stylesheet FILE.json] [--page N]\n"
                     "            BOARD.kicad_pcb OUTPUT.svg\n"
                     "  exportPng [--lenient] [--refill-zones] [--net-colours]\n"
                     "            [--project FILE.kicad_pro] [--stylesheet FILE.json] [--page N] [--dpi DPI]\n"
                     "            BOARD.kicad_pcb OUTPUT.png\n"
                     "  drc [--lenient] [--refill-zones] [--json | --rpt] [--all] [--colour auto|always|never]\n"
                     "      [--kicad-quirk NAME]... [--kicad-quirks]\n"
                     "      [--project FILE.kicad_pro] [--rules FILE.kicad_dru] BOARD.kicad_pcb\n"
                     "  erc [--lenient] [--json | --rpt | --rpt-json] [--units mm|in|mils] [--all]\n"
                     "      [--colour auto|always|never] [--project FILE.kicad_pro]\n"
                     "      [--sym-lib-table FILE] [--fp-lib-table FILE] [--var NAME=VALUE]... [--no-libraries]\n"
                     "      SCHEMATIC.kicad_sch\n";
        return 2;
    }

    template <class T>
    void logDiagnostics(const fs::path& file, const kicad::ReadResult<T>& result) {
        for (const auto& diagnostic : result.diagnostics) {
            readLogger.warning("{}: {}: {}", file.string(), kicad::to_string(diagnostic.code), diagnostic.message);
        }
    }

    /// Reads `input`; writes it to `output` when given.  Returns success.
    template <class Doc, class Reader, class Writer>
    bool processFile(const fs::path& input, const std::optional<fs::path>& output, const kicad::ReadOptions& options, Reader read, Writer write) {
        auto result = timed("read " + input.string(), [&] { return read(input, options); });
        if (!result) {
            logError(readLogger, input, result.error());
            return false;
        }
        logDiagnostics(input, *result);
        if (!output) {
            readLogger.info("{}: OK{}", input.string(), skipped(result->diagnostics.size()));
            return true;
        }
        const kicad::WriteOptions writeOptions{.validation = options.validation};
        if (auto written = timed("write " + output->string(), [&] { return write(*output, result->value, writeOptions); }); !written) {
            logError(writeLogger, *output, written.error());
            return false;
        }
        writeLogger.info("{} -> {}", input.string(), output->string());
        return true;
    }

    /// Reads the library at `input`; writes its items into `output` when given.
    /// Returns success: members that could not be read (lenient mode) are failures.
    bool processLibrary(const fs::path& input, const std::optional<fs::path>& output, const kicad::ReadOptions& options) {
        auto result = timed("read " + input.string(), [&] { return kicad::FootprintLibrary::read(input, options); });
        if (!result) {
            logError(readLogger, input, result.error());
            return false;
        }
        logDiagnostics(input, *result);
        bool ok = true;
        for (const auto& failure : result->value.failures()) {
            logError(readLogger, failure.path, failure.error);
            ok = false;
        }
        if (!output) {
            if (ok) {
                readLogger.info("{}: OK ({} item(s)){}", input.string(), result->value.items().size(), skipped(result->diagnostics.size()));
            }
            return ok;
        }
        StageTimer writing("write " + output->string());
        std::error_code ec;
        if (!fs::is_directory(*output, ec)) {
            if (auto created = kicad::FootprintLibrary::create(*output); !created) {
                logError(writeLogger, *output, created.error());
                return false;
            }
        }
        const kicad::WriteOptions writeOptions{.validation = options.validation};
        for (const auto& item : result->value.items()) {
            if (auto written = kicad::Footprint(item.file).writeToLibrary(*output, item.name, writeOptions); !written) {
                logError(writeLogger, *output, written.error());
                ok = false;
            }
        }
        writing.stop();
        if (ok) {
            writeLogger.info("{} -> {}", input.string(), output->string());
        }
        return ok;
    }

    /// Reads the symbol library directory at `input`; writes it to `output` when
    /// given.  Returns success: members that could not be read (lenient mode) are
    /// failures.
    bool processSymbolDirectory(const fs::path& input, const std::optional<fs::path>& output, const kicad::ReadOptions& options) {
        auto result = timed("read " + input.string(), [&] { return kicad::SymbolLibraryDirectory::read(input, options); });
        if (!result) {
            logError(readLogger, input, result.error());
            return false;
        }
        logDiagnostics(input, *result);
        bool ok = true;
        for (const auto& failure : result->value.failures()) {
            logError(readLogger, input / failure.fileName, failure.error);
            ok = false;
        }
        if (!output) {
            if (ok) {
                readLogger.info("{}: OK ({} symbol(s) in {} member(s)){}", input.string(), result->value.symbolNames().size(), result->value.members().size(),
                                skipped(result->diagnostics.size()));
            }
            return ok;
        }
        StageTimer writing("write " + output->string());
        std::error_code ec;
        if (!fs::is_directory(*output, ec)) {
            if (auto created = kicad::SymbolLibraryDirectory::create(*output); !created) {
                logError(writeLogger, *output, created.error());
                return false;
            }
        }
        const kicad::WriteOptions writeOptions{.validation = options.validation};
        if (auto written = result->value.write(*output, writeOptions); !written) {
            logError(writeLogger, *output, written.error());
            return false;
        }
        writing.stop();
        if (ok) {
            writeLogger.info("{} -> {}", input.string(), output->string());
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
            logError(readLogger, item.path, problem.error);
        }
        return item.problems.empty();
    }

    /// Reads the design block at `input`; writes it as `output` when given.
    bool processDesignBlock(const fs::path& input, const std::optional<fs::path>& output, const kicad::ReadOptions& options) {
        auto result = timed("read " + input.string(), [&] { return kicad::DesignBlock::read(input, options); });
        if (!result) {
            logError(readLogger, input, result.error());
            return false;
        }
        logDiagnostics(input, *result);
        if (!reportBlock(result->value)) {
            return false;
        }
        if (!output) {
            readLogger.info("{}: OK{}", input.string(), skipped(result->diagnostics.size()));
            return true;
        }
        const std::string name = directoryName(*output).stem().string();
        const fs::path library = output->has_filename() ? output->parent_path() : output->parent_path().parent_path();
        const kicad::WriteOptions writeOptions{.validation = options.validation};
        if (auto written = timed("write " + output->string(),
                                 [&] { return kicad::DesignBlock(result->value.block).writeToLibrary(library.empty() ? fs::path(".") : library, name, writeOptions); });
            !written) {
            logError(writeLogger, *output, written.error());
            return false;
        }
        writeLogger.info("{} -> {}", input.string(), output->string());
        return true;
    }

    /// Reads the design-block library at `input`; writes its blocks into `output`
    /// when given.  Returns success: blocks that could not be read, or only in
    /// part (lenient mode), are failures and are not written.
    bool processDesignBlockLibrary(const fs::path& input, const std::optional<fs::path>& output, const kicad::ReadOptions& options) {
        auto result = timed("read " + input.string(), [&] { return kicad::DesignBlockLibrary::read(input, options); });
        if (!result) {
            logError(readLogger, input, result.error());
            return false;
        }
        logDiagnostics(input, *result);
        for (const auto& warning : result->value.portabilityWarnings()) {
            readLogger.warning("{}: {}: {}", input.string(), kicad::to_string(warning.code), warning.message);
        }
        bool ok = true;
        for (const auto& failure : result->value.failures()) {
            logError(readLogger, failure.path, failure.error);
            ok = false;
        }
        for (const auto& item : result->value.items()) {
            ok = reportBlock(item) && ok;
        }
        if (!output) {
            if (ok) {
                readLogger.info("{}: OK ({} design block(s)){}", input.string(), result->value.items().size(), skipped(result->diagnostics.size()));
            }
            return ok;
        }
        StageTimer writing("write " + output->string());
        std::error_code ec;
        if (!fs::is_directory(*output, ec)) {
            if (auto created = kicad::DesignBlockLibrary::create(*output); !created) {
                logError(writeLogger, *output, created.error());
                return false;
            }
        }
        const kicad::WriteOptions writeOptions{.validation = options.validation};
        for (const auto& item : result->value.items()) {
            if (!item.problems.empty()) {
                continue;
            }
            if (auto written = kicad::DesignBlock(item.block).writeToLibrary(*output, item.name, writeOptions); !written) {
                logError(writeLogger, *output, written.error());
                ok = false;
            }
        }
        writing.stop();
        if (ok) {
            writeLogger.info("{} -> {}", input.string(), output->string());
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
        readLogger.error(
            "{}: not a .kicad_pro, .kicad_prl, .kicad_pcb, .kicad_mod, .kicad_sch, .kicad_sym, .kicad_dru, .kicad_wks, .kicad_jobset or .kicad_dbl file, "
            "a library table (fp-lib-table, sym-lib-table) or a library directory",
            input.string());
        return false;
    }

    /// How the export commands draw the board.
    struct DrawingOptions {
        enum class Format { Pdf, PostScript, Svg, Png };
        Format format = Format::Pdf;
        bool nets = false;
        std::optional<fs::path> project;  ///< Else the board's namesake.
        std::optional<fs::path> stylesheet;  ///< Else this tool's own styles.
        std::size_t page = 0;  ///< For SVG and PNG: the page drawn.
        double dotsPerInch = 300;  ///< For PNG: its resolution.
    };

    /// The plain copper colour.
    const kicad::Color4f copperColour(184, 115, 51, 1.0f);

    /// The colour non-plated holes are filled in.
    const kicad::Color4f holeColour(64, 64, 64, 1.0f);

    /// Refills every zone of `board` under `environment` and `rules`, and
    /// writes the new fills back.  Returns success.
    bool refillZones(kicad::Board& board, const kicad::Environment& environment, const kicad::CustomRules* rules, const fs::path& input) {
        // The zones refilled: all but rule areas.
        std::size_t expected = 0;
        for (const auto& zone : board.zones()) {
            if (!zone.keepout && !(zone.placement && zone.placement->enabled)) {
                ++expected;
            }
        }
        if (expected == 0) {
            return true;
        }
        // The fill runs on another thread; what it reports to is kept alive
        // by the completion as long as it needs it.
        struct Collected {
            std::mutex mutex;
            std::condition_variable changed;
            std::vector<kicad::board::ZoneFillResult> results;
            std::optional<kicad::Error> failure;
        };
        StageTimer filling("fill zones");
        auto collected = std::make_shared<Collected>();
        board.refillZones(environment, rules, [collected](kicad::Result<kicad::board::ZoneFillResult> result) {
            const std::lock_guard lock(collected->mutex);
            if (result) {
                collected->results.push_back(std::move(*result));
            } else {
                collected->failure = std::move(result.error());
            }
            collected->changed.notify_all();
        });
        std::vector<kicad::board::ZoneFillResult> results;
        {
            std::unique_lock lock(collected->mutex);
            collected->changed.wait(lock, [&] { return collected->results.size() == expected || collected->failure; });
            if (collected->failure) {
                logError(zonesLogger, input, *collected->failure);
                return false;
            }
            results = std::move(collected->results);
        }
        filling.stop();
        StageTimer applying("apply zone fills");
        std::size_t kept = 0;
        for (const auto& result : results) {
            if (auto applied = board.applyZoneFill(result); !applied) {
                logError(zonesLogger, input, applied.error());
                return false;
            }
            kept += result.regenerated ? 0 : 1;
        }
        applying.stop();
        if (kept > 0) {
            zonesLogger.info("{}: refilled {} zone(s), kept the cached fill of {} hatched or thieving zone(s)", input.string(), results.size() - kept, kept);
        } else {
            zonesLogger.info("{}: refilled {} zone(s)", input.string(), results.size());
        }
        return true;
    }

    /// What a board is drawn or checked under.
    struct BoardFiles {
        std::optional<kicad::Project> project;
        fs::path projectPath;
        std::optional<kicad::CustomRules> rules;
    };

    /// Reads the project and custom rules of the board at `input`: those named, else
    /// its namesakes beside it, if there are any, or as to the project, if
    /// `needsProject`, failing without one.  None on failure, which has been logged.
    std::optional<BoardFiles> readBoardFiles(const fs::path& input, const kicad::ReadOptions& options, const std::optional<fs::path>& namedProject,
                                             const std::optional<fs::path>& namedRules, bool needsProject) {
        BoardFiles out;
        out.projectPath = namedProject.value_or(fs::path(input).replace_extension(".kicad_pro"));
        if (namedProject || needsProject || fs::exists(out.projectPath)) {
            auto read = timed("read " + out.projectPath.string(), [&] { return kicad::Project::read(out.projectPath, options); });
            if (!read) {
                logError(readLogger, out.projectPath, read.error());
                return std::nullopt;
            }
            logDiagnostics(out.projectPath, *read);
            out.project = std::move(read->value);
        }
        const fs::path rulesPath = namedRules.value_or(fs::path(input).replace_extension(".kicad_dru"));
        if (namedRules || fs::exists(rulesPath)) {
            auto read = timed("read " + rulesPath.string(), [&] { return kicad::CustomRules::read(rulesPath, options); });
            if (!read) {
                logError(readLogger, rulesPath, read.error());
                return std::nullopt;
            }
            logDiagnostics(rulesPath, *read);
            out.rules = std::move(read->value);
        }
        return out;
    }

    /// Reads the board at `input`, refills its zones if `refill`, and writes
    /// it, a layer group a page, to `output` as `colours` asks: as a PDF, or
    /// one page as a PNG.  Returns success.
    bool exportBoard(const fs::path& input, const fs::path& output, const kicad::ReadOptions& options, bool refill,
                     const DrawingOptions& colours) {
        auto result = timed("read " + input.string(), [&] { return kicad::Board::read(input, options); });
        if (!result) {
            logError(readLogger, input, result.error());
            return false;
        }
        logDiagnostics(input, *result);
        kicad::Board board = std::move(result->value);

        // The project, which net colours need and zone fills use when there is one,
        // and the custom rules beside the board.
        auto files = readBoardFiles(input, options, colours.project, std::nullopt, colours.nets);
        if (!files) {
            return false;
        }
        std::optional<kicad::Project>& project = files->project;
        const fs::path& projectPath = files->projectPath;
        std::optional<kicad::CustomRules>& rules = files->rules;

        kicad::Environment environment;
        environment.board = &board;
        environment.boardPath = input;
        if (project) {
            environment.project = &*project;
            environment.projectPath = projectPath;
        }

        // The stylesheet: the one named, else white pages with each copper
        // layer in the plain copper colour.
        kicad::Stylesheet& stylesheet = environment.stylesheet;
        const auto solid = [](const kicad::Color4f& colour) { return kicad::ItemStyle{colour, 0.0, kicad::board::FillType::Solid}; };
        if (colours.stylesheet) {
            auto read = timed("read " + colours.stylesheet->string(), [&] { return kicad::Stylesheet::read(*colours.stylesheet, options); });
            if (!read) {
                logError(readLogger, *colours.stylesheet, read.error());
                return false;
            }
            logDiagnostics(*colours.stylesheet, *read);
            stylesheet = std::move(read->value);
        } else {
            stylesheet.pcb.background = solid(kicad::Color4f(255, 255, 255, 1.0f));
            stylesheet.pcb.via = solid(copperColour);
            stylesheet.pcb.nonPlatedHole = solid(holeColour);
        }
        // Zones are refilled here, under the custom rules, rather than by
        // the export, which has none.
        if ((refill || stylesheet.pcb.drawing.refillZones) && !refillZones(board, environment, rules ? &*rules : nullptr, input)) {
            return false;
        }
        stylesheet.pcb.drawing.refillZones = false;
        stylesheet.pcb.drawing.netColours = stylesheet.pcb.drawing.netColours || colours.nets;

        // Without a stylesheet, each copper layer in the plain copper colour.
        std::size_t copperLayers = 0;
        for (const auto& definition : board.layers()) {
            if (!definition.name.ends_with(".Cu")) {
                continue;
            }
            if (!colours.stylesheet) {
                stylesheet.pcb.layers[definition.name] = solid(copperColour);
            }
            ++copperLayers;
        }
        if (copperLayers == 0) {
            exportLogger.error("{}: the board has no copper layers", input.string());
            return false;
        }

        const std::size_t pages = stylesheet.pcb.drawing.layers.empty() ? copperLayers : stylesheet.pcb.drawing.layers.size();
        using Format = DrawingOptions::Format;
        if (colours.format == Format::Png) {
            auto written = timed("draw, render and write " + output.string(),
                                 [&] { return board.exportPng(output, environment, colours.page, colours.dotsPerInch); });
            if (!written) {
                logError(writeLogger, output, written.error());
                return false;
            }
            writeLogger.info("{} -> {} (page {} of {} at {} dpi)", input.string(), output.string(), colours.page, pages, colours.dotsPerInch);
            return true;
        }
        if (colours.format == Format::Svg) {
            auto written = timed("draw and write " + output.string(), [&] { return board.exportSvg(output, environment, colours.page); });
            if (!written) {
                logError(writeLogger, output, written.error());
                return false;
            }
            writeLogger.info("{} -> {} (page {} of {})", input.string(), output.string(), colours.page, pages);
            return true;
        }
        auto written = timed("draw and write " + output.string(), [&] {
            return colours.format == Format::PostScript ? board.exportPostScript(output, environment) : board.exportPdf(output, environment);
        });
        if (!written) {
            logError(writeLogger, output, written.error());
            return false;
        }
        writeLogger.info("{} -> {} ({} page(s))", input.string(), output.string(), pages);
        return true;
    }

    /// Reads the schematic at `input` and writes its hierarchy to `output` as a
    /// PDF, a page for each use of a sheet.  Returns success.
    bool exportSchematic(const fs::path& input, const fs::path& output, const kicad::ReadOptions& options, const DrawingOptions& colours) {
        auto files = readBoardFiles(input, options, colours.project, std::nullopt, false);
        if (!files) {
            return false;
        }
        // Sheet files are found from the project's directory, and instances looked
        // up under its name, so the namesake stands in when there is no project file.
        kicad::ReadOptions schematicOptions = options;
        schematicOptions.projectName = files->projectPath.stem().string();
        auto result = timed("read " + input.string(), [&] { return kicad::Schematic::read(input, schematicOptions); });
        if (!result) {
            logError(readLogger, input, result.error());
            return false;
        }
        logDiagnostics(input, *result);
        const kicad::Schematic schematic = std::move(result->value);

        kicad::Environment environment;
        environment.projectPath = files->projectPath;
        if (files->project) {
            environment.project = &*files->project;
        }
        if (colours.stylesheet) {
            auto read = timed("read " + colours.stylesheet->string(), [&] { return kicad::Stylesheet::read(*colours.stylesheet, options); });
            if (!read) {
                logError(readLogger, *colours.stylesheet, read.error());
                return false;
            }
            logDiagnostics(*colours.stylesheet, *read);
            environment.stylesheet = std::move(read->value);
        }
        environment.schematic = &schematic;
        environment.schematicPath = input;

        auto written = timed("draw and write " + output.string(), [&] { return schematic.exportPdf(output, environment); });
        if (!written) {
            logError(writeLogger, output, written.error());
            return false;
        }
        writeLogger.info("{} -> {}", input.string(), output.string());
        return true;
    }

    /// How `drc` and `erc` check and report.
    struct CheckOptions {
        bool refill = false;
        bool json = false;
        bool rpt = false;
        bool rptJson = false;  ///< `erc`'s only.
        kicad::erc::ReportUnits units = kicad::erc::ReportUnits::Millimetres;
        bool all = false;
        kicad::detail::logging::Colour colour = kicad::detail::logging::Colour::Automatic;
        std::optional<fs::path> project;  ///< Else the board's namesake.
        std::optional<fs::path> rules;    ///< Else the board's namesake.
        /// KiCad's defects to reproduce.
        std::set<kicad::drc::KiCadQuirk> kicadQuirks;
        /// `erc`'s: whether to find symbols' libraries, the global symbol
        /// library table (else the settings directory's) and the path
        /// variables that win over all others.
        bool libraries = true;
        std::optional<fs::path> symbolLibraryTable;
        std::optional<fs::path> footprintLibraryTable;
        kicad::StringMap variables;
    };

    /// The libraries of `kind` (SymbolLibraries or FootprintLibraries) `erc`
    /// looks placed symbols' library IDs up in, as `asked` finds them for the
    /// project at `projectPath`, with `table` as the global table if given (see
    /// the header comment).  None if no table could be resolved, which has
    /// been logged.
    template <class Libraries>
    std::shared_ptr<const Libraries> openLibraries(kicad::libraryTable::Kind kind, const fs::path& projectPath, const kicad::Project* project,
                                                   const CheckOptions& asked, const std::optional<fs::path>& table) {
        namespace paths = kicad::libraryPaths;
        const std::string fileName(kicad::libraryTable::fileName(kind));
        std::vector<kicad::Error> warnings;
        paths::VariableOptions about;
        kicad::StringMap variables = paths::pathVariables(about, &warnings);
        for (const auto& warning : warnings) {
            readLogger.warning("{}: {}", kicad::to_string(warning.code), warning.message);
        }
        // KIPRJMOD is the project's directory, whatever the process
        // environment says; the project's text variables come before both.
        std::error_code error;
        const fs::path directory = fs::absolute(projectPath, error).parent_path();
        variables["KIPRJMOD"] = directory.generic_string();
        if (project && project->textVariables()) {
            for (const auto& [name, value] : *project->textVariables()) {
                variables[name] = value;
            }
        }
        for (const auto& [name, value] : asked.variables) {
            variables[name] = value;
        }
        std::optional<fs::path> global = table;
        if (!global && about.settingsDirectory) {
            global = *about.settingsDirectory / fileName;
        }
        std::optional<fs::path> local = directory / fileName;
        if (!fs::exists(*local, error)) {
            local.reset();
        }
        kicad::libraryTable::ResolveOptions resolving;
        resolving.validation = kicad::Validation::Lenient;
        resolving.variables = std::move(variables);
        resolving.useEnvironment = true;
        resolving.fallbackName = paths::historicalAlias;
        auto opened = timed(kind == kicad::libraryTable::Kind::Symbol ? "read symbol library tables" : "read footprint library tables", [&] { return Libraries::open(global, local, resolving); });
        const fs::path named = local.value_or(global.value_or(fs::path(fileName)));
        if (!opened) {
            logError(readLogger, named, opened.error());
            return nullptr;
        }
        logDiagnostics(named, *opened);
        return opened->value;
    }

    /// `drc`'s exit statuses.
    constexpr int boardClean = 0;
    constexpr int boardHasErrors = 1;
    constexpr int couldNotCheck = 2;

    /// The local time now, to the second, as `2026-11-04T02:58:57`.
    std::string localTimeNow() {
        const std::time_t now = std::time(nullptr);
        std::tm local{};
        localtime_r(&now, &local);
        std::array<char, 32> text{};
        return std::string(text.data(), std::strftime(text.data(), text.size(), "%Y-%m-%dT%H:%M:%S", &local));
    }

    /// A position along one axis, to the 10 µm that matters to someone looking for it.
    std::string shownCoordinate(double value) {
        const std::string out = std::format("{:.2f}", value);
        return out == "-0.00" ? "0.00" : out;
    }

    /// How wide positions show along each axis, for them all to line up.
    struct PositionWidths {
        std::size_t x = 0;
        std::size_t y = 0;
    };

    /// Enough for anywhere on `board`, and for anything in `report` off it.
    PositionWidths positionWidths(const kicad::Board& board, const kicad::drc::Report& report) {
        PositionWidths out;
        const auto reach = [&](const kicad::Point2d& point) {
            out.x = std::max(out.x, shownCoordinate(point.x()).size());
            out.y = std::max(out.y, shownCoordinate(point.y()).size());
        };
        if (const kicad::geo::BRep2d outline = kicad::detail::boardRegion(board); !outline.loops.empty()) {
            const kicad::geo::Box2d box = outline.boundingBox();
            reach(box.min());
            reach(box.max());
        }
        for (const auto& violation : report.violations) {
            for (const auto& location : violation.locations) {
                reach(location.point);
            }
        }
        return out;
    }

    /// What a violation is listed as, those listed first being the least.
    enum class Listing {
        Error,
        Warning,
        Ignored,
        Excluded
    };

    Listing listingOf(const kicad::drc::Violation& violation) {
        if (violation.exclusion) {
            return Listing::Excluded;
        }
        return violation.severity == kicad::Severity::Error     ? Listing::Error
               : violation.severity == kicad::Severity::Warning ? Listing::Warning
                                                                : Listing::Ignored;
    }

    /// How many colours standard output can show.
    enum class ColourDepth {
        None,
        Basic,
        Palette,
        Full
    };

    /// What the terminal says it can show: at the least, the basic colours.
    ColourDepth terminalDepth() {
        const char* colourTerm = std::getenv("COLORTERM");
        const std::string_view colours = colourTerm ? colourTerm : "";
        if (colours == "truecolor" || colours == "24bit") {
            return ColourDepth::Full;
        }
        const char* term = std::getenv("TERM");
        return term && std::string_view(term).find("256color") != std::string_view::npos ? ColourDepth::Palette : ColourDepth::Basic;
    }

    struct Rgb {
        int red = 0;
        int green = 0;
        int blue = 0;
    };

    /// How far apart two colours look: their distance, weighted by how much red
    /// there is, as the eye is not equally sensitive to all three.
    int lookDistance(const Rgb& a, const Rgb& b) {
        const int mean = (a.red + b.red) / 2;
        const int red = a.red - b.red;
        const int green = a.green - b.green;
        const int blue = a.blue - b.blue;
        return (((512 + mean) * red * red) >> 8) + 4 * green * green + (((767 - mean) * blue * blue) >> 8);
    }

    /// The 256-colour palette's nearest to `colour`, and its index: of its colour cube
    /// and grey ramp, as its first sixteen are whatever the terminal's theme makes them.
    std::pair<int, Rgb> nearestInPalette(const Rgb& colour) {
        static constexpr std::array<int, 6> levels = {0, 95, 135, 175, 215, 255};
        std::pair<int, Rgb> best{16, Rgb{}};
        const auto consider = [&](int index, const Rgb& candidate) {
            if (lookDistance(colour, candidate) < lookDistance(colour, best.second)) {
                best = {index, candidate};
            }
        };
        for (int r = 0; r < 6; ++r) {
            for (int g = 0; g < 6; ++g) {
                for (int b = 0; b < 6; ++b) {
                    consider(16 + 36 * r + 6 * g + b,
                             Rgb{levels[static_cast<std::size_t>(r)], levels[static_cast<std::size_t>(g)], levels[static_cast<std::size_t>(b)]});
                }
            }
        }
        for (int step = 0; step < 24; ++step) {
            consider(232 + step, Rgb{8 + 10 * step, 8 + 10 * step, 8 + 10 * step});
        }
        return best;
    }

    /// The basic colour nearest to `colour`, and the code for it as a background, going by
    /// the usual values of them, though a terminal's theme may change them.
    std::pair<int, Rgb> nearestBasic(const Rgb& colour) {
        static constexpr std::array<std::pair<int, Rgb>, 16> colours = {
            {{40, {0, 0, 0}},
             {41, {205, 0, 0}},
             {42, {0, 205, 0}},
             {43, {205, 205, 0}},
             {44, {0, 0, 238}},
             {45, {205, 0, 205}},
             {46, {0, 205, 205}},
             {47, {229, 229, 229}},
             {100, {127, 127, 127}},
             {101, {255, 0, 0}},
             {102, {0, 255, 0}},
             {103, {255, 255, 0}},
             {104, {92, 92, 255}},
             {105, {255, 0, 255}},
             {106, {0, 255, 255}},
             {107, {255, 255, 255}}}};
        return *std::ranges::min_element(colours, {}, [&](const auto& entry) { return lookDistance(colour, entry.second); });
    }

    /// Whether black text reads better on `colour` than white, by its luminance.
    bool blackTextOn(const Rgb& colour) {
        const auto linear = [](int channel) {
            const double value = channel / 255.0;
            return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
        };
        return 0.2126 * linear(colour.red) + 0.7152 * linear(colour.green) + 0.0722 * linear(colour.blue) > 0.179;
    }

    /// Styles text for standard output: not at all, at ColourDepth::None.
    class Painter {
    public:
        Painter(ColourDepth depth, const kicad::Project* project, const kicad::Stylesheet& stylesheet)
            : _depth(depth), _project(project), _stylesheet(stylesheet) {}

        /// A listing's label, red for an error and yellow for a warning.
        [[nodiscard]] std::string label(Listing listing) const {
            static constexpr std::array<std::string_view, 4> names = {"error", "warning", "ignored", "excluded"};
            const std::string_view name = names[static_cast<std::size_t>(listing)];
            if (_depth == ColourDepth::None || listing > Listing::Warning) {
                return std::string(name);
            }
            return std::format("\x1b[1;{}m{}\x1b[0m", listing == Listing::Error ? 31 : 33, name);
        }

        /// `name`, what is shown of `net`: in bold, on the net's colour if it has one,
        /// as near as the terminal can show it.  Without styling to mark where it starts
        /// and ends, in double quotes if it has a space.
        [[nodiscard]] std::string net(const std::string& net, const std::string& name) const {
            if (_depth == ColourDepth::None) {
                return name.find(' ') == std::string::npos ? name : '"' + name + '"';
            }
            return std::format("\x1b[{}m{}\x1b[0m", styleOf(net), name);
        }

        /// `name`, what is shown of `layer`: in bold, on the colour it is drawn in, as near as
        /// the terminal can show it.  Without styling to mark where it starts and ends, in
        /// double quotes if it has a space.
        [[nodiscard]] std::string layer(const std::string& layer, const std::string& name) const {
            if (_depth == ColourDepth::None) {
                return name.find(' ') == std::string::npos ? name : '"' + name + '"';
            }
            const kicad::Color4f& colour = _stylesheet.pcb.layerStyle(layer).color;
            return std::format("\x1b[{}m{}\x1b[0m", colour[3] > 0.0f ? boldOn(colour) : "1", name);
        }

    private:
        /// The escape's codes for `net`.
        [[nodiscard]] const std::string& styleOf(const std::string& net) const {
            const auto [found, added] = _styles.try_emplace(net, "1");
            if (added && _project) {
                if (const auto colour = _project->netColour(kicad::NetName{net})) {
                    found->second = boldOn(*colour);
                }
            }
            return found->second;
        }

        /// Bold, on `shade`, in whichever of black or white reads better on what is shown.
        [[nodiscard]] std::string boldOn(const kicad::Color4f& shade) const {
            const auto channel = [&](std::size_t i) { return std::clamp(static_cast<int>(std::lround(shade[i])), 0, 255); };
            const Rgb colour{channel(0), channel(1), channel(2)};
            if (_depth == ColourDepth::Full) {
                const int text = blackTextOn(colour) ? 0 : 255;
                return std::format("1;38;2;{0};{0};{0};48;2;{1};{2};{3}", text, colour.red, colour.green, colour.blue);
            }
            if (_depth == ColourDepth::Palette) {
                const auto [index, shown] = nearestInPalette(colour);
                return std::format("1;38;5;{};48;5;{}", blackTextOn(shown) ? 16 : 231, index);
            }
            const auto [code, shown] = nearestBasic(colour);
            return std::format("1;{};{}", blackTextOn(shown) ? 30 : 97, code);
        }

        ColourDepth _depth;
        const kicad::Project* _project;
        const kicad::Stylesheet& _stylesheet;
        mutable std::map<std::string, std::string> _styles;
    };

    /// Whether what `check` measures is how far apart two things are.
    bool separates(kicad::drc::Check check) {
        using kicad::drc::Check;
        return check == Check::Clearance || check == Check::HoleClearance || check == Check::PhysicalHoleClearance || check == Check::HoleToHole ||
               check == Check::CopperEdgeClearance || check == Check::PhysicalClearance;
    }

    /// Writes `group`: its nets in full, on a line that names `file`, then each of its
    /// violations by where it is, its items in the order of those nets, by their short names.
    void printGroup(const kicad::drc::ViolationGroup& group, const Painter& paint, const kicad::Board& board, const std::string& file,
                    const PositionWidths& widths) {
        namespace drc = kicad::drc;
        const Listing lead = listingOf(group.violations.front());
        const std::vector<std::string> leaves = drc::netLeaves(group.nets);
        const auto itemsOf = [&](const drc::Violation& violation) {
            std::vector<const drc::ViolationItem*> items;
            items.reserve(violation.items.size());
            for (const auto& item : violation.items) {
                items.push_back(&item);
            }
            std::ranges::stable_sort(items, {}, [](const drc::ViolationItem* item) { return std::string_view(item->net); });
            if (items.empty()) {
                return std::string("the board");
            }
            std::string out;
            for (std::size_t i = 0; i < items.size(); ++i) {
                out += i == 0 ? "" : i + 1 == items.size() ? " and " : ", ";
                if (!items[i]->net.empty()) {
                    // A group of what is nothing to do with nets names none, so its items' own.
                    const auto net = std::ranges::find(group.nets, items[i]->net);
                    const std::string leaf = net != group.nets.end() ? leaves[static_cast<std::size_t>(net - group.nets.begin())]
                                                                     : drc::netLeaves(std::span<const std::string>(&items[i]->net, 1)).front();
                    out += paint.net(items[i]->net, leaf) + " ";
                }
                out += drc::itemName(*items[i], board);
            }
            return out;
        };
        // What sets a violation apart from the group's label.
        const auto noteOf = [&](const drc::Violation& violation) {
            if (violation.exclusion && violation.exclusion->comment) {
                return " (excluded: " + *violation.exclusion->comment + ")";
            }
            return listingOf(violation) == lead ? std::string() : " (" + paint.label(listingOf(violation)) + ")";
        };

        std::cout << file << ": " << paint.label(lead) << ": " << drc::groupTitle(group);
        if (!group.nets.empty()) {
            std::cout << " in " << drc::describeNets(group.nets, [&](const std::string& net, const std::string& name) { return paint.net(net, name); });
        }
        std::cout << ":\n";
        for (const auto& violation : group.violations) {
            // What is of the project, not the board, has no place on it.
            const std::string place = violation.locations.empty()
                                          ? std::string(4, ' ')
                                          : std::format("    ({:>{}}, {:>{}}) ", shownCoordinate(violation.locations.front().point.x()), widths.x,
                                                        shownCoordinate(violation.locations.front().point.y()), widths.y);
            if (const auto* missing = std::get_if<drc::MissingProfile>(&violation.detail)) {
                std::cout << place << "net class " << missing->netClass << " names tuning profile " << missing->profile << ", which the project has not got";
            } else {
                std::cout << place << itemsOf(violation);
            }
            const std::vector<std::string> layers = drc::layersOf(violation);
            for (std::size_t i = 0; i < layers.size(); ++i) {
                std::cout << (i == 0 ? " on " : i + 1 == layers.size() ? " and " : ", ") << paint.layer(layers[i], drc::layerName(layers[i], board));
            }
            std::cout << noteOf(violation) << '\n';
            if (const auto* problem = std::get_if<drc::PadProblem>(&violation.detail)) {
                std::cout << std::string(place.size(), ' ') << '(' << drc::to_string(problem->condition) << ")\n";
            }
            if (const auto* assertion = std::get_if<drc::FailedAssertion>(&violation.detail)) {
                std::cout << std::string(place.size(), ' ') << '(' << assertion->expression << ")\n";
            }
            if (const auto* fault = std::get_if<drc::NetTieFault>(&violation.detail)) {
                std::cout << std::string(place.size(), ' ') << "(net tie " << drc::describe(*fault) << ")\n";
            }
            if (const auto* outline = std::get_if<drc::OutlineProblem>(&violation.detail)) {
                std::cout << std::string(place.size(), ' ') << '(' << drc::to_string(outline->condition) << ")\n";
            }
            if (const auto* disallowed = std::get_if<drc::DisallowedKind>(&violation.detail)) {
                std::cout << std::string(place.size(), ' ') << '(' << kicad::customRules::to_string(disallowed->kind) << " not allowed)\n";
            }
            if (violation.measurement) {
                const drc::MeasurementText text = drc::measurementText(*violation.measurement);
                const std::string margin(place.size(), ' ');
                std::cout << margin
                          << std::format("({}: {}, {}: {})\n", separates(violation.check) ? "clearance" : "measured", text.measured,
                                         violation.measurement->maximum ? "at most" : "required", text.required)
                          << margin << "Required by " << text.source << '\n';
            }
        }
        std::cout << '\n';
    }

    /// Writes `report` for people: errors first, then warnings, and in each group by
    /// layer, in the board's order, then by x and then y as they are shown.
    void printReport(const kicad::drc::Report& report, const kicad::Board& board, const fs::path& input, bool all, const Painter& paint) {
        namespace drc = kicad::drc;
        const PositionWidths widths = positionWidths(board, report);
        const std::string file = input.filename().string();
        std::map<std::string, std::size_t> layerOrder;
        for (const auto& layer : board.layers()) {
            layerOrder.try_emplace(layer.name, layerOrder.size());
        }
        const auto rank = [&](const drc::Violation& violation) {
            const drc::Location location = violation.locations.empty() ? drc::Location{} : violation.locations.front();
            // No layer, or one the board does not list, comes after those it does.
            const auto found = location.layer ? layerOrder.find(*location.layer) : layerOrder.end();
            const std::size_t layer = found == layerOrder.end() ? layerOrder.size() : found->second;
            return std::tuple{listingOf(violation), layer, std::lround(location.point.x() * 100.0), std::lround(location.point.y() * 100.0)};
        };
        std::vector<drc::ViolationGroup> groups = drc::groupViolations(report);
        for (auto& group : groups) {
            if (!all) {
                std::erase_if(group.violations, [](const drc::Violation& violation) { return listingOf(violation) > Listing::Warning; });
            }
            std::ranges::stable_sort(group.violations, {}, rank);
        }
        std::erase_if(groups, [](const drc::ViolationGroup& group) { return group.violations.empty(); });
        std::ranges::stable_sort(groups, {}, [](const drc::ViolationGroup& group) { return listingOf(group.violations.front()); });
        for (const auto& group : groups) {
            printGroup(group, paint, board, file, widths);
        }
        if (all) {
            for (const auto& skipped : report.skipped) {
                std::cout << "not run: " << drc::to_string(skipped.check) << " (" << drc::to_string(skipped.reason) << ")\n";
            }
        }
        const drc::Totals counted = drc::totals(report);
        const std::size_t checks = drc::allChecks().size();
        std::cout << std::format("{}: {} error(s), {} warning(s), {} ignored, {} excluded; {} of {} checks run; {}\n", file, counted.errors,
                                 counted.warnings, counted.ignored, counted.excluded, checks - report.skipped.size(), checks,
                                 report.measured == drc::MeasuredFills::Latest ? "measured the zone fills stored in the board" : "filled the zones first");
    }

    /// Checks the design rules of the board at `input`, and writes what it finds.
    /// Returns `drc`'s exit status.
    int checkBoard(const fs::path& input, const kicad::ReadOptions& options, const CheckOptions& asked) {
        namespace drc = kicad::drc;
        kicad::detail::logging::setColour(asked.colour);
        auto result = timed("read " + input.string(), [&] { return kicad::Board::read(input, options); });
        if (!result) {
            logError(readLogger, input, result.error());
            return couldNotCheck;
        }
        logDiagnostics(input, *result);
        kicad::Board board = std::move(result->value);
        auto files = readBoardFiles(input, options, asked.project, asked.rules, false);
        if (!files) {
            return couldNotCheck;
        }
        const kicad::CustomRules* rules = files->rules ? &*files->rules : nullptr;

        kicad::Environment environment;
        environment.boardPath = input;
        if (files->project) {
            environment.project = &*files->project;
            environment.projectPath = files->projectPath;
        }

        // Filling first is the job's, whose report says that it did.
        std::optional<drc::Report> own;
        std::shared_ptr<const drc::Report> report;
        if (asked.refill) {
            const StageTimer checking("fill zones and check design rules");
            board.setStandardInputs(environment, rules, asked.kicadQuirks);
            board.ensureJob(kicad::board::JobKind::DesignRules);
            board.waitForJobs();
            if (const auto failure = board.jobError(kicad::board::JobKind::DesignRules)) {
                logError(drcLogger, input, *failure);
                return couldNotCheck;
            }
            report = board.designRuleReport();
        } else {
            drc::RuleSet ruleSet = board.designRules(environment, rules);
            ruleSet.kicadQuirks = asked.kicadQuirks;
            auto checked = timed("check design rules", [&] { return board.checkDesignRulesAndWait(std::move(ruleSet), environment); });
            if (!checked) {
                logError(drcLogger, input, checked.error());
                return couldNotCheck;
            }
            report = std::make_shared<const drc::Report>(std::move(*checked));
        }
        for (const auto& warning : report->warnings) {
            drcLogger.warning("{}: {}", input.string(), warning.message);
        }
        if (asked.json) {
            kicad::Json out = kicad::Json::object();
            out["board"] = input.string();
            out.update(drc::encode(*report, board));
            std::cout << out.dump(2) << '\n';
        } else if (asked.rpt) {
            drc::ReportFileOptions about;
            about.boardName = input.filename().string();
            about.created = localTimeNow();
            about.checks = board.designRules(environment, rules).checks;
            about.all = asked.all;
            std::cout << drc::reportFile(*report, board, about);
        } else {
            namespace logging = kicad::detail::logging;
            const bool coloured = asked.colour == logging::Colour::Always || (asked.colour == logging::Colour::Automatic && logging::wantsColour(stdout));
            printReport(*report, board, input, asked.all, Painter(coloured ? terminalDepth() : ColourDepth::None, environment.project, environment.stylesheet));
        }
        return drc::totals(*report).errors > 0 ? boardHasErrors : boardClean;
    }

    Listing listingOf(const kicad::erc::Violation& violation) {
        if (violation.exclusion) {
            return Listing::Excluded;
        }
        return violation.severity == kicad::Severity::Error     ? Listing::Error
               : violation.severity == kicad::Severity::Warning ? Listing::Warning
                                                                : Listing::Ignored;
    }

    /// Checks the electrical rules of the hierarchy whose root is at `input`, and
    /// writes what it finds.  Returns `erc`'s exit status (as `drc`'s).
    int checkSchematic(const fs::path& input, const kicad::ReadOptions& options, const CheckOptions& asked) {
        namespace erc = kicad::erc;
        kicad::detail::logging::setColour(asked.colour);
        auto files = readBoardFiles(input, options, asked.project, std::nullopt, false);
        if (!files) {
            return couldNotCheck;
        }
        kicad::ReadOptions schematicOptions = options;
        schematicOptions.projectName = files->projectPath.stem().string();
        auto result = timed("read " + input.string(), [&] { return kicad::Schematic::read(input, schematicOptions); });
        if (!result) {
            logError(readLogger, input, result.error());
            return couldNotCheck;
        }
        logDiagnostics(input, *result);
        const kicad::Schematic schematic = std::move(result->value);
        kicad::Environment environment;
        environment.projectPath = files->projectPath;
        if (files->project) {
            environment.project = &*files->project;
        }
        environment.schematic = &schematic;
        environment.schematicPath = input;
        if (asked.libraries) {
            environment.symbolLibraries = openLibraries<kicad::SymbolLibraries>(kicad::libraryTable::Kind::Symbol, files->projectPath, environment.project,
                                                                                asked, asked.symbolLibraryTable);
            environment.footprintLibraries = openLibraries<kicad::FootprintLibraries>(kicad::libraryTable::Kind::Footprint, files->projectPath,
                                                                                      environment.project, asked, asked.footprintLibraryTable);
        }

        auto checked = timed("check electrical rules", [&] { return schematic.checkElectricalRulesAndWait(environment); });
        if (!checked) {
            logError(ercLogger, input, checked.error());
            return couldNotCheck;
        }
        const erc::Report& report = *checked;
        for (const auto& warning : report.warnings) {
            ercLogger.warning("{}: {}", input.string(), warning.message);
        }
        if (asked.json) {
            kicad::Json out = kicad::Json::object();
            out["schematic"] = input.string();
            out.update(erc::encode(report));
            std::cout << out.dump(2) << '\n';
        } else if (asked.rpt || asked.rptJson) {
            erc::ReportFileOptions about;
            about.schematicName = input.filename().string();
            about.created = localTimeNow();
            about.checks = schematic.electricalRules(environment).checks;
            about.exclusions = asked.all;
            about.units = asked.units;
            if (asked.rpt) {
                std::cout << erc::reportFile(report, about);
            } else {
                std::cout << erc::reportJson(report, about).dump(4) << '\n';
            }
        } else {
            namespace logging = kicad::detail::logging;
            const bool coloured = asked.colour == logging::Colour::Always || (asked.colour == logging::Colour::Automatic && logging::wantsColour(stdout));
            const Painter paint(coloured ? terminalDepth() : ColourDepth::None, environment.project, environment.stylesheet);
            const std::string file = input.filename().string();
            for (const auto& group : erc::bySheet(report)) {
                for (const std::size_t index : group.violations) {
                    const erc::Violation& violation = report.violations[index];
                    const Listing listing = listingOf(violation);
                    if (!asked.all && listing > Listing::Warning) {
                        continue;
                    }
                    const kicad::Point2d at = violation.locations.empty() ? kicad::Point2d{} : violation.locations.front().point;
                    std::cout << file << ": " << paint.label(listing) << ": (" << shownCoordinate(at.x()) << ", " << shownCoordinate(at.y()) << ") on "
                              << report.sheets[group.sheet].name << ": " << erc::describe(violation) << '\n';
                }
            }
            if (asked.all) {
                for (const auto& skipped : report.skipped) {
                    std::cout << "not run: " << erc::to_string(skipped.check) << " (" << erc::to_string(skipped.reason) << ")\n";
                }
            }
            const erc::Totals counted = erc::totals(report);
            const std::size_t checks = erc::allChecks().size();
            std::cout << std::format("{}: {} error(s), {} warning(s), {} ignored, {} excluded; {} of {} checks run\n", file, counted.errors, counted.warnings,
                                     counted.ignored, counted.excluded, checks - report.skipped.size(), checks);
        }
        return erc::totals(report).errors > 0 ? boardHasErrors : boardClean;
    }

}  // namespace

int main(int argc, char* argv[]) {
    // Reported, under `--timing`, as main returns.
    const StageTimer total("total");
    // argv is the one place a C pointer array is unavoidable; view it safely.
    const std::span<char*> rawArgs(argv, static_cast<std::size_t>(argc));
    std::vector<std::string_view> args(rawArgs.begin() + 1, rawArgs.end());
    while (!args.empty() && args.front() == "--timing") {
        reportTimings = true;
        args.erase(args.begin());
    }
    if (args.empty()) {
        return usage();
    }
    const std::string_view command = args.front();
    args.erase(args.begin());

    kicad::ReadOptions options;
    while (!args.empty() && args.front() == "--lenient") {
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
            Logger("roundtrip").error("input and output must be files of the same type");
            return EXIT_FAILURE;
        }
        return handle(input, output, options) ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    if (command == "exportPdf" || command == "exportPs" || command == "exportSvg" || command == "exportPng") {
        using Format = DrawingOptions::Format;
        DrawingOptions colours;
        colours.format = command == "exportPs"    ? Format::PostScript
                         : command == "exportSvg" ? Format::Svg
                         : command == "exportPng" ? Format::Png
                                                  : Format::Pdf;
        const bool paged = colours.format == Format::Svg || colours.format == Format::Png;
        bool refill = false;
        std::vector<std::string_view> files;
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (args[i] == "--refill-zones") {
                refill = true;
            } else if (args[i] == "--net-colours") {
                colours.nets = true;
            } else if (args[i] == "--project" && i + 1 < args.size()) {
                colours.project = fs::path(args[++i]);
            } else if (args[i] == "--stylesheet" && i + 1 < args.size()) {
                colours.stylesheet = fs::path(args[++i]);
            } else if (paged && args[i] == "--page" && i + 1 < args.size()) {
                const std::string value(args[++i]);
                char* end = nullptr;
                const unsigned long long page = std::strtoull(value.c_str(), &end, 10);
                if (value.empty() || *end != '\0' || value.front() == '-') {
                    return usage();
                }
                colours.page = static_cast<std::size_t>(page);
            } else if (colours.format == Format::Png && args[i] == "--dpi" && i + 1 < args.size()) {
                const std::string value(args[++i]);
                char* end = nullptr;
                colours.dotsPerInch = std::strtod(value.c_str(), &end);
                if (value.empty() || *end != '\0') {
                    return usage();
                }
            } else {
                files.push_back(args[i]);
            }
        }
        if (files.size() == 2 && colours.format == Format::Pdf && fs::path(files[0]).extension() == ".kicad_sch") {
            if (refill || colours.nets) {
                return usage();
            }
            return exportSchematic(fs::path(files[0]), fs::path(files[1]), options, colours) ? EXIT_SUCCESS : EXIT_FAILURE;
        }
        if (files.size() == 2) {
            return exportBoard(fs::path(files[0]), fs::path(files[1]), options, refill, colours) ? EXIT_SUCCESS : EXIT_FAILURE;
        }
    }
    if (command == "drc") {
        CheckOptions asked;
        std::vector<std::string_view> files;
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (args[i] == "--refill-zones") {
                asked.refill = true;
            } else if (args[i] == "--json") {
                asked.json = true;
            } else if (args[i] == "--rpt") {
                asked.rpt = true;
            } else if (args[i] == "--all") {
                asked.all = true;
            } else if (args[i] == "--kicad-quirk" && i + 1 < args.size()) {
                const auto quirk = kicad::drc::kicadQuirk(args[++i]);
                if (!quirk) {
                    return usage();
                }
                asked.kicadQuirks.insert(*quirk);
            } else if (args[i] == "--kicad-quirks") {
                const auto all = kicad::drc::allKiCadQuirks();
                asked.kicadQuirks.insert(all.begin(), all.end());
            } else if (args[i] == "--project" && i + 1 < args.size()) {
                asked.project = fs::path(args[++i]);
            } else if (args[i] == "--rules" && i + 1 < args.size()) {
                asked.rules = fs::path(args[++i]);
            } else if (args[i] == "--colour" && i + 1 < args.size()) {
                namespace logging = kicad::detail::logging;
                const std::string_view when = args[++i];
                if (when != "auto" && when != "always" && when != "never") {
                    return usage();
                }
                asked.colour = when == "auto" ? logging::Colour::Automatic : when == "always" ? logging::Colour::Always : logging::Colour::Never;
            } else {
                files.push_back(args[i]);
            }
        }
        if (files.size() == 1 && !files.front().starts_with("--") && !(asked.json && asked.rpt)) {
            return checkBoard(fs::path(files.front()), options, asked);
        }
    }
    if (command == "erc") {
        CheckOptions asked;
        std::vector<std::string_view> files;
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (args[i] == "--json") {
                asked.json = true;
            } else if (args[i] == "--rpt") {
                asked.rpt = true;
            } else if (args[i] == "--rpt-json") {
                asked.rptJson = true;
            } else if (args[i] == "--units" && i + 1 < args.size()) {
                const std::string_view units = args[++i];
                if (units != "mm" && units != "in" && units != "mils") {
                    return usage();
                }
                asked.units = units == "mm" ? kicad::erc::ReportUnits::Millimetres : units == "in" ? kicad::erc::ReportUnits::Inches : kicad::erc::ReportUnits::Mils;
            } else if (args[i] == "--all") {
                asked.all = true;
            } else if (args[i] == "--project" && i + 1 < args.size()) {
                asked.project = fs::path(args[++i]);
            } else if (args[i] == "--sym-lib-table" && i + 1 < args.size()) {
                asked.symbolLibraryTable = fs::path(args[++i]);
            } else if (args[i] == "--fp-lib-table" && i + 1 < args.size()) {
                asked.footprintLibraryTable = fs::path(args[++i]);
            } else if (args[i] == "--var" && i + 1 < args.size()) {
                const std::string_view assignment = args[++i];
                const std::size_t equals = assignment.find('=');
                if (equals == std::string_view::npos || equals == 0) {
                    return usage();
                }
                asked.variables[std::string(assignment.substr(0, equals))] = std::string(assignment.substr(equals + 1));
            } else if (args[i] == "--no-libraries") {
                asked.libraries = false;
            } else if (args[i] == "--colour" && i + 1 < args.size()) {
                namespace logging = kicad::detail::logging;
                const std::string_view when = args[++i];
                if (when != "auto" && when != "always" && when != "never") {
                    return usage();
                }
                asked.colour = when == "auto" ? logging::Colour::Automatic : when == "always" ? logging::Colour::Always : logging::Colour::Never;
            } else {
                files.push_back(args[i]);
            }
        }
        const int formats = int{asked.json} + int{asked.rpt} + int{asked.rptJson};
        if (files.size() == 1 && !files.front().starts_with("--") && formats <= 1) {
            return checkSchematic(fs::path(files.front()), options, asked);
        }
    }
    return usage();
}
