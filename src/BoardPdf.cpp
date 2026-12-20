/// @file
/// Board::pdfData and Board::exportPdf: a board's layers drawn as a PDF, a page
/// for each layer group.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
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
#include "QiCad/Board.hpp"

namespace qicad {

    namespace {

        /// How near Béziers standing in for an offset edge, which the format
        /// can't hold, keep to it: 10 nm, in millimetres.
        constexpr double offsetError = 1e-5;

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

        /// A PDF text string for UTF-8 `text`: a literal when it is plain
        /// ASCII, else UTF-16BE with its byte-order mark, in hex.  Bytes that
        /// are not UTF-8 are taken as Latin-1.
        std::string pdfTextString(std::string_view text) {
            if (std::ranges::all_of(text, [](char c) { return static_cast<unsigned char>(c) >= 0x20 && static_cast<unsigned char>(c) < 0x7F; })) {
                return '(' + pdfString(text) + ')';
            }
            std::string out = "<FEFF";
            const auto unit = [&](unsigned value) {
                char hex[8];
                std::snprintf(hex, sizeof hex, "%04X", value);
                out += hex;
            };
            for (std::size_t i = 0; i < text.size();) {
                const auto byte = [&](std::size_t k) { return static_cast<unsigned char>(text[k]); };
                const unsigned lead = byte(i);
                const std::size_t length = lead < 0x80 ? 1 : (lead & 0xE0U) == 0xC0 ? 2 : (lead & 0xF0U) == 0xE0 ? 3 : (lead & 0xF8U) == 0xF0 ? 4 : 0;
                char32_t c = lead;
                bool valid = length != 0 && i + length <= text.size();
                if (valid && length > 1) {
                    c = lead & (0x7FU >> length);
                    for (std::size_t k = 1; k < length; ++k) {
                        valid = valid && (byte(i + k) & 0xC0U) == 0x80;
                        c = (c << 6U) | (byte(i + k) & 0x3FU);
                    }
                }
                if (!valid) {
                    c = lead;
                    i += 1;
                } else {
                    i += length;
                }
                if (c < 0x10000) {
                    unit(static_cast<unsigned>(c));
                } else {
                    const char32_t v = c - 0x10000;
                    unit(static_cast<unsigned>(0xD800 + (v >> 10U)));
                    unit(static_cast<unsigned>(0xDC00 + (v & 0x3FFU)));
                }
            }
            return out + '>';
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
                            } else if constexpr (std::is_same_v<E, geo::OffsetCurve<double>>) {
                                // No offsets here: Béziers within 10 nm of it.
                                for (const auto& piece : e.toBezier(offsetError)) {
                                    point(piece.control1);
                                    point(piece.control2);
                                    point(piece.end);
                                    out += "c\n";
                                }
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

            /// The operator that selects `opacity` for what is painted after it,
            /// as an image's own alpha is kept and multiplied by it.
            std::string state(double opacity) {
                const auto [found, added] = opacities.try_emplace(std::clamp(static_cast<float>(opacity), 0.0f, 1.0f), opacities.size());
                return "/GS" + std::to_string(found->second) + " gs ";
            }
        };

        /// The code points of UTF-8 `text`, each byte that doesn't start or
        /// continue a well-formed sequence U+FFFD.
        std::vector<char32_t> codePoints(std::string_view text) {
            std::vector<char32_t> out;
            for (std::size_t i = 0; i < text.size();) {
                const auto lead = static_cast<unsigned char>(text[i]);
                const std::size_t length = lead < 0x80 ? 1 : (lead >> 5U) == 0x6 ? 2 : (lead >> 4U) == 0xE ? 3 : (lead >> 3U) == 0x1E ? 4 : 0;
                char32_t c = length == 1 ? lead : length == 2 ? lead & 0x1FU : length == 3 ? lead & 0x0FU : lead & 0x07U;
                bool ok = length != 0 && i + length <= text.size();
                for (std::size_t k = 1; ok && k < length; ++k) {
                    const auto next = static_cast<unsigned char>(text[i + k]);
                    ok = (next & 0xC0U) == 0x80;
                    c = c << 6U | (next & 0x3FU);
                }
                // Overlong forms, surrogates and values past U+10FFFF aren't well formed.
                static constexpr char32_t least[] = {0, 0, 0x80, 0x800, 0x10000};
                ok = ok && c >= least[length] && c <= 0x10FFFF && !(c >= 0xD800 && c <= 0xDFFF);
                out.push_back(ok ? c : U'\uFFFD');
                i += ok ? length : 1;
            }
            return out;
        }

