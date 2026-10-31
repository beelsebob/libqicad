// kicad_rw_tool: validate or round-trip KiCad files, or plot a board's copper.
//
//   kicad_rw_tool validate [--lenient] FILE|DIRECTORY...
//   kicad_rw_tool roundtrip [--lenient] INPUT OUTPUT
//   kicad_rw_tool copper [--lenient] BOARD.kicad_pcb OUTPUT.pdf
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
// `copper` writes a PDF with a page for each copper layer, in stack order,
// showing every item's copper there (Board::copperShapes()) at one scale
// across the pages, each part filled by the non-zero winding rule.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <numbers>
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
                     "  kicad_rw_tool roundtrip [--lenient] INPUT OUTPUT\n"
                     "  kicad_rw_tool copper [--lenient] BOARD.kicad_pcb OUTPUT.pdf\n";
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

    /// Writes `pages` (each a title and its loops) as a PDF of pages
    /// `width` by `height` points.
    bool writePdf(const fs::path& output, const std::vector<std::pair<std::string, std::string>>& pages, double width, double height) {
        std::vector<std::string> objects;  // object n + 1, without its header
        objects.emplace_back("<< /Type /Catalog /Pages 2 0 R >>");
        objects.emplace_back();  // the page tree, once its kids are known
        objects.emplace_back("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>");
        std::string kids;
        for (const auto& [title, path] : pages) {
            const std::string content = "0.72 0.45 0.2 rg\n" + path + "f\nBT /F1 12 Tf 0 0 0 rg 18 " + pdfNumber(height - 24) + " Td (" + pdfString(title) + ") Tj ET\n";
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

    /// Reads the board at `input` and writes its copper, a layer a page, to
    /// `output`.  Returns success.
    bool plotCopper(const fs::path& input, const fs::path& output, const kicad::ReadOptions& options) {
        auto result = kicad::Board::read(input, options);
        if (!result) {
            printError(input, result.error());
            return false;
        }
        printDiagnostics(input, *result);
        const kicad::Board& board = result->value;
        kicad::Environment environment;
        environment.board = &board;
        environment.boardPath = input;

        struct Layer {
            std::string name;
            std::vector<kicad::geo::BRep2d> shapes;
        };
        std::vector<Layer> layers;
        bool ok = true;
        std::optional<kicad::geo::Box2d> extent;
        for (const auto& definition : board.layers()) {
            if (!definition.name.ends_with(".Cu")) {
                continue;
            }
            Layer& layer = layers.emplace_back(Layer{definition.name, {}});
            for (const auto& item : board.items()) {
                auto parts = board.copperShapes(item, layer.name, environment);
                if (!parts) {
                    printError(input, parts.error());
                    ok = false;
                    continue;
                }
                for (auto& part : *parts) {
                    const kicad::geo::Box2d box = part.shape.boundingBox();
                    extent = extent ? kicad::geo::Box2d{kicad::Vector2d(std::min(extent->min().x(), box.min().x()), std::min(extent->min().y(), box.min().y())),
                                                   kicad::Vector2d(std::max(extent->max().x(), box.max().x()), std::max(extent->max().y(), box.max().y()))}
                                    : box;
                    layer.shapes.push_back(std::move(part.shape));
                }
            }
        }
        if (layers.empty()) {
            std::cerr << input.string() << ": the board has no copper layers\n";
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

        std::vector<std::pair<std::string, std::string>> pages;
        for (const auto& layer : layers) {
            PagePath path{scale, origin, height, {}};
            for (const auto& shape : layer.shapes) {
                path.add(shape);
            }
            char ruler[64];
            std::snprintf(ruler, sizeof ruler, " (%zu parts, 1 mm = %.2f pt)", layer.shapes.size(), scale);
            pages.emplace_back(layer.name + ruler, std::move(path.out));
        }
        if (!writePdf(output, pages, width, height)) {
            std::cerr << output.string() << ": could not be written\n";
            return false;
        }
        std::cout << input.string() << " -> " << output.string() << " (" << layers.size() << " layer(s))\n";
        return ok;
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
    if (command == "copper" && args.size() == 2) {
        return plotCopper(fs::path(args[0]), fs::path(args[1]), options) ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    return usage();
}
