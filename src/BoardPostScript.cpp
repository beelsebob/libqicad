// Board::postScriptData and Board::exportPostScript: a board's layers drawn
// as a DSC-conforming PostScript document, a page for each layer group.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>
#include <vector>

#include "Detail/BoardDrawing.hpp"
#include "Detail/Files.hpp"
#include "KiCad/Board.hpp"

namespace kicad {

    namespace {

        using detail::DrawnPage;
        using detail::PageMapping;
        using detail::drawingNumber;

        /// A string for a PostScript literal: its delimiters escaped, and
        /// bytes outside printable ASCII in octal.
        std::string postScriptString(std::string_view text) {
            std::string out;
            for (const char c : text) {
                const auto byte = static_cast<unsigned char>(c);
                if (c == '(' || c == ')' || c == '\\') {
                    out += '\\';
                    out += c;
                } else if (byte < 0x20 || byte > 0x7e) {
                    char escaped[8];
                    std::snprintf(escaped, sizeof escaped, "\\%03o", byte);
                    out += escaped;
                } else {
                    out += c;
                }
            }
            return out;
        }

        /// Draws loops as a PostScript path.  Circular arcs are drawn exactly
        /// by `arc` and `arcn`; elliptical ones as cubics of at most a
        /// quarter turn each.
        struct PostScriptPath {
            PageMapping mapping;
            std::string out;

            void point(const Vector2d& p) {
                const Vector2d q = mapping(p);
                out += drawingNumber(q.x()) + ' ' + drawingNumber(q.y()) + ' ';
            }

            void ellipse(const Vector2d& center, const Vector2d& radii, double rotation, double start, double sweep) {
                const auto at = [&](double ux, double uy) {
                    const double along = radii.x() * ux;
                    const double across = radii.y() * uy;
                    return center + Vector2d(along * std::cos(rotation) - across * std::sin(rotation), along * std::sin(rotation) + across * std::cos(rotation));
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
                    out += "curveto\n";
                }
            }

            /// The circle about `center` of `radius` from angle `start` through
            /// `sweep` (radians, drawing coordinates).  The page's y is flipped,
            /// so angles change sign and a positive sweep runs clockwise.
            void arc(const Vector2d& center, double radius, double start, double sweep) {
                const double toDegrees = 180.0 / std::numbers::pi;
                point(center);
                out += drawingNumber(radius * mapping.scale) + ' ' + drawingNumber(-start * toDegrees) + ' ' + drawingNumber(-(start + sweep) * toDegrees) +
                       (sweep > 0.0 ? " arcn\n" : " arc\n");
            }

            void add(const geo::BRep2d& shape) {
                for (const auto& loop : shape.loops) {
                    if (loop.edges.empty()) {
                        continue;
                    }
                    point(geo::BRep2d::startPoint(loop.edges.front()));
                    out += "moveto\n";
                    for (const auto& edge : loop.edges) {
                        std::visit(
                            [&](const auto& e) {
                                using E = std::decay_t<decltype(e)>;
                                if constexpr (std::is_same_v<E, geo::Arc<double>>) {
                                    arc(e.center, e.radius, e.start.radians(), e.sweep.radians());
                                } else if constexpr (std::is_same_v<E, geo::EllipseArc<double>>) {
                                    ellipse(e.center, e.radii, e.rotation.radians(), e.start.radians(), e.sweep.radians());
                                } else if constexpr (requires { e.control1; }) {
                                    point(e.control1);
                                    point(e.control2);
                                    point(e.end);
                                    out += "curveto\n";
                                } else {
                                    point(e.end);
                                    out += "lineto\n";
                                }
                            },
                            edge);
                    }
                    // An open loop keeps its ends when stroked; filling closes it regardless.
                    if (loop.closed()) {
                        out += "closepath\n";
                    }
                }
            }
        };

        /// The operator that selects `color`.  PostScript has no opacity, so
        /// its alpha is dropped and see-through shapes are drawn opaque.
        std::string select(const Color4f& color) {
            return drawingNumber(color[0] / 255.0) + ' ' + drawingNumber(color[1] / 255.0) + ' ' + drawingNumber(color[2] / 255.0) + " setrgbcolor\n";
        }