        /// The fonts searchable text is shown in, invisibly: composite
        /// (Type 0) fonts of two-byte codes, each of up to 65536.  A code is
        /// a character at a width, in thousandths of an em, so that the font
        /// measures as the drawn text does: each character is as wide as its
        /// glyph, which viewers need to tell words apart.  Codes are given in
        /// the order they are first shown, their characters by the font's
        /// ToUnicode map and their widths by its width array.  Their glyphs
        /// are never drawn, so no font is embedded: a viewer stands in a
        /// font of its own.  (Type 3 fonts, whose glyphs could have drawn
        /// nothing, are not searched by every viewer: Apple's PDFKit ignores
        /// their text.)
        struct TextFonts {
            using Glyph = std::pair<char32_t, unsigned>;              ///< character, width
            std::map<Glyph, std::pair<std::size_t, unsigned>> codes;  ///< font, code
            std::vector<std::vector<Glyph>> fonts;                    ///< each font's glyphs, by code

            /// Each of `text`'s characters' share of its line: `advances`
            /// where it gives one for each, else even shares but a quarter
            /// for a space.
            static std::vector<double> shares(const std::vector<char32_t>& text, const std::vector<double>& advances) {
                if (advances.size() == text.size()) {
                    return advances;
                }
                const auto weight = [](char32_t c) {
                    return c == U' ' || c == U'\u00A0' || (c >= U'\u2000' && c <= U'\u200A') || c == U'\u3000' ? 0.25 : 1.0;
                };
                double total = 0.0;
                for (const char32_t c : text) {
                    total += weight(c);
                }
                std::vector<double> out;
                for (const char32_t c : text) {
                    out.push_back(weight(c) / total);
                }
                return out;
            }

            /// `text`, each character `widths[i]` thousandths of an em wide, as
            /// runs of one font each: the font and its codes as a hex string.
            std::vector<std::pair<std::size_t, std::string>> runs(const std::vector<char32_t>& text, const std::vector<unsigned>& widths) {
                std::vector<std::pair<std::size_t, std::string>> out;
                for (std::size_t i = 0; i < text.size(); ++i) {
                    const Glyph glyph{text[i], widths[i]};
                    auto found = codes.find(glyph);
                    if (found == codes.end()) {
                        if (fonts.empty() || fonts.back().size() == 65536) {
                            fonts.emplace_back();
                        }
                        fonts.back().push_back(glyph);
                        found = codes.emplace(glyph, std::pair{fonts.size() - 1, static_cast<unsigned>(fonts.back().size() - 1)}).first;
                    }
                    const auto [font, code] = found->second;
                    if (out.empty() || out.back().first != font) {
                        out.emplace_back(font, std::string());
                    }
                    char hex[5];
                    std::snprintf(hex, sizeof hex, "%04X", code);
                    out.back().second += hex;
                }
                return out;
            }
        };

