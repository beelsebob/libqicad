// kicad_rw_tool: validate or round-trip KiCad files, or plot a board's copper.
//
//   kicad_rw_tool validate [--lenient] [--timing] FILE|DIRECTORY...
//   kicad_rw_tool roundtrip [--lenient] [--timing] INPUT OUTPUT
//   kicad_rw_tool copper [--lenient] [--timing] [--refill-zones] [--layer-colours] [--net-colours]
//                        [--project FILE.kicad_pro] BOARD.kicad_pcb OUTPUT.pdf
//
// Progress, warnings and errors are logged on standard error, a line each
// giving the time, the level, the component (read, write, zones, copper or
// timing) and the message.
//
// `--timing` logs the wall-clock time each stage took as it ends (reading
// each file, filling zones, finding copper, drawing and writing the PDF,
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
// `copper` plots the zone fills cached in the file.  With `--refill-zones` it
// first refills every zone (Board::refillZones()), so the plot shows the
// fills this library makes rather than those cached in the file (hatched
// and thieving zones, which it does not fill yet, keep theirs), under
// the project (FILE.kicad_pro, else the board's namesake beside it, if there
// is one) and the custom rules beside the board (its namesake .kicad_dru, if
// there is one).  Plotting a board with and without it compares KiCad's
// fills with this library's.  It then writes a PDF with a page for each copper layer, in
// stack order, showing every item's copper there (Board::copperShapes()) at one scale
// across the pages, each part filled by the non-zero winding rule.
// `--layer-colours` fills each layer in its stackup colour, or, when the
// stackup gives none, in one of this tool's own palette (a convention of
// this tool, not KiCad's).  `--net-colours` fills each part on a net in that
// net's colour from the project's `net_colors`, else in its net class's
// `pcb_color`; a fully transparent colour counts as none (again this tool's
// convention).  The project is FILE.kicad_pro, or the board's namesake
// beside it.  A net colour wins over a layer colour; a part with neither is
// filled in the plain copper colour.  Each page then fills the holes drilled
// through the layer (Board::holeShape()) in dark grey over the copper.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <numbers>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <regex>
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
#include "KiCad/Geometry/BRep.hpp"
#include "KiCad/Jobset.hpp"
#include "KiCad/LibraryTable.hpp"
#include "KiCad/LibraryTable/Kind.hpp"
#include "KiCad/LocalState.hpp"
#include "KiCad/Project.hpp"
#include "KiCad/Schematic.hpp"
#include "KiCad/SymbolLibrary.hpp"
#include "KiCad/SymbolLibraryDirectory.hpp"
#include "KiCad/Worksheet.hpp"

#include "Detail/Logger.hpp"

namespace {

    namespace fs = std::filesystem;
    using kicad::detail::Logger;

    const Logger readLogger("read");
    const Logger writeLogger("write");
    const Logger zonesLogger("zones");
    const Logger copperLogger("copper");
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
                     "  kicad_rw_tool copper [--lenient] [--timing] [--refill-zones] [--layer-colours] [--net-colours]\n"
                     "                       [--project FILE.kicad_pro] BOARD.kicad_pcb OUTPUT.pdf\n";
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

    /// A number for a PDF content stream.
    std::string pdfNumber(double value) {
        char buffer[32];
        std::snprintf(buffer, sizeof buffer, "%.4f", std::abs(value) < 5e-5 ? 0.0 : value);
        return buffer;
    }

    /// A string for a PDF literal, its delimiters escaped.
    std::string pdfString(std::string_view text) {
        std::string out;
        for (const char c : text) {
            if (c == '(' || c == ')' || c == '\\') {
                out += '\\';
            }
            out += c;
        }
        return out;
    }

    /// Draws loops onto a PDF page: board millimetres, y down, mapped onto
    /// points, y up.
    struct PagePath {
        double scale;
        kicad::Vector2d origin;  ///< The board point at the page's lower left corner.
        double pageHeight;
        std::string out;

        void point(const kicad::Vector2d& p) {
            out += pdfNumber((p.x() - origin.x()) * scale) + ' ' + pdfNumber(pageHeight - (p.y() - origin.y()) * scale) + ' ';
        }