        /// `drawing` as PostScript, its glyphs as procedures G0, G1, ...
        /// that fill them in the current colour, y up.
        std::vector<std::uint8_t> postScriptFile(const detail::BoardDrawing& drawing) {
            const PageMapping& mapping = drawing.mapping;
            const double scale = mapping.scale;
            const std::string width = drawingNumber(drawing.width);
            const std::string height = drawingNumber(drawing.height);
            std::string file = "%!PS-Adobe-3.0\n%%Creator: kicad_rw\n%%LanguageLevel: 2\n%%BoundingBox: 0 0 " +
                               std::to_string(static_cast<long>(std::ceil(drawing.width))) + ' ' + std::to_string(static_cast<long>(std::ceil(drawing.height))) +
                               "\n%%HiResBoundingBox: 0 0 " + width + ' ' + height + "\n%%Pages: " + std::to_string(drawing.pages.size()) +
                               "\n%%DocumentNeededResources: font Helvetica\n%%EndComments\n%%BeginProlog\n";
            for (std::size_t i = 0; i < drawing.glyphs.size(); ++i) {
                PostScriptPath path{PageMapping{1.0, Vector2d(0.0), 0.0}, {}};
                path.add(drawing.glyphs[i]);
                file += "/G" + std::to_string(i) + " {\n" + path.out + "fill\n} bind def\n";
            }
            file += "%%EndProlog\n%%BeginSetup\n<< /PageSize [" + width + ' ' + height + "] >> setpagedevice\n%%EndSetup\n";

            // The mapping as a matrix, for placing glyphs.
            const geo::Matrix3x3d toPage = geo::translationMatrix(Vector2d(0.0, mapping.pageHeight)) * geo::scaleMatrix(Vector2d(scale, -scale)) *
                                           geo::translationMatrix(Vector2d(-mapping.origin.x(), -mapping.origin.y()));
            for (std::size_t p = 0; p < drawing.pages.size(); ++p) {
                const DrawnPage& page = drawing.pages[p];
                file += "%%Page: " + std::to_string(p + 1) + ' ' + std::to_string(p + 1) + "\nsave\n";
                PostScriptPath path{mapping, {}};
                path.out += select(drawing.background) + "0 0 " + width + ' ' + height + " rectfill\n";
                for (const auto& operation : page.operations) {
                    std::visit(
                        [&](const auto& op) {
                            using O = std::decay_t<decltype(op)>;
                            if constexpr (std::is_same_v<O, DrawnPage::SetColour>) {
                                path.out += select(op.color);
                            } else if constexpr (std::is_same_v<O, DrawnPage::Fill>) {
                                path.add(op.shape);
                                path.out += "fill\n";
                            } else if constexpr (std::is_same_v<O, DrawnPage::Stroke>) {
                                path.add(op.shape);
                                path.out += drawingNumber(op.width * scale) + " setlinewidth stroke\n";
                            } else if constexpr (std::is_same_v<O, DrawnPage::Hatch>) {
                                path.out += "gsave\n";
                                path.add(op.region);
                                path.out += "clip newpath\n";
                                for (const auto& [from, to] : op.lines) {
                                    path.point(from);
                                    path.out += "moveto ";
                                    path.point(to);
                                    path.out += "lineto\n";
                                }
                                path.out += drawingNumber(op.width * scale) + " setlinewidth stroke\ngrestore\n";
                            } else {
                                // Glyph shapes are drawn with y flipped, as page points are.
                                const geo::Matrix3x3d m = toPage * op.matrix * geo::scaleMatrix(Vector2d(1.0, -1.0));
                                path.out += "gsave [" + drawingNumber(m[0, 0]) + ' ' + drawingNumber(m[0, 1]) + ' ' + drawingNumber(m[1, 0]) + ' ' +
                                            drawingNumber(m[1, 1]) + ' ' + drawingNumber(m[2, 0]) + ' ' + drawingNumber(m[2, 1]) + "] concat G" +
                                            std::to_string(op.glyph) + " grestore\n";
                            }
                        },
                        operation);
                }
                file += path.out;
                file += select(page.titleColour) + "/Helvetica findfont 12 scalefont setfont 18 " + drawingNumber(drawing.height - 24) + " moveto (" +
                        postScriptString(page.title) + ") show\nrestore\nshowpage\n";
            }
            file += "%%Trailer\n%%EOF\n";
            return {file.begin(), file.end()};
        }

    }  // namespace

    Result<std::vector<std::uint8_t>> Board::postScriptData(const Environment& environment) const {
        auto drawing = detail::drawBoard(*this, environment, FootprintPopupStyleNone);
        if (!drawing) {
            return std::unexpected(drawing.error());
        }
        return postScriptFile(*drawing);
    }

    Result<void> Board::exportPostScript(const std::filesystem::path& outPath, const Environment& environment) const {
        auto data = postScriptData(environment);
        if (!data) {
            return std::unexpected(data.error());
        }
        return detail::writeFileAtomically(outPath, std::string(data->begin(), data->end()));
    }

}  // namespace kicad
