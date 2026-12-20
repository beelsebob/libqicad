/// @file
/// Board::svgData and Board::exportSvg: one layer group of a board drawn as
/// an SVG.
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
        using detail::drawingNumber;

        /// `text` escaped for XML character data and attribute values.
        std::string xmlEscaped(std::string_view text) {
            std::string out;
            for (const char c : text) {
                switch (c) {
                case '&': out += "&amp;"; break;
                case '<': out += "&lt;"; break;
                case '>': out += "&gt;"; break;
                case '"': out += "&quot;"; break;
                default: out += c;
                }
            }
            return out;
        }

        /// Maps drawing coordinates onto the SVG's, in points, y down: the
        /// PDF's mapping with y measured from the top.
        struct SvgMapping {
            double scale = 1.0;
            Vector2d origin;

            [[nodiscard]] Vector2d operator()(const Vector2d& p) const { return (p - origin) * scale; }
        };

        /// Draws loops as SVG path data.  Arcs, circular and elliptical, are
        /// drawn exactly, each cut into pieces of at most a half turn so that
        /// none is a whole circle or needs the large-arc flag.
        struct SvgPath {
            SvgMapping mapping;
            std::string out;

            void point(const Vector2d& p) {
                const Vector2d q = mapping(p);
                out += drawingNumber(q.x()) + ' ' + drawingNumber(q.y()) + ' ';
            }

            /// The ellipse (`center`, `radii`, turned by `rotation` radians)
            /// from parametric angle `start` through `sweep`.  The mapping
            /// neither turns nor mirrors, so the rotation and sweep carry over.
            void ellipse(const Vector2d& center, const Vector2d& radii, double rotation, double start, double sweep) {
                const auto at = [&](double t) {
                    const double along = radii.x() * std::cos(t);
                    const double across = radii.y() * std::sin(t);
                    return center + Vector2d(along * std::cos(rotation) - across * std::sin(rotation), along * std::sin(rotation) + across * std::cos(rotation));
                };
                const int pieces = std::max(1, static_cast<int>(std::ceil(std::abs(sweep) / std::numbers::pi - 1e-9)));
                const double step = sweep / pieces;
                for (int i = 1; i <= pieces; ++i) {
                    out += "A " + drawingNumber(radii.x() * mapping.scale) + ' ' + drawingNumber(radii.y() * mapping.scale) + ' ' +
                           drawingNumber(rotation * 180.0 / std::numbers::pi) + " 0 " + (sweep > 0.0 ? "1 " : "0 ");
                    point(at(start + step * i));
                }
            }

            /// `edges` as one subpath, closed when `close`.
            void run(const std::vector<geo::BRep2d::Edge>& edges, bool close) {
                if (edges.empty()) {
                    return;
                }
                out += "M ";
                point(geo::BRep2d::startPoint(edges.front()));
                for (const auto& edge : edges) {
                    std::visit(
                        [&](const auto& e) {
                            using E = std::decay_t<decltype(e)>;
                            if constexpr (std::is_same_v<E, geo::Arc<double>>) {
                                ellipse(e.center, Vector2d(e.radius), 0.0, e.start.radians(), e.sweep.radians());
                            } else if constexpr (std::is_same_v<E, geo::EllipseArc<double>>) {
                                ellipse(e.center, e.radii, e.rotation.radians(), e.start.radians(), e.sweep.radians());
                            } else if constexpr (std::is_same_v<E, geo::OffsetCurve<double>>) {
                                // No offsets here: Béziers within 10 nm of it.
                                for (const auto& piece : e.toBezier(offsetError)) {
                                    out += "C ";
                                    point(piece.control1);
                                    point(piece.control2);
                                    point(piece.end);
                                }
                            } else if constexpr (requires { e.control1; }) {
                                out += "C ";
                                point(e.control1);
                                point(e.control2);
                                point(e.end);
                            } else {
                                out += "L ";
                                point(e.end);
                            }
                        },
                        edge);
                }
                if (close) {
                    out += "Z ";
                }
            }

            void add(const geo::BRep2d& shape) {
                // An open loop keeps its ends when stroked; filling closes it regardless.
                for (const auto& loop : shape.loops) {
                    run(loop.edges, loop.closed());
                }
                finish();
            }

            void add(const geo::Path2d& shape) {
                run(shape.edges, false);
                finish();
            }

            /// Ends the path data, dropping its trailing space.
            void finish() {
                if (!out.empty() && out.back() == ' ') {
                    out.pop_back();
                }
            }
        };

        /// The attributes giving a stroke `style`, lengths scaled by `scale`:
        /// none for the default style, the root having set its mitre limit.
        std::string svgStrokeStyle(const StrokeStyle& style, double scale) {
            static constexpr const char* caps[] = {"butt", "round", "square"};
            static constexpr const char* joins[] = {"miter", "round", "bevel"};
            std::string out;
            if (style.cap != StrokeStyle::Cap::butt) {
                out += " stroke-linecap=\"" + std::string(caps[static_cast<int>(style.cap)]) + '"';
            }
            if (style.join != StrokeStyle::Join::mitre) {
                out += " stroke-linejoin=\"" + std::string(joins[static_cast<int>(style.join)]) + '"';
            } else if (style.mitreLimit != StrokeStyle{}.mitreLimit) {
                out += " stroke-miterlimit=\"" + drawingNumber(std::max(style.mitreLimit, 1.0)) + '"';
            }
            if (style.dashed()) {
                out += " stroke-dasharray=\"";
                for (std::size_t i = 0; i < style.dashes.size(); ++i) {
                    out += (i == 0 ? "" : " ") + drawingNumber(std::max(style.dashes[i], 0.0) * scale);
                }
                out += '"';
                if (style.dashOffset != 0.0) {
                    out += " stroke-dashoffset=\"" + drawingNumber(style.dashOffset * scale) + '"';
                }
            }
            return out;
        }

        /// `color`'s red, green and blue as `#rrggbb`.
        std::string svgColour(const Color4f& color) {
            const auto channel = [&](std::size_t i) { return static_cast<unsigned>(std::lround(std::clamp(color[i], 0.0f, 255.0f))); };
            char buffer[8];
            std::snprintf(buffer, sizeof buffer, "#%02x%02x%02x", channel(0), channel(1), channel(2));
            return buffer;
        }

        /// `prefix`-opacity for `color`'s alpha, when it is see-through.
        std::string svgOpacity(const Color4f& color, std::string_view prefix) {
            const float alpha = std::clamp(color[3], 0.0f, 1.0f);
            return alpha < 1.0f ? ' ' + std::string(prefix) + "-opacity=\"" + drawingNumber(alpha) + '"' : std::string();
        }

        /// Page `page` of `drawing` as an SVG of its size in points, its
        /// glyphs (those it places) as paths `#g0`, `#g1`, ... in `<defs>`, and its
        /// popups as `<title>`s of transparent boxes, shown on hover, and its
        /// links as `<a>`s round such boxes, a page link leading to `pageFile`
        /// of its page's index (or left out without `pageFile`).
        std::vector<std::uint8_t> svgFile(const detail::Drawing& drawing, const DrawnPage& page, const std::function<std::string(std::size_t)>& pageFile) {
            const double scale = page.mapping.scale;
            const SvgMapping mapping{scale, page.mapping.origin};
            const std::string width = drawingNumber(page.width);
            const std::string height = drawingNumber(page.height);
            std::string file = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<svg xmlns=\"http://www.w3.org/2000/svg\" xmlns:xlink=\"http://www.w3.org/1999/xlink\" width=\"" +
                               width + "pt\" height=\"" + height + "pt\" viewBox=\"0 0 " + width + ' ' + height +
                               "\" stroke-miterlimit=\"10\">\n<title>" + xmlEscaped(page.title) + "</title>\n";

            std::vector<bool> used(drawing.glyphs.size(), false);
            for (const auto& operation : page.operations) {
                if (const auto* glyph = std::get_if<DrawnPage::Glyph>(&operation)) {
                    used[glyph->glyph] = true;
                }
            }
            std::string defs;
            for (std::size_t i = 0; i < drawing.glyphs.size(); ++i) {
                if (used[i]) {
                    SvgPath path{SvgMapping{1.0, Vector2d(0.0)}, {}};
                    path.add(drawing.glyphs[i]);
                    defs += "<path id=\"g" + std::to_string(i) + "\" d=\"" + path.out + "\"/>\n";
                }
            }
            if (!defs.empty()) {
                file += "<defs>\n" + defs + "</defs>\n";
            }

            file += "<rect width=\"" + width + "\" height=\"" + height + "\" fill=\"" + svgColour(drawing.background) + '"' +
                    svgOpacity(drawing.background, "fill") + "/>\n";
            // The mapping as a matrix, for placing glyphs.
            const geo::Matrix3x3d toPage = geo::scaleMatrix(Vector2d(scale, scale)) * geo::translationMatrix(-mapping.origin);
            Color4f colour = drawing.background;
            std::size_t clips = 0;
            for (const auto& operation : page.operations) {
                std::visit(
                    [&](const auto& op) {
                        using O = std::decay_t<decltype(op)>;
                        if constexpr (std::is_same_v<O, DrawnPage::SetColour>) {
                            colour = op.color;
                        } else if constexpr (std::is_same_v<O, DrawnPage::Fill>) {
                            SvgPath path{mapping, {}};
                            path.add(op.shape);
                            file += "<path d=\"" + path.out + "\" fill=\"" + svgColour(colour) + '"' + svgOpacity(colour, "fill") + "/>\n";
                        } else if constexpr (std::is_same_v<O, DrawnPage::Stroke>) {
                            SvgPath path{mapping, {}};
                            std::visit([&](const auto& shape) { path.add(shape); }, op.shape);
                            file += "<path d=\"" + path.out + "\" fill=\"none\" stroke=\"" + svgColour(colour) + '"' + svgOpacity(colour, "stroke") +
                                    " stroke-width=\"" + drawingNumber(op.width * scale) + '"' + svgStrokeStyle(op.style, scale) + "/>\n";
                        } else if constexpr (std::is_same_v<O, DrawnPage::Hatch>) {
                            SvgPath region{mapping, {}};
                            region.add(op.region);
                            const std::string id = "c" + std::to_string(clips++);
                            file += "<clipPath id=\"" + id + "\"><path d=\"" + region.out + "\"/></clipPath>\n";
                            SvgPath lines{mapping, {}};
                            for (const auto& [from, to] : op.lines) {
                                lines.out += "M ";
                                lines.point(from);
                                lines.out += "L ";
                                lines.point(to);
                            }
                            if (!lines.out.empty()) {
                                lines.out.pop_back();
                            }
                            file += "<path d=\"" + lines.out + "\" clip-path=\"url(#" + id + ")\" fill=\"none\" stroke=\"" + svgColour(colour) + '"' +
                                    svgOpacity(colour, "stroke") + " stroke-width=\"" + drawingNumber(op.width * scale) + "\"/>\n";
                        } else if constexpr (std::is_same_v<O, DrawnPage::Image>) {
                            const detail::DrawnImage& image = drawing.images[op.image];
                            const geo::Matrix3x3d m = toPage * op.matrix;
                            // SVG viewers need only read PNG and JPEG, so a BMP is
                            // embedded as a PNG of its pixels.
                            std::string uri;
                            if (image.format == detail::ImageFormat::Bmp) {
                                const auto png = detail::encodePng(image.pixels);
                                uri = png ? "data:image/png;base64," + detail::encodeBase64(*png) : "data:image/bmp;base64," + detail::encodeBase64(image.encoded);
                            } else {
                                uri = std::string(image.format == detail::ImageFormat::Jpeg ? "data:image/jpeg;base64," : "data:image/png;base64,") +
                                      detail::encodeBase64(image.encoded);
                            }
                            file += "<image width=\"1\" height=\"1\" preserveAspectRatio=\"none\" href=\"" + uri + "\" xlink:href=\"" + uri + "\"" +
                                    (op.opacity ? " opacity=\"" + drawingNumber(*op.opacity) + "\"" : "") + " transform=\"matrix(" + drawingNumber(m[0, 0]) +
                                    ' ' + drawingNumber(m[0, 1]) + ' ' + drawingNumber(m[1, 0]) + ' ' + drawingNumber(m[1, 1]) + ' ' + drawingNumber(m[2, 0]) +
                                    ' ' + drawingNumber(m[2, 1]) + ")\"/>\n";
                        } else if constexpr (std::is_same_v<O, DrawnPage::Text>) {
                            // Transparent, at a size of 1 stretched over the
                            // unit square, its baseline 0.8 down.
                            if (op.text.empty()) {
                                return;
                            }
                            const geo::Matrix3x3d m = toPage * op.matrix * geo::translationMatrix(Vector2d(0.0, 0.8));
                            // Each character where its glyph starts, when the
                            // line says; else the whole stretched over the square.
                            std::string x = "x=\"0\" textLength=\"1\" lengthAdjust=\"spacingAndGlyphs\"";
                            if (!op.advances.empty() && op.advances.size() == detail::characterCount(op.text)) {
                                x = "x=\"";
                                double along = 0.0;
                                for (std::size_t k = 0; k < op.advances.size(); ++k) {
                                    x += (k == 0 ? "" : " ") + drawingNumber(along);
                                    along += op.advances[k];
                                }
                                x += '"';
                            }
                            file += "<text " + x + " y=\"0\" font-family=\"Helvetica, Arial, sans-serif\" font-size=\"1\" "
                                    "xml:space=\"preserve\" fill-opacity=\"0\" transform=\"matrix(" +
                                    drawingNumber(m[0, 0]) + ' ' + drawingNumber(m[0, 1]) + ' ' + drawingNumber(m[1, 0]) + ' ' + drawingNumber(m[1, 1]) + ' ' +
                                    drawingNumber(m[2, 0]) + ' ' + drawingNumber(m[2, 1]) + ")\">" + xmlEscaped(op.text) + "</text>\n";
                        } else {
                            const geo::Matrix3x3d m = toPage * op.matrix;
                            file += "<use href=\"#g" + std::to_string(op.glyph) + "\" xlink:href=\"#g" + std::to_string(op.glyph) + "\" transform=\"matrix(" +
                                    drawingNumber(m[0, 0]) + ' ' + drawingNumber(m[0, 1]) + ' ' + drawingNumber(m[1, 0]) + ' ' + drawingNumber(m[1, 1]) + ' ' +
                                    drawingNumber(m[2, 0]) + ' ' + drawingNumber(m[2, 1]) + ")\" fill=\"" + svgColour(colour) + '"' + svgOpacity(colour, "fill") +
                                    "/>\n";
                        }
                    },
                    operation);
            }
            file += "<text x=\"18\" y=\"24\" font-family=\"Helvetica, Arial, sans-serif\" font-size=\"12\" fill=\"" + svgColour(page.titleColour) + "\">" +
                    xmlEscaped(page.title) + "</text>\n";
            for (const auto& annotation : page.annotations) {
                const auto box = [&](const geo::Box2d& area) {
                    const Vector2d a = mapping(area.min());
                    const Vector2d b = mapping(area.max());
                    return "<rect x=\"" + drawingNumber(std::min(a.x(), b.x())) + "\" y=\"" + drawingNumber(std::min(a.y(), b.y())) + "\" width=\"" +
                           drawingNumber(std::abs(b.x() - a.x())) + "\" height=\"" + drawingNumber(std::abs(b.y() - a.y())) + "\" fill=\"none\" pointer-events=\"all\"";
                };
                const auto link = [&](const geo::Box2d& area, const std::string& href) {
                    const std::string escaped = xmlEscaped(href);
                    file += "<a href=\"" + escaped + "\" xlink:href=\"" + escaped + "\">" + box(area) + "/></a>\n";
                };
                if (const auto* popup = std::get_if<DrawnPage::Popup>(&annotation)) {
                    file += box(popup->box) + "><title>" + xmlEscaped(popup->text) + "</title></rect>\n";
                } else if (const auto* uri = std::get_if<DrawnPage::Link>(&annotation)) {
                    link(uri->box, uri->uri);
                } else {
                    const auto& to = std::get<DrawnPage::PageLink>(annotation);
                    if (const auto target = detail::namedPage(drawing, to.page); target && pageFile) {
                        link(to.box, pageFile(*target));
                    }
                }
            }
            file += "</svg>\n";
            return {file.begin(), file.end()};
        }

    }  // namespace

    std::vector<std::uint8_t> detail::drawingSvg(const detail::Drawing& drawing, std::size_t page, const std::function<std::string(std::size_t)>& pageFile) {
        return svgFile(drawing, drawing.pages[page], pageFile);
    }

    Result<std::vector<std::uint8_t>> Board::svgData(const Environment& environment, const CustomRules* rules, std::size_t page, FootprintPopupStyle footprintPopups) const {
        auto drawing = detail::drawBoard(*this, environment, rules, footprintPopups);
        if (!drawing) {
            return std::unexpected(drawing.error());
        }
        if (page >= drawing->pages.size()) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "page " + std::to_string(page) + " is past the drawing's " +
                                                                         std::to_string(drawing->pages.size()) + " page(s)"});
        }
        return svgFile(*drawing, drawing->pages[page], {});
    }

    Result<void> Board::exportSvg(const std::filesystem::path& outPath, const Environment& environment, const CustomRules* rules, std::size_t page,
                                  FootprintPopupStyle footprintPopups) const {
        auto data = svgData(environment, rules, page, footprintPopups);
        if (!data) {
            return std::unexpected(data.error());
        }
        return detail::writeFileAtomically(outPath, std::string(data->begin(), data->end()));
    }

}  // namespace qicad
