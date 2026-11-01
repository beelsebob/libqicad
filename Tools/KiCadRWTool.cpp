// kicad_rw_tool: validate or round-trip KiCad files, or draw a board to PDF,
// PostScript, SVG or PNG.
//
//   kicad_rw_tool validate [--lenient] [--timing] FILE|DIRECTORY...
//   kicad_rw_tool roundtrip [--lenient] [--timing] INPUT OUTPUT
//   kicad_rw_tool exportPdf [--lenient] [--timing] [--refill-zones] [--net-colours]
//                           [--project FILE.kicad_pro] [--stylesheet FILE.json] BOARD.kicad_pcb OUTPUT.pdf
//   kicad_rw_tool exportPs [--lenient] [--timing] [--refill-zones] [--net-colours]
//                          [--project FILE.kicad_pro] [--stylesheet FILE.json] BOARD.kicad_pcb OUTPUT.ps
//   kicad_rw_tool exportSvg [--lenient] [--timing] [--refill-zones] [--net-colours]
//                           [--project FILE.kicad_pro] [--stylesheet FILE.json] [--page N]
//                           BOARD.kicad_pcb OUTPUT.svg
//   kicad_rw_tool exportPng [--lenient] [--timing] [--refill-zones] [--net-colours]
//                           [--project FILE.kicad_pro] [--stylesheet FILE.json] [--page N] [--dpi DPI]
//                           BOARD.kicad_pcb OUTPUT.png
//
// Progress, warnings and errors are logged on standard error, a line each
// giving the time, the level, the component (read, write, zones, export or
// timing) and the message.
//
// `--timing` logs the wall-clock time each stage took as it ends (reading
// each file, filling zones, drawing and writing the drawing,
// writing each output), then the whole run's.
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
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <iostream>
#include <memory>
#include <mutex>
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
#include "KiCad/Environment.hpp"
#include "KiCad/Footprint.hpp"
#include "KiCad/FootprintLibrary.hpp"
#include "KiCad/Jobset.hpp"
#include "KiCad/LibraryTable.hpp"
#include "KiCad/LibraryTable/Kind.hpp"
#include "KiCad/LocalState.hpp"
#include "KiCad/Project.hpp"
#include "KiCad/Schematic.hpp"
#include "KiCad/SymbolLibrary.hpp"
#include "KiCad/Stylesheet.hpp"
#include "KiCad/SymbolLibraryDirectory.hpp"
#include "KiCad/Worksheet.hpp"

#include "Detail/Logger.hpp"

namespace {

    namespace fs = std::filesystem;
    using kicad::detail::Logger;

    const Logger readLogger("read");
    const Logger writeLogger("write");
    const Logger zonesLogger("zones");
    const Logger exportLogger("export");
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
        std::cerr << "usage:\n"
                     "  kicad_rw_tool validate [--lenient] [--timing] FILE|DIRECTORY...\n"
                     "  kicad_rw_tool roundtrip [--lenient] [--timing] INPUT OUTPUT\n"
                     "  kicad_rw_tool exportPdf [--lenient] [--timing] [--refill-zones] [--net-colours]\n"
                     "                          [--project FILE.kicad_pro] [--stylesheet FILE.json] BOARD.kicad_pcb OUTPUT.pdf\n"
                     "  kicad_rw_tool exportPs [--lenient] [--timing] [--refill-zones] [--net-colours]\n"
                     "                         [--project FILE.kicad_pro] [--stylesheet FILE.json] BOARD.kicad_pcb OUTPUT.ps\n"
                     "  kicad_rw_tool exportSvg [--lenient] [--timing] [--refill-zones] [--net-colours]\n"
                     "                          [--project FILE.kicad_pro] [--stylesheet FILE.json] [--page N]\n"
                     "                          BOARD.kicad_pcb OUTPUT.svg\n"
                     "  kicad_rw_tool exportPng [--lenient] [--timing] [--refill-zones] [--net-colours]\n"
                     "                          [--project FILE.kicad_pro] [--stylesheet FILE.json] [--page N] [--dpi DPI]\n"
                     "                          BOARD.kicad_pcb OUTPUT.png\n";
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

        // The project: the one named, else the board's namesake, which net
        // colours need and zone fills use when there is one.
        std::optional<kicad::Project> project;
        const fs::path projectPath = colours.project.value_or(fs::path(input).replace_extension(".kicad_pro"));
        if (colours.project || colours.nets || fs::exists(projectPath)) {
            auto read = timed("read " + projectPath.string(), [&] { return kicad::Project::read(projectPath, options); });
            if (!read) {
                logError(readLogger, projectPath, read.error());
                return false;
            }
            logDiagnostics(projectPath, *read);
            project = std::move(read->value);
        }
        // The custom rules beside the board, if there are any.
        std::optional<kicad::CustomRules> rules;
        if (const fs::path rulesPath = fs::path(input).replace_extension(".kicad_dru"); fs::exists(rulesPath)) {
            auto read = timed("read " + rulesPath.string(), [&] { return kicad::CustomRules::read(rulesPath, options); });
            if (!read) {
                logError(readLogger, rulesPath, read.error());
                return false;
            }
            logDiagnostics(rulesPath, *read);
            rules = std::move(read->value);
        }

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
            stylesheet.background = solid(kicad::Color4f(255, 255, 255, 1.0f));
            stylesheet.via = solid(copperColour);
            stylesheet.nonPlatedHole = solid(holeColour);
        }
        // Zones are refilled here, under the custom rules, rather than by
        // the export, which has none.
        if ((refill || stylesheet.drawing.refillZones) && !refillZones(board, environment, rules ? &*rules : nullptr, input)) {
            return false;
        }
        stylesheet.drawing.refillZones = false;
        stylesheet.drawing.netColours = stylesheet.drawing.netColours || colours.nets;

        // Without a stylesheet, each copper layer in the plain copper colour.
        std::size_t copperLayers = 0;
        for (const auto& definition : board.layers()) {
            if (!definition.name.ends_with(".Cu")) {
                continue;
            }
            if (!colours.stylesheet) {
                stylesheet.layers[definition.name] = solid(copperColour);
            }
            ++copperLayers;
        }
        if (copperLayers == 0) {
            exportLogger.error("{}: the board has no copper layers", input.string());
            return false;
        }

        const std::size_t pages = stylesheet.drawing.layers.empty() ? copperLayers : stylesheet.drawing.layers.size();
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

}  // namespace

int main(int argc, char* argv[]) {
    // Reported, under `--timing`, as main returns.
    const StageTimer total("total");
    // argv is the one place a C pointer array is unavoidable; view it safely.
    const std::span<char*> rawArgs(argv, static_cast<std::size_t>(argc));
    std::vector<std::string_view> args(rawArgs.begin() + 1, rawArgs.end());
    if (args.empty()) {
        return usage();
    }
    const std::string_view command = args.front();
    args.erase(args.begin());

    kicad::ReadOptions options;
    while (!args.empty() && (args.front() == "--lenient" || args.front() == "--timing")) {
        if (args.front() == "--lenient") {
            options.validation = kicad::Validation::Lenient;
        } else {
            reportTimings = true;
        }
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
        if (files.size() == 2) {
            return exportBoard(fs::path(files[0]), fs::path(files[1]), options, refill, colours) ? EXIT_SUCCESS : EXIT_FAILURE;
        }
    }
    return usage();
}