        /// The ellipse (`center`, `radii`, turned by `rotation` radians) from
        /// parametric angle `start` through `sweep`, as cubics of at most a
        /// quarter turn each; a circle's arc mapped onto the ellipse stays
        /// exact under the map, so this is the circular approximation.
        void ellipse(const kicad::Vector2d& center, const kicad::Vector2d& radii, double rotation, double start, double sweep) {
            const auto at = [&](double ux, double uy) {
                const double along = radii.x() * ux;
                const double across = radii.y() * uy;
                return center + kicad::Vector2d(along * std::cos(rotation) - across * std::sin(rotation), along * std::sin(rotation) + across * std::cos(rotation));
            };
            const int pieces = std::max(1, static_cast<int>(std::ceil(std::abs(sweep) / (std::numbers::pi / 2) - 1e-9)));
            const double step = sweep / pieces;
            const double k = 4.0 / 3.0 * std::tan(step / 4.0);
            for (int i = 0; i < pieces; ++i) {
                const double a = start + step * i;
                const double b = a + step;
                point(at(std::cos(a) - k * std::sin(a), std::sin(a) + k * std::cos(a)));
                point(at(std::cos(b) + k * std::sin(b), std::sin(b) - k * std::cos(b)));
                point(at(std::cos(b), std::sin(b)));
                out += "c\n";
            }
        }

        void add(const kicad::geo::BRep2d& shape) {
            for (const auto& loop : shape.loops) {
                if (loop.edges.empty()) {
                    continue;
                }
                point(kicad::geo::BRep2d::startPoint(loop.edges.front()));
                out += "m\n";
                for (const auto& edge : loop.edges) {
                    std::visit(
                        [&](const auto& e) {
                            using E = std::decay_t<decltype(e)>;
                            if constexpr (std::is_same_v<E, kicad::geo::Arc<double>>) {
                                ellipse(e.center, kicad::Vector2d(e.radius), 0.0, e.start.radians(), e.sweep.radians());
                            } else if constexpr (std::is_same_v<E, kicad::geo::EllipseArc<double>>) {
                                ellipse(e.center, e.radii, e.rotation.radians(), e.start.radians(), e.sweep.radians());
                            } else if constexpr (requires { e.control1; }) {
                                point(e.control1);
                                point(e.control2);
                                point(e.end);
                                out += "c\n";
                            } else {
                                point(e.end);
                                out += "l\n";
                            }
                        },
                        edge);
                }
                out += "h\n";
            }
        }
    };

    /// Writes `pages` (each a title and its filled loops) as a PDF of pages
    /// `width` by `height` points.
    bool writePdf(const fs::path& output, const std::vector<std::pair<std::string, std::string>>& pages, double width, double height) {
        std::vector<std::string> objects;  // object n + 1, without its header
        objects.emplace_back("<< /Type /Catalog /Pages 2 0 R >>");
        objects.emplace_back();  // the page tree, once its kids are known
        objects.emplace_back("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>");
        std::string kids;
        for (const auto& [title, path] : pages) {
            const std::string content = path + "BT /F1 12 Tf 0 0 0 rg 18 " + pdfNumber(height - 24) + " Td (" + pdfString(title) + ") Tj ET\n";
            objects.push_back("<< /Length " + std::to_string(content.size()) + " >>\nstream\n" + content + "endstream");
            const std::size_t contents = objects.size();
            objects.push_back("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 " + pdfNumber(width) + ' ' + pdfNumber(height) +
                              "] /Resources << /Font << /F1 3 0 R >> >> /Contents " + std::to_string(contents) + " 0 R >>");
            kids += std::to_string(objects.size()) + " 0 R ";
        }
        objects[1] = "<< /Type /Pages /Kids [" + kids + "] /Count " + std::to_string(pages.size()) + " >>";

        std::string file = "%PDF-1.4\n";
        std::vector<std::size_t> offsets;
        for (std::size_t i = 0; i < objects.size(); ++i) {
            offsets.push_back(file.size());
            file += std::to_string(i + 1) + " 0 obj\n" + objects[i] + "\nendobj\n";
        }
        const std::size_t xref = file.size();
        file += "xref\n0 " + std::to_string(objects.size() + 1) + "\n0000000000 65535 f \n";
        for (const std::size_t offset : offsets) {
            char line[24];
            std::snprintf(line, sizeof line, "%010zu 00000 n \n", offset);
            file += line;
        }
        file += "trailer\n<< /Size " + std::to_string(objects.size() + 1) + " /Root 1 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";

        std::ofstream stream(output, std::ios::binary);
        stream << file;
        return static_cast<bool>(stream);
    }

    /// How `copper` colours the parts.
    struct CopperColours {
        bool layers = false;
        bool nets = false;
        std::optional<fs::path> project;  ///< Else the board's namesake.
    };

