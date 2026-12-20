/// @file
/// Board::postScriptData and Board::exportPostScript: a board's layers drawn
/// as a DSC-conforming PostScript document, a page for each layer group.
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
#include "Detail/Drawing.hpp"
#include "Detail/Files.hpp"
#include "QiCad/Board.hpp"

namespace qicad {

    namespace {

        /// How near Béziers standing in for an offset edge, which the format
        /// can't hold, keep to it: 10 nm, in millimetres.
        constexpr double offsetError = 1e-5;

        using detail::DrawnPage;
        using detail::StrokeStyle;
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

            /// `edges` as one subpath, closed when `close`.
            void run(const std::vector<geo::BRep2d::Edge>& edges, bool close) {
                if (edges.empty()) {
                    return;
                }
                point(geo::BRep2d::startPoint(edges.front()));
                out += "moveto\n";
                for (const auto& edge : edges) {
                    std::visit(
                        [&](const auto& e) {
                            using E = std::decay_t<decltype(e)>;
                            if constexpr (std::is_same_v<E, geo::Arc<double>>) {
                                arc(e.center, e.radius, e.start.radians(), e.sweep.radians());
                            } else if constexpr (std::is_same_v<E, geo::EllipseArc<double>>) {
                                ellipse(e.center, e.radii, e.rotation.radians(), e.start.radians(), e.sweep.radians());
                            } else if constexpr (std::is_same_v<E, geo::OffsetCurve<double>>) {
                                // No offsets here: Béziers within 10 nm of it.
                                for (const auto& piece : e.toBezier(offsetError)) {
                                    point(piece.control1);
                                    point(piece.control2);
                                    point(piece.end);
                                    out += "curveto\n";
                                }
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
                if (close) {
                    out += "closepath\n";
                }
            }

            void add(const geo::BRep2d& shape) {
                // An open loop keeps its ends when stroked; filling closes it regardless.
                for (const auto& loop : shape.loops) {
                    run(loop.edges, loop.closed());
                }
            }

            void add(const geo::Path2d& shape) {
                run(shape.edges, false);
            }
        };

        /// The operators that change the stroke style from `current` to
        /// `style`, lengths scaled by `scale`; `current` becomes `style`.
        std::string select(const StrokeStyle& style, StrokeStyle& current, double scale) {
            std::string out;
            if (style.cap != current.cap) {
                out += std::to_string(static_cast<int>(style.cap)) + " setlinecap\n";
            }
            if (style.join != current.join) {
                out += std::to_string(static_cast<int>(style.join)) + " setlinejoin\n";
            }
            if (style.mitreLimit != current.mitreLimit) {
                out += drawingNumber(std::max(style.mitreLimit, 1.0)) + " setmiterlimit\n";
            }
            if (style.dashed() != current.dashed() || (style.dashed() && (style.dashes != current.dashes || style.dashOffset != current.dashOffset))) {
                out += '[';
                if (style.dashed()) {
                    for (std::size_t i = 0; i < style.dashes.size(); ++i) {
                        out += (i == 0 ? "" : " ") + drawingNumber(std::max(style.dashes[i], 0.0) * scale);
                    }
                }
                out += "] " + drawingNumber(style.dashed() ? style.dashOffset * scale : 0.0) + " setdash\n";
            }
            current = style;
            return out;
        }

        /// The operator that selects `color`.  PostScript has no opacity, so
        /// its alpha is dropped and see-through shapes are drawn opaque.
        std::string select(const Color4f& color) {
            return drawingNumber(color[0] / 255.0) + ' ' + drawingNumber(color[1] / 255.0) + ' ' + drawingNumber(color[2] / 255.0) + " setrgbcolor\n";
        }

        /// `drawing` as PostScript, its glyphs as procedures G0, G1, ...
        /// that fill them in the current colour, y up.
        std::vector<std::uint8_t> postScriptFile(const detail::Drawing& drawing) {
            // The document's bounding box holds every page; each page whose
            // size differs from the one before sets its own.
            double widest = 0.0;
            double tallest = 0.0;
            for (const DrawnPage& page : drawing.pages) {
                widest = std::max(widest, page.width);
                tallest = std::max(tallest, page.height);
            }
            const auto pageSize = [](const DrawnPage& page) {
                return "<< /PageSize [" + drawingNumber(page.width) + ' ' + drawingNumber(page.height) + "] >> setpagedevice\n";
            };
            std::string file = "%!PS-Adobe-3.0\n%%Creator: qicad\n%%LanguageLevel: 2\n%%BoundingBox: 0 0 " +
                               std::to_string(static_cast<long>(std::ceil(widest))) + ' ' + std::to_string(static_cast<long>(std::ceil(tallest))) +
                               "\n%%HiResBoundingBox: 0 0 " + drawingNumber(widest) + ' ' + drawingNumber(tallest) + "\n%%Pages: " + std::to_string(drawing.pages.size()) +
                               "\n%%DocumentNeededResources: font Helvetica\n%%EndComments\n%%BeginProlog\n";
            for (std::size_t i = 0; i < drawing.glyphs.size(); ++i) {
                PostScriptPath path{PageMapping{1.0, Vector2d(0.0), 0.0}, {}};
                path.add(drawing.glyphs[i]);
                file += "/G" + std::to_string(i) + " {\n" + path.out + "fill\n} bind def\n";
            }
            // Names and links as pdfmarks, which a PDF distiller reads and a
            // printer, without pdfmark, discards.
            const bool marked = std::ranges::any_of(drawing.pages, [](const DrawnPage& page) {
                return !page.name.empty() || !page.places.empty() || std::ranges::any_of(page.annotations, [](const DrawnPage::Annotation& a) { return !std::holds_alternative<DrawnPage::Popup>(a); });
            });
            if (marked) {
                file += "/pdfmark where { pop } { userdict /pdfmark /cleartomark load put } ifelse\n";
            }
            file += "%%EndProlog\n%%BeginSetup\n" + (drawing.pages.empty() ? std::string() : pageSize(drawing.pages.front())) + "%%EndSetup\n";

            for (std::size_t p = 0; p < drawing.pages.size(); ++p) {
                const DrawnPage& page = drawing.pages[p];
                const PageMapping& mapping = page.mapping;
                const double scale = mapping.scale;
                const std::string width = drawingNumber(page.width);
                const std::string height = drawingNumber(page.height);
                // The mapping as a matrix, for placing glyphs.
                const geo::Matrix3x3d toPage = geo::translationMatrix(Vector2d(0.0, mapping.pageHeight)) * geo::scaleMatrix(Vector2d(scale, -scale)) *
                                               geo::translationMatrix(Vector2d(-mapping.origin.x(), -mapping.origin.y()));
                file += "%%Page: " + std::to_string(p + 1) + ' ' + std::to_string(p + 1) + '\n';
                // Outside the page's save, so that its restore keeps the size.
                if (p > 0 && (page.width != drawing.pages[p - 1].width || page.height != drawing.pages[p - 1].height)) {
                    file += "%%PageBoundingBox: 0 0 " + std::to_string(static_cast<long>(std::ceil(page.width))) + ' ' +
                            std::to_string(static_cast<long>(std::ceil(page.height))) + "\n%%BeginPageSetup\n" + pageSize(page) + "%%EndPageSetup\n";
                }
                file += "save\n";
                PostScriptPath path{mapping, {}};
                // Each page starts in the default stroke style, which its restore brings back.
                StrokeStyle style;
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
                                path.out += select(op.style, style, scale);
                                std::visit([&](const auto& shape) { path.add(shape); }, op.shape);
                                path.out += drawingNumber(op.width * scale) + " setlinewidth stroke\n";
                            } else if constexpr (std::is_same_v<O, DrawnPage::Hatch>) {
                                path.out += "gsave\n";
                                // Hatching is drawn in the plain style, undone with the rest by grestore.
                                StrokeStyle inside = style;
                                path.out += select(StrokeStyle{}, inside, scale);
                                path.add(op.region);
                                path.out += "clip newpath\n";
                                for (const auto& [from, to] : op.lines) {
                                    path.point(from);
                                    path.out += "moveto ";
                                    path.point(to);
                                    path.out += "lineto\n";
                                }
                                path.out += drawingNumber(op.width * scale) + " setlinewidth stroke\ngrestore\n";
                            } else if constexpr (std::is_same_v<O, DrawnPage::Image>) {
                                // No opacity: see-through pixels, and a faded image's, are blended with the background.
                                const detail::DecodedImage& pixels = drawing.images[op.image].pixels;
                                const geo::Matrix3x3d m = toPage * op.matrix;
                                const std::string w = std::to_string(pixels.width);
                                const std::string h = std::to_string(pixels.height);
                                path.out += "gsave [" + drawingNumber(m[0, 0]) + ' ' + drawingNumber(m[0, 1]) + ' ' + drawingNumber(m[1, 0]) + ' ' +
                                            drawingNumber(m[1, 1]) + ' ' + drawingNumber(m[2, 0]) + ' ' + drawingNumber(m[2, 1]) + "] concat\n" + w + ' ' + h +
                                            " 8 [" + w + " 0 0 " + h + " 0 0] currentfile /ASCIIHexDecode filter false 3 colorimage\n";
                                constexpr std::string_view hex = "0123456789abcdef";
                                std::size_t column = 0;
                                for (std::size_t at = 0; at + 3 < pixels.rgba.size(); at += 4) {
                                    const double a = pixels.rgba[at + 3] / 255.0 * op.opacity.value_or(1.0);
                                    for (std::size_t c = 0; c < 3; ++c) {
                                        const auto v = static_cast<unsigned>(std::lround(pixels.rgba[at + c] * a + drawing.background[c] * (1.0 - a)));
                                        path.out += hex[(v >> 4U) & 0xFU];
                                        path.out += hex[v & 0xFU];
                                    }
                                    if (++column == 12) {
                                        path.out += '\n';
                                        column = 0;
                                    }
                                }
                                path.out += ">\ngrestore\n";
                            } else if constexpr (std::is_same_v<O, DrawnPage::Glyph>) {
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
                // The page's name, if it is the first page with it, and its links.
                if (!page.name.empty() && detail::namedPage(drawing, page.name) == p) {
                    file += "[ /Dest (" + postScriptString(page.name) + ") cvn /View [/Fit] /DEST pdfmark\n";
                }
                for (const auto& place : page.places) {
                    if (!place.name.empty() && detail::namedPage(drawing, place.name) == p && place.name != page.name) {
                        const detail::ZoomedView v = detail::zoomedView(page, place.box);
                        file += "[ /Dest (" + postScriptString(place.name) + ") cvn /View [/XYZ " + drawingNumber(v.left) + ' ' + drawingNumber(v.top) + ' ' +
                                drawingNumber(v.zoom) + "] /DEST pdfmark\n";
                    }
                }
                for (const auto& annotation : page.annotations) {
                    const auto rect = [&](const geo::Box2d& box) {
                        const Vector2d a = mapping(box.min());
                        const Vector2d b = mapping(box.max());
                        return "[ /Rect [" + drawingNumber(std::min(a.x(), b.x())) + ' ' + drawingNumber(std::min(a.y(), b.y())) + ' ' +
                               drawingNumber(std::max(a.x(), b.x())) + ' ' + drawingNumber(std::max(a.y(), b.y())) + "] /Border [0 0 0] ";
                    };
                    if (const auto* link = std::get_if<DrawnPage::Link>(&annotation)) {
                        file += rect(link->box) + "/Action << /Subtype /URI /URI (" + postScriptString(link->uri) + ") >> /Subtype /Link /ANN pdfmark\n";
                    } else if (const auto* to = std::get_if<DrawnPage::PageLink>(&annotation); to && detail::namedPage(drawing, to->page)) {
                        file += rect(to->box) + "/Dest (" + postScriptString(to->page) + ") cvn /Subtype /Link /ANN pdfmark\n";
                    }
                }
                file += select(page.titleColour) + "/Helvetica findfont 12 scalefont setfont 18 " + drawingNumber(page.height - 24) + " moveto (" +
                        postScriptString(page.title) + ") show\nrestore\nshowpage\n";
            }
            file += "%%Trailer\n%%EOF\n";
            return {file.begin(), file.end()};
        }

    }  // namespace

    std::vector<std::uint8_t> detail::drawingPostScript(const detail::Drawing& drawing) {
        return postScriptFile(drawing);
    }

    Result<std::vector<std::uint8_t>> Board::postScriptData(const Environment& environment, const CustomRules* rules) const {
        auto drawing = detail::drawBoard(*this, environment, rules, FootprintPopupStyleNone);
        if (!drawing) {
            return std::unexpected(drawing.error());
        }
        return postScriptFile(*drawing);
    }

    Result<void> Board::exportPostScript(const std::filesystem::path& outPath, const Environment& environment, const CustomRules* rules) const {
        auto data = postScriptData(environment, rules);
        if (!data) {
            return std::unexpected(data.error());
        }
        return detail::writeFileAtomically(outPath, std::string(data->begin(), data->end()));
    }

}  // namespace qicad