        /// The content stream of `page` of `drawing`, without its title.
        std::string pageContent(const detail::Drawing& drawing, const DrawnPage& page, Paint& paint, TextFonts& fonts) {
            const PageMapping& mapping = page.mapping;
            const double scale = mapping.scale;
            // The mapping as a matrix, for placing glyphs.
            const geo::Matrix3x3d toPage = geo::translationMatrix(Vector2d(0.0, mapping.pageHeight)) * geo::scaleMatrix(Vector2d(scale, -scale)) *
                                           geo::translationMatrix(Vector2d(-mapping.origin.x(), -mapping.origin.y()));
            PagePath path{mapping, {}};
            // Each page starts in the default stroke style.
            StrokeStyle style;
            path.out += paint.select(drawing.background) + "0 0 " + pdfNumber(page.width) + ' ' + pdfNumber(page.height) + " re f\n";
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
                        } else if constexpr (std::is_same_v<O, DrawnPage::Text>) {
                            // Set in an em as tall as the square, each character
                            // as wide as its share of the square: its box from 0.2
                            // below its baseline to 0.8 above, y flipped and the
                            // baseline 0.8 down.
                            const std::vector<char32_t> text = codePoints(op.text);
                            const double across = Vector2d(op.matrix[0, 0], op.matrix[0, 1]).magnitude();
                            const double down = Vector2d(op.matrix[1, 0], op.matrix[1, 1]).magnitude();
                            if (text.empty() || !(across > 0.0) || !(down > 0.0)) {
                                return;
                            }
                            const std::vector<double> shares = TextFonts::shares(text, op.advances);
                            std::vector<unsigned> widths;
                            for (const double share : shares) {
                                widths.push_back(static_cast<unsigned>(std::lround(std::max(share, 0.0) * across / down * 1000.0)));
                            }
                            const geo::Matrix3x3d m =
                                toPage * op.matrix * geo::translationMatrix(Vector2d(0.0, 0.8)) * geo::scaleMatrix(Vector2d(down / across, -1.0));
                            path.out += "q BT 3 Tr " + pdfNumber(m[0, 0]) + ' ' + pdfNumber(m[0, 1]) + ' ' + pdfNumber(m[1, 0]) + ' ' + pdfNumber(m[1, 1]) + ' ' +
                                        pdfNumber(m[2, 0]) + ' ' + pdfNumber(m[2, 1]) + " Tm";
                            for (const auto& [font, codes] : fonts.runs(text, widths)) {
                                path.out += " /T" + std::to_string(font) + " 1 Tf <" + codes + "> Tj";
                            }
                            path.out += " ET Q\n";
                        } else {
                            // An image's first row is at the top of its unit square.
                            const geo::Matrix3x3d m = toPage * op.matrix * geo::translationMatrix(Vector2d(0.0, 1.0)) * geo::scaleMatrix(Vector2d(1.0, -1.0));
                            path.out += "q " + (op.opacity ? paint.state(*op.opacity) : "") + pdfNumber(m[0, 0]) + ' ' + pdfNumber(m[0, 1]) + ' ' +
                                        pdfNumber(m[1, 0]) + ' ' + pdfNumber(m[1, 1]) + ' ' + pdfNumber(m[2, 0]) + ' ' + pdfNumber(m[2, 1]) + " cm /I" +
                                        std::to_string(op.image) + " Do Q\n";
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
            std::map<float, std::size_t> opacities{{1.0f, 0}};
            Paint paint{opacities};
            TextFonts fonts;
            std::vector<std::string> contents;
            for (const auto& page : drawing.pages) {
                contents.push_back(pageContent(drawing, page, paint, fonts));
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
            // The text fonts, sharing a descriptor: a font named but not
            // embedded, its box an em from 0.2 below the baseline.
            std::string textFonts;
            if (!fonts.fonts.empty()) {
                objects.push_back("<< /Type /FontDescriptor /FontName /Helvetica /Flags 32 /FontBBox [0 -200 1000 800] /ItalicAngle 0 /Ascent 800 "
                                  "/Descent -200 /CapHeight 700 /StemV 80 >>");
                const std::size_t descriptor = objects.size();
                for (std::size_t f = 0; f < fonts.fonts.size(); ++f) {
                    const std::vector<TextFonts::Glyph>& points = fonts.fonts[f];
                    std::string map = "/CIDInit /ProcSet findresource begin\n12 dict begin\nbegincmap\n"
                                      "/CIDSystemInfo << /Registry (Adobe) /Ordering (UCS) /Supplement 0 >> def\n"
                                      "/CMapName /Adobe-Identity-UCS def\n/CMapType 2 def\n1 begincodespacerange\n<0000> <FFFF>\nendcodespacerange\n";
                    for (std::size_t first = 0; first < points.size(); first += 100) {
                        const std::size_t count = std::min<std::size_t>(100, points.size() - first);
                        map += std::to_string(count) + " beginbfchar\n";
                        for (std::size_t code = first; code < first + count; ++code) {
                            // UTF-16, as a surrogate pair beyond the basic plane.
                            char entry[40];
                            const char32_t c = points[code].first;
                            if (c < 0x10000) {
                                std::snprintf(entry, sizeof entry, "<%04zX> <%04X>\n", code, static_cast<unsigned>(c));
                            } else {
                                const char32_t v = c - 0x10000;
                                std::snprintf(entry, sizeof entry, "<%04zX> <%04X%04X>\n", code, static_cast<unsigned>(0xD800 + (v >> 10U)),
                                              static_cast<unsigned>(0xDC00 + (v & 0x3FFU)));
                            }
                            map += entry;
                        }
                        map += "endbfchar\n";
                    }
                    map += "endcmap\nCMapName currentdict /CMap defineresource pop\nend\nend\n";
                    objects.push_back("<< /Length " + std::to_string(map.size()) + " >>\nstream\n" + map + "endstream");
                    const std::size_t toUnicode = objects.size();
                    std::string widths;
                    for (const auto& [character, width] : points) {
                        widths += ' ' + std::to_string(width);
                    }
                    objects.push_back("<< /Type /Font /Subtype /CIDFontType2 /BaseFont /Helvetica /CIDSystemInfo << /Registry (Adobe) /Ordering (Identity) "
                                      "/Supplement 0 >> /FontDescriptor " + std::to_string(descriptor) + " 0 R /DW 1000 /W [0 [" + widths.substr(1) + "]] >>");
                    const std::size_t descendant = objects.size();
                    objects.push_back("<< /Type /Font /Subtype /Type0 /BaseFont /Helvetica /Encoding /Identity-H /DescendantFonts [" + std::to_string(descendant) +
                                      " 0 R] /ToUnicode " + std::to_string(toUnicode) + " 0 R >>");
                    textFonts += " /T" + std::to_string(f) + ' ' + std::to_string(objects.size()) + " 0 R";
                }
            }
            const std::string resources = "<< /Font << /F1 3 0 R" + textFonts + " >> /ExtGState << " + states + ">> /XObject << " + forms + ">> >>";
            std::string kids;
            std::map<std::string, std::string> destinations;  // each page's and place's name, to its destination
            std::vector<std::size_t> pageObjects;             // each page's object
            for (std::size_t p = 0; p < drawing.pages.size(); ++p) {
                const auto& page = drawing.pages[p];
                const std::string content = contents[p] + "BT /F1 12 Tf 18 " + pdfNumber(page.height - 24) + " Td (" + pdfString(page.title) + ") Tj ET\n";
                objects.push_back("<< /Length " + std::to_string(content.size()) + " >>\nstream\n" + content + "endstream");
                const std::size_t contentObject = objects.size();
                std::string annotations;
                for (const auto& annotation : page.annotations) {
                    const auto rect = [&](const geo::Box2d& box) {
                        const Vector2d a = page.mapping(box.min());
                        const Vector2d b = page.mapping(box.max());
                        return "/Rect [" + pdfNumber(std::min(a.x(), b.x())) + ' ' + pdfNumber(std::min(a.y(), b.y())) + ' ' + pdfNumber(std::max(a.x(), b.x())) +
                               ' ' + pdfNumber(std::max(a.y(), b.y())) + "] /Border [0 0 0]";
                    };
                    if (const auto* popup = std::get_if<DrawnPage::Popup>(&annotation)) {
                        objects.push_back("<< /Type /Annot /Subtype /Square " + rect(popup->box) + " /F 4 /Contents (" + pdfString(popup->text) + ") >>");
                    } else if (const auto* link = std::get_if<DrawnPage::Link>(&annotation)) {
                        objects.push_back("<< /Type /Annot /Subtype /Link " + rect(link->box) + " /F 4 /A << /S /URI /URI (" + pdfString(link->uri) + ") >> >>");
                    } else {
                        const auto& to = std::get<DrawnPage::PageLink>(annotation);
                        if (!detail::namedPage(drawing, to.page)) {
                            continue;
                        }
                        objects.push_back("<< /Type /Annot /Subtype /Link " + rect(to.box) + " /F 4 /Dest (" + pdfString(to.page) + ") >>");
                    }
                    annotations += std::to_string(objects.size()) + " 0 R ";
                }
                objects.push_back("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 " + pdfNumber(page.width) + ' ' + pdfNumber(page.height) + "] /Resources " + resources +
                                  " /Contents " + std::to_string(contentObject) + " 0 R" + (annotations.empty() ? "" : " /Annots [" + annotations + "]") + " >>");
                kids += std::to_string(objects.size()) + " 0 R ";
                if (!page.name.empty()) {
                    destinations.try_emplace(page.name, "[" + std::to_string(objects.size()) + " 0 R /Fit]");
                }
                pageObjects.push_back(objects.size());
            }
            objects[1] = "<< /Type /Pages /Kids [" + kids + "] /Count " + std::to_string(drawing.pages.size()) + " >>";
            const auto view = [&](std::size_t p, const geo::Box2d& box) {
                const detail::ZoomedView v = detail::zoomedView(drawing.pages[p], box);
                return "[" + std::to_string(pageObjects[p]) + " 0 R /XYZ " + pdfNumber(v.left) + ' ' + pdfNumber(v.top) + ' ' + pdfNumber(v.zoom) + "]";
            };
            // Places after every page, so that a page's name wins.
            for (std::size_t p = 0; p < drawing.pages.size(); ++p) {
                for (const auto& place : drawing.pages[p].places) {
                    if (!place.name.empty()) {
                        destinations.try_emplace(place.name, view(p, place.box));
                    }
                }
            }
            std::string catalog = "<< /Type /Catalog /Pages 2 0 R";
            // Named destinations, each its page fitted to the window, in a
            // name tree of one node: its names in byte order.
            if (!destinations.empty()) {
                std::string names;
                for (const auto& [name, destination] : destinations) {
                    names += '(' + pdfString(name) + ") " + destination + ' ';
                }
                catalog += " /Names << /Dests << /Names [" + names + "] >> >>";
            }
            // The outline: each list of siblings given its objects first, so
            // that each entry can name its neighbours, then filled in.
            using Entry = detail::Drawing::OutlineEntry;
            const auto shown = [&](const std::vector<Entry>& list) {
                std::vector<const Entry*> out;
                for (const auto& entry : list) {
                    if (entry.page < drawing.pages.size()) {
                        out.push_back(&entry);
                    }
                }
                return out;
            };
            const auto destination = [&](const Entry& entry) {
                return entry.box ? view(entry.page, *entry.box) : "[" + std::to_string(pageObjects[entry.page]) + " 0 R /Fit]";
            };
            // Writes `list` under `parent`, returning its first and last objects.
            const std::function<std::pair<std::size_t, std::size_t>(const std::vector<const Entry*>&, std::size_t, bool)> siblings =
                [&](const std::vector<const Entry*>& list, std::size_t parent, bool top) -> std::pair<std::size_t, std::size_t> {
                const std::size_t first = objects.size() + 1;
                objects.resize(objects.size() + list.size());
                for (std::size_t i = 0; i < list.size(); ++i) {
                    const Entry& entry = *list[i];
                    const std::size_t self = first + i;
                    std::string out = "<< /Title " + pdfTextString(entry.title) + " /Parent " + std::to_string(parent) + " 0 R";
                    if (i > 0) {
                        out += " /Prev " + std::to_string(self - 1) + " 0 R";
                    }
                    if (i + 1 < list.size()) {
                        out += " /Next " + std::to_string(self + 1) + " 0 R";
                    }
                    const auto children = shown(entry.children);
                    if (!children.empty()) {
                        const auto [childFirst, childLast] = siblings(children, self, false);
                        const auto count = static_cast<long>(children.size());
                        out += " /First " + std::to_string(childFirst) + " 0 R /Last " + std::to_string(childLast) + " 0 R /Count " +
                               std::to_string(top ? count : -count);
                    }
                    objects[self - 1] = out + " /Dest " + destination(entry) + " >>";
                }
                return {first, first + list.size() - 1};
            };
            if (const auto top = shown(drawing.outline); !top.empty()) {
                objects.emplace_back();
                const std::size_t root = objects.size();
                const auto [first, last] = siblings(top, root, true);
                // Visible entries: the top level, and the children of each
                // open top-level entry.
                std::size_t visible = top.size();
                for (const Entry* entry : top) {
                    visible += shown(entry->children).size();
                }
                objects[root - 1] = "<< /Type /Outlines /First " + std::to_string(first) + " 0 R /Last " + std::to_string(last) + " 0 R /Count " +
                                    std::to_string(visible) + " >>";
                catalog += " /Outlines " + std::to_string(root) + " 0 R /PageMode /UseOutlines";
            }
            objects[0] = catalog + " >>";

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

    Result<std::vector<std::uint8_t>> Board::pdfData(const Environment& environment, const CustomRules* rules, FootprintPopupStyle footprintPopups) const {
        auto drawing = detail::drawBoard(*this, environment, rules, footprintPopups);
        if (!drawing) {
            return std::unexpected(drawing.error());
        }
        return pdfFile(*drawing);
    }

    Result<void> Board::exportPdf(const std::filesystem::path& outPath, const Environment& environment, const CustomRules* rules, FootprintPopupStyle footprintPopups) const {
        auto data = pdfData(environment, rules, footprintPopups);
        if (!data) {
            return std::unexpected(data.error());
        }
        return detail::writeFileAtomically(outPath, std::string(data->begin(), data->end()));
    }

}  // namespace qicad