    /// An RGB fill, each component 0..1.
    using Rgb = std::array<double, 3>;

    /// The plain copper colour.
    constexpr Rgb copperColour{0.72, 0.45, 0.2};

    /// The colour holes are filled in.
    constexpr Rgb holeColour{0.25, 0.25, 0.25};

    /// Fills for copper layers the stackup gives no colour, front to back
    /// and round again.  This tool's own choice.
    constexpr std::array<Rgb, 8> layerPalette{{
        {0.80, 0.15, 0.15},
        {0.85, 0.65, 0.10},
        {0.20, 0.60, 0.25},
        {0.55, 0.30, 0.75},
        {0.15, 0.65, 0.70},
        {0.85, 0.40, 0.60},
        {0.50, 0.50, 0.20},
        {0.15, 0.30, 0.80},
    }};

    /// A colour string as `rgba(R, G, B, A)`, `rgb(R, G, B)`, `#RRGGBB` or
    /// `#RRGGBBAA`; none for another form or a fully transparent colour.
    std::optional<Rgb> parseColour(const std::string& text) {
        static const std::regex functional(R"(\s*rgba?\(\s*([0-9.]+)\s*,\s*([0-9.]+)\s*,\s*([0-9.]+)\s*(?:,\s*([0-9.]+)\s*)?\)\s*)");
        static const std::regex hex(R"(\s*#([0-9A-Fa-f]{2})([0-9A-Fa-f]{2})([0-9A-Fa-f]{2})([0-9A-Fa-f]{2})?\s*)");
        std::smatch m;
        try {
            if (std::regex_match(text, m, functional)) {
                if (m[4].matched && std::stod(m[4].str()) <= 0.0) {
                    return std::nullopt;
                }
                return Rgb{std::stod(m[1].str()) / 255.0, std::stod(m[2].str()) / 255.0, std::stod(m[3].str()) / 255.0};
            }
            if (std::regex_match(text, m, hex)) {
                if (m[4].matched && std::stoi(m[4].str(), nullptr, 16) == 0) {
                    return std::nullopt;
                }
                return Rgb{std::stoi(m[1].str(), nullptr, 16) / 255.0, std::stoi(m[2].str(), nullptr, 16) / 255.0, std::stoi(m[3].str(), nullptr, 16) / 255.0};
            }
        } catch (const std::exception&) {}
        return std::nullopt;
    }

    /// The stackup colour of the copper layer `name`, if it gives one we can read.
    std::optional<Rgb> stackupColour(const kicad::Board& board, const std::string& name) {
        if (!board.setup() || !board.setup()->stackup) {
            return std::nullopt;
        }
        for (const auto& layer : board.setup()->stackup->layers) {
            if (layer.name == name && layer.properties.color) {
                return parseColour(*layer.properties.color);
            }
        }
        return std::nullopt;
    }

