// Board::pdfData and Board::exportPdf: a board's layers drawn as a PDF, a page
// for each layer group.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <numbers>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>
#include <vector>

#include "Detail/BoardDrawing.hpp"
#include "Detail/Drawing.hpp"
#include "Detail/Files.hpp"
#include "KiCad/Board.hpp"

namespace kicad {

    namespace {

        using detail::DrawnPage;
        using detail::PageMapping;
        using detail::StrokeStyle;

        std::string pdfNumber(double value) {
            return detail::drawingNumber(value);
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

        /// Draws loops onto a PDF page.
        struct PagePath {
            PageMapping mapping;
            std::string out;

            void point(const Vector2d& p) {
                const Vector2d q = mapping(p);
                out += pdfNumber(q.x()) + ' ' + pdfNumber(q.y()) + ' ';
            }

            /// The ellipse (`center`, `radii`, turned by `rotation` radians) from
            /// parametric angle `start` through `sweep`, as cubics of at most a
            /// quarter turn each; a circle's arc mapped onto the ellipse stays
            /// exact under the map, so this is the circular approximation.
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
                    out += "c\n";
                }
            }

            /// `edges` as one subpath, closed when `close`.
            void run(const std::vector<geo::BRep2d::Edge>& edges, bool close) {
                if (edges.empty()) {
                    return;
                }
                point(geo::BRep2d::startPoint(edges.front()));
                out += "m\n";
                for (const auto& edge : edges) {
                    std::visit(
                        [&](const auto& e) {
                            using E = std::decay_t<decltype(e)>;
                            if constexpr (std::is_same_v<E, geo::Arc<double>>) {
                                ellipse(e.center, Vector2d(e.radius), 0.0, e.start.radians(), e.sweep.radians());
                            } else if constexpr (std::is_same_v<E, geo::EllipseArc<double>>) {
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
                if (close) {
                    out += "h\n";
                }
            }

            void add(const geo::BRep2d& shape) {
                // Only a loop that ends where it starts is closed: a stroked
                // one left open, such as a stroke glyph's centre line, keeps
                // its ends.  Filling closes it regardless.
                for (const auto& loop : shape.loops) {
                    run(loop.edges, loop.closed());
                }
            }

            void add(const geo::Path2d& shape) {
                run(shape.edges, false);
            }

            /// The operators that change the stroke style from `current` to
            /// `style`, lengths scaled by `scale`; `current` becomes `style`.
            void select(const StrokeStyle& style, StrokeStyle& current, double scale) {
                if (style.cap != current.cap) {
                    out += std::to_string(static_cast<int>(style.cap)) + " J\n";
                }
                if (style.join != current.join) {
                    out += std::to_string(static_cast<int>(style.join)) + " j\n";
                }
                if (style.mitreLimit != current.mitreLimit) {
                    out += pdfNumber(std::max(style.mitreLimit, 1.0)) + " M\n";
                }
                if (style.dashed() != current.dashed() || (style.dashed() && (style.dashes != current.dashes || style.dashOffset != current.dashOffset))) {
                    out += '[';
                    if (style.dashed()) {
                        for (std::size_t i = 0; i < style.dashes.size(); ++i) {
                            out += (i == 0 ? "" : " ") + pdfNumber(std::max(style.dashes[i], 0.0) * scale);
                        }
                    }
                    out += "] " + pdfNumber(style.dashed() ? style.dashOffset * scale : 0.0) + " d\n";
                }
                current = style;
            }
        };

        /// Paint state for a page: each distinct opacity gets a graphics state.
        struct Paint {
            std::map<float, std::size_t>& opacities;

            /// The operators that select `color` for filling and stroking.
            std::string select(const Color4f& color) {
                const auto [found, added] = opacities.try_emplace(std::clamp(color[3], 0.0f, 1.0f), opacities.size());
                const std::string rgb = pdfNumber(color[0] / 255.0) + ' ' + pdfNumber(color[1] / 255.0) + ' ' + pdfNumber(color[2] / 255.0);
                return "/GS" + std::to_string(found->second) + " gs " + rgb + " rg " + rgb + " RG\n";
            }
        };

        /// The content stream of `page` of `drawing`, without its title.
        std::string pageContent(const detail::Drawing& drawing, const DrawnPage& page, Paint& paint) {
            const PageMapping& mapping = drawing.mapping;
            const double scale = mapping.scale;
            // The mapping as a matrix, for placing glyphs.
            const geo::Matrix3x3d toPage = geo::translationMatrix(Vector2d(0.0, mapping.pageHeight)) * geo::scaleMatrix(Vector2d(scale, -scale)) *
                                           geo::translationMatrix(Vector2d(-mapping.origin.x(), -mapping.origin.y()));
            PagePath path{mapping, {}};
            // Each page starts in the default stroke style.
            StrokeStyle style;
            path.out += paint.select(drawing.background) + "0 0 " + pdfNumber(drawing.width) + ' ' + pdfNumber(drawing.height) + " re f\n";
            for (const auto& operation : page.operations) {
                std::visit(
                    [&](const auto& op) {
                        using O = std::decay_t<decltype(op)>;
                        if constexpr (std::is_same_v<O, DrawnPage::SetColour>) {
                            path.out += paint.select(op.color);
                        } else if constexpr (std::is_same_v<O, DrawnPage::Fill>) {
                            path.add(op.shape);
                            path.out += "f\n";
                        } else if constexpr (std::is_same_v<O, DrawnPage::Stroke>) {
                            path.select(op.style, style, scale);
                            std::visit([&](const auto& shape) { path.add(shape); }, op.shape);
                            path.out += pdfNumber(op.width * scale) + " w S\n";
                        } else if constexpr (std::is_same_v<O, DrawnPage::Hatch>) {
                            path.out += "q\n";
                            // Hatching is drawn in the plain style, undone with the rest by Q.
                            StrokeStyle inside = style;
                            path.select(StrokeStyle{}, inside, scale);
                            path.add(op.region);
                            path.out += "W n\n";
                            for (const auto& [from, to] : op.lines) {
                                path.point(from);
                                path.out += "m ";
                                path.point(to);
                                path.out += "l\n";
                            }
                            path.out += pdfNumber(op.width * scale) + " w S\nQ\n";
                        } else if constexpr (std::is_same_v<O, DrawnPage::Glyph>) {
                            // Glyph shapes are drawn with y flipped, as page points are.
                            const geo::Matrix3x3d m = toPage * op.matrix * geo::scaleMatrix(Vector2d(1.0, -1.0));
                            path.out += "q " + pdfNumber(m[0, 0]) + ' ' + pdfNumber(m[0, 1]) + ' ' + pdfNumber(m[1, 0]) + ' ' + pdfNumber(m[1, 1]) + ' ' +
                                        pdfNumber(m[2, 0]) + ' ' + pdfNumber(m[2, 1]) + " cm /G" + std::to_string(op.glyph) + " Do Q\n";
                        } else {
                            // An image's first row is at the top of its unit square.
                            const geo::Matrix3x3d m = toPage * op.matrix * geo::translationMatrix(Vector2d(0.0, 1.0)) * geo::scaleMatrix(Vector2d(1.0, -1.0));
                            path.out += "q " + pdfNumber(m[0, 0]) + ' ' + pdfNumber(m[0, 1]) + ' ' + pdfNumber(m[1, 0]) + ' ' + pdfNumber(m[1, 1]) + ' ' +
                                        pdfNumber(m[2, 0]) + ' ' + pdfNumber(m[2, 1]) + " cm /I" + std::to_string(op.image) + " Do Q\n";
                        }
                    },
                    operation);
            }
            path.out += paint.select(page.titleColour);
            return std::move(path.out);
        }

        /// `drawing` as a PDF, its opacities as graphics states /GS0, /GS1,
        /// ... and its glyphs as forms /G0, /G1, ..., filled in the colour
        /// they are drawn in, y up.
        std::vector<std::uint8_t> pdfFile(const detail::Drawing& drawing) {
            const double width = drawing.width;
            const double height = drawing.height;
            std::map<float, std::size_t> opacities{{1.0f, 0}};
            Paint paint{opacities};
            std::vector<std::string> contents;
            for (const auto& page : drawing.pages) {
                contents.push_back(pageContent(drawing, page, paint));
            }

            std::vector<std::string> objects;  // object n + 1, without its header
            objects.emplace_back("<< /Type /Catalog /Pages 2 0 R >>");
            objects.emplace_back();  // the page tree, once its kids are known
            objects.emplace_back("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>");
            std::string states;
            for (const auto& [opacity, index] : opacities) {
                states += "/GS" + std::to_string(index) + " << /ca " + pdfNumber(opacity) + " /CA " + pdfNumber(opacity) + " >> ";
            }
            std::string forms;
            for (std::size_t i = 0; i < drawing.glyphs.size(); ++i) {
                PagePath path{PageMapping{1.0, Vector2d(0.0), 0.0}, {}};
                path.add(drawing.glyphs[i]);
                path.out += "f\n";
                const geo::Box2d box = drawing.glyphs[i].boundingBox();
                objects.push_back("<< /Type /XObject /Subtype /Form /BBox [" + pdfNumber(box.min().x() - 0.01) + ' ' + pdfNumber(-box.max().y() - 0.01) + ' ' +
                                  pdfNumber(box.max().x() + 0.01) + ' ' + pdfNumber(-box.min().y() + 0.01) + "] /Length " + std::to_string(path.out.size()) +
                                  " >>\nstream\n" + path.out + "endstream");
                forms += "/G" + std::to_string(i) + ' ' + std::to_string(objects.size()) + " 0 R ";
            }
            // Images as RGB samples, with their alpha as a soft mask when
            // any pixel is see-through.
            for (std::size_t i = 0; i < drawing.images.size(); ++i) {
                const detail::DecodedImage& pixels = drawing.images[i].pixels;
                const std::string size = "/Width " + std::to_string(pixels.width) + " /Height " + std::to_string(pixels.height) + " /BitsPerComponent 8";
                std::string rgb;
                std::string alpha;
                rgb.reserve(pixels.rgba.size() / 4 * 3);
                alpha.reserve(pixels.rgba.size() / 4);
                bool seeThrough = false;
                for (std::size_t at = 0; at + 3 < pixels.rgba.size(); at += 4) {
                    rgb.append(reinterpret_cast<const char*>(&pixels.rgba[at]), 3);
                    alpha.push_back(static_cast<char>(pixels.rgba[at + 3]));
                    seeThrough = seeThrough || pixels.rgba[at + 3] != 255;
                }
                std::string mask;
                if (seeThrough) {
                    objects.push_back("<< /Type /XObject /Subtype /Image " + size + " /ColorSpace /DeviceGray /Length " + std::to_string(alpha.size()) +
                                      " >>\nstream\n" + alpha + "\nendstream");
                    mask = " /SMask " + std::to_string(objects.size()) + " 0 R";
                }
                objects.push_back("<< /Type /XObject /Subtype /Image " + size + " /ColorSpace /DeviceRGB" + mask + " /Length " + std::to_string(rgb.size()) +
                                  " >>\nstream\n" + rgb + "\nendstream");
                forms += "/I" + std::to_string(i) + ' ' + std::to_string(objects.size()) + " 0 R ";
            }
            const std::string resources = "<< /Font << /F1 3 0 R >> /ExtGState << " + states + ">> /XObject << " + forms + ">> >>";
            std::string kids;
            for (std::size_t p = 0; p < drawing.pages.size(); ++p) {
                const auto& page = drawing.pages[p];
                const std::string content = contents[p] + "BT /F1 12 Tf 18 " + pdfNumber(height - 24) + " Td (" + pdfString(page.title) + ") Tj ET\n";
                objects.push_back("<< /Length " + std::to_string(content.size()) + " >>\nstream\n" + content + "endstream");
                const std::size_t contentObject = objects.size();
                std::string annotations;
                for (const auto& popup : page.popups) {
                    const Vector2d a = drawing.mapping(popup.box.min());
                    const Vector2d b = drawing.mapping(popup.box.max());
                    objects.push_back("<< /Type /Annot /Subtype /Square /Rect [" + pdfNumber(std::min(a.x(), b.x())) + ' ' + pdfNumber(std::min(a.y(), b.y())) +
                                      ' ' + pdfNumber(std::max(a.x(), b.x())) + ' ' + pdfNumber(std::max(a.y(), b.y())) + "] /Border [0 0 0] /F 4 /Contents (" +
                                      pdfString(popup.text) + ") >>");
                    annotations += std::to_string(objects.size()) + " 0 R ";
                }
                objects.push_back("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 " + pdfNumber(width) + ' ' + pdfNumber(height) + "] /Resources " + resources +
                                  " /Contents " + std::to_string(contentObject) + " 0 R" + (annotations.empty() ? "" : " /Annots [" + annotations + "]") + " >>");
                kids += std::to_string(objects.size()) + " 0 R ";
            }
            objects[1] = "<< /Type /Pages /Kids [" + kids + "] /Count " + std::to_string(drawing.pages.size()) + " >>";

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
            return {file.begin(), file.end()};
        }

    }  // namespace

    std::vector<std::uint8_t> detail::drawingPdf(const detail::Drawing& drawing) {
        return pdfFile(drawing);
    }

    Result<std::vector<std::uint8_t>> Board::pdfData(const Environment& environment, FootprintPopupStyle footprintPopups) const {
        auto drawing = detail::drawBoard(*this, environment, footprintPopups);
        if (!drawing) {
            return std::unexpected(drawing.error());
        }
        return pdfFile(*drawing);
    }

    Result<void> Board::exportPdf(const std::filesystem::path& outPath, const Environment& environment, FootprintPopupStyle footprintPopups) const {
        auto data = pdfData(environment, footprintPopups);
        if (!data) {
            return std::unexpected(data.error());
        }
        return detail::writeFileAtomically(outPath, std::string(data->begin(), data->end()));
    }

}  // namespace kicad