    /// The colour of `net` under the project's net settings: its own, else
    /// its net class's.
    std::optional<Rgb> netColour(const kicad::Project& project, const kicad::NetName& net) {
        if (const auto& settings = project.netSettings()) {
            if (const auto found = settings->netColors.find(net.name); found != settings->netColors.end() && found->second.a() > 0.0f) {
                return Rgb{found->second.r() / 255.0, found->second.g() / 255.0, found->second.b() / 255.0};
            }
        }
        const std::string className = project.netclass(net).name;
        for (const auto& netClass : project.netClasses()) {
            if (netClass.name == className && netClass.pcbColor) {
                return parseColour(*netClass.pcbColor);
            }
        }
        return std::nullopt;
    }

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
    /// its copper, a layer a page, to `output`, coloured as `colours` asks.
    /// Returns success.
    bool plotCopper(const fs::path& input, const fs::path& output, const kicad::ReadOptions& options, bool refill,
                    const CopperColours& colours) {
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
        if (refill && !refillZones(board, environment, rules ? &*rules : nullptr, input)) {
            return false;
        }

        struct Layer {
            std::string name;
            std::map<Rgb, std::vector<kicad::geo::BRep2d>> shapes;  ///< By fill.
            std::size_t parts = 0;
            std::vector<kicad::geo::BRep2d> holes;
        };
        StageTimer finding("find copper");
        std::vector<Layer> layers;
        bool ok = true;
        std::optional<kicad::geo::Box2d> extent;
        for (const auto& definition : board.layers()) {
            if (!definition.name.ends_with(".Cu")) {
                continue;
            }
            Layer& layer = layers.emplace_back(Layer{definition.name, {}, 0, {}});
            Rgb layerFill = copperColour;
            if (colours.layers) {
                layerFill = stackupColour(board, definition.name).value_or(layerPalette[(layers.size() - 1) % layerPalette.size()]);
            }
            for (const auto& item : board.items()) {
                auto parts = board.copperShapes(item, layer.name, environment);
                if (!parts) {
                    logError(copperLogger, input, parts.error());
                    ok = false;
                    continue;
                }
                for (auto& part : *parts) {
                    const kicad::geo::Box2d box = part.shape.boundingBox();
                    extent = extent ? kicad::geo::Box2d{kicad::Vector2d(std::min(extent->min().x(), box.min().x()), std::min(extent->min().y(), box.min().y())),
                                                   kicad::Vector2d(std::max(extent->max().x(), box.max().x()), std::max(extent->max().y(), box.max().y()))}
                                    : box;
                    std::optional<Rgb> fill;
                    if (colours.nets && project && part.net && !part.net->name.empty()) {
                        fill = netColour(*project, *part.net);
                    }
                    layer.shapes[fill.value_or(layerFill)].push_back(std::move(part.shape));
                    ++layer.parts;
                }
                auto holes = board.holeShape(item, layer.name);
                if (!holes) {
                    logError(copperLogger, input, holes.error());
                    ok = false;
                } else if (!holes->loops.empty()) {
                    layer.holes.push_back(std::move(*holes));
                }
            }
        }
        finding.stop();
        if (layers.empty()) {
            copperLogger.error("{}: the board has no copper layers", input.string());
            return false;
        }

        // A4 landscape, the copper fitted inside a margin, the same on every page.
        constexpr double width = 842.0;
        constexpr double height = 595.0;
        constexpr double margin = 36.0;
        const kicad::geo::Box2d box = extent.value_or(kicad::geo::Box2d{kicad::Vector2d(0.0), kicad::Vector2d(1.0)});
        const double spanX = std::max(box.max().x() - box.min().x(), 1e-3);
        const double spanY = std::max(box.max().y() - box.min().y(), 1e-3);
        const double scale = std::min((width - 2 * margin) / spanX, (height - 2 * margin - 18.0) / spanY);
        const kicad::Vector2d origin(box.min().x() - (width / scale - spanX) / 2.0, box.min().y() - (height / scale - spanY) / 2.0 + 9.0 / scale);

        StageTimer drawing("draw pages");
        std::vector<std::pair<std::string, std::string>> pages;
        for (const auto& layer : layers) {
            PagePath path{scale, origin, height, {}};
            for (const auto& [fill, shapes] : layer.shapes) {
                path.out += pdfNumber(fill[0]) + ' ' + pdfNumber(fill[1]) + ' ' + pdfNumber(fill[2]) + " rg\n";
                for (const auto& shape : shapes) {
                    path.add(shape);
                }
                path.out += "f\n";
            }
            if (!layer.holes.empty()) {
                path.out += pdfNumber(holeColour[0]) + ' ' + pdfNumber(holeColour[1]) + ' ' + pdfNumber(holeColour[2]) + " rg\n";
                for (const auto& hole : layer.holes) {
                    path.add(hole);
                }
                path.out += "f\n";
            }
            char ruler[64];
            std::snprintf(ruler, sizeof ruler, " (%zu parts, 1 mm = %.2f pt)", layer.parts, scale);
            pages.emplace_back(layer.name + ruler, std::move(path.out));
        }
        drawing.stop();
        if (!timed("write " + output.string(), [&] { return writePdf(output, pages, width, height); })) {
            writeLogger.error("{}: could not be written", output.string());
            return false;
        }
        writeLogger.info("{} -> {} ({} layer(s))", input.string(), output.string(), layers.size());
        return ok;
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
    if (command == "copper") {
        CopperColours colours;
        bool refill = false;
        std::vector<std::string_view> files;
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (args[i] == "--refill-zones") {
                refill = true;
            } else if (args[i] == "--layer-colours") {
                colours.layers = true;
            } else if (args[i] == "--net-colours") {
                colours.nets = true;
            } else if (args[i] == "--project" && i + 1 < args.size()) {
                colours.project = fs::path(args[++i]);
            } else {
                files.push_back(args[i]);
            }
        }
        if (files.size() == 2) {
            return plotCopper(fs::path(files[0]), fs::path(files[1]), options, refill, colours) ? EXIT_SUCCESS : EXIT_FAILURE;
        }
    }
    return usage();
}
