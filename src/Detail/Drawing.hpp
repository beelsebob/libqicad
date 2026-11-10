// A document drawn as pages of painting operations, in drawing coordinates,
// for the PDF, PostScript and SVG writers to write out each in its own
// format.
#pragma once

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/ImageResolution.hpp"
#include "KiCad/Geometry/BRep.hpp"
#include "KiCad/Geometry/Box.hpp"
#include "KiCad/Geometry/Matrix.hpp"
#include "KiCad/Geometry/Path.hpp"
#include "KiCad/Geometry/StrokeStyle.hpp"
#include "KiCad/Geometry/Vector.hpp"

namespace kicad::detail {

    /// Maps drawing coordinates (the stylesheet's transform applied to
    /// the document's millimetres, y down) onto page points, y up.
    struct PageMapping {
        double scale = 1.0;
        Vector2d origin;  ///< The drawing point at the page's lower left corner.
        double pageHeight = 0.0;

        [[nodiscard]] Vector2d operator()(const Vector2d& p) const {
            return Vector2d((p.x() - origin.x()) * scale, pageHeight - (p.y() - origin.y()) * scale);
        }
    };

    /// How a stroke's ends, corners and dashes are drawn, in drawing units.
    /// The defaults are those PDF and PostScript start a page with, so a
    /// stroke left in them writes no style of its own.
    using StrokeStyle = geo::StrokeStyle<double>;

    /// An image a drawing places: its pixels, and the bytes they were decoded
    /// from (a PNG or JPEG, as `format` says), for formats that embed those.
    struct DrawnImage {
        DecodedImage pixels;
        std::vector<std::uint8_t> encoded;
        ImageFormat format = ImageFormat::Png;
    };

    /// One page of a drawing.  Its operations paint in order, each in the
    /// colour last set; lengths are in drawing units.
    struct DrawnPage {
        /// Paint what follows in this colour (its alpha the opacity).
        struct SetColour {
            Color4f color;
        };
        /// Fill `shape` by the non-zero winding rule.
        struct Fill {
            geo::BRep2d shape;
        };
        /// Stroke `shape` `width` wide, as `style` says.  A BRep's loops that
        /// end where they start are stroked closed, joined at that point and
        /// with no ends; any other loop, and every Path, has two ends.
        struct Stroke {
            std::variant<geo::BRep2d, geo::Path2d> shape;
            double width;
            StrokeStyle style = {};
        };
        /// Stroke `lines` `width` wide, clipped to `region` by the non-zero
        /// winding rule.
        struct Hatch {
            geo::BRep2d region;
            std::vector<std::pair<Vector2d, Vector2d>> lines;
            double width;
        };
        /// Fill Drawing::glyphs[`glyph`], placed by `matrix`.
        struct Glyph {
            std::size_t glyph;
            geo::Matrix3x3d matrix;
        };
        /// Paint Drawing::images[`image`] over the unit square (x
        /// right, y down, the image's top-left corner at the origin) placed
        /// by `matrix`.
        struct Image {
            std::size_t image;
            geo::Matrix3x3d matrix;
        };
        using Operation = std::variant<SetColour, Fill, Stroke, Hatch, Glyph, Image>;

        /// A footprint's popup: where it is and what it says.
        struct Popup {
            geo::Box2d box;
            std::string text;
        };

        /// The page's size in points.
        double width = 0.0;
        double height = 0.0;
        /// How drawing coordinates map onto this page.
        PageMapping mapping;
        std::string title;
        Color4f titleColour;
        std::vector<Operation> operations;
        std::vector<Popup> popups;
    };

    /// A drawing's pages, each its own size, filled with `background` before
    /// its operations.
    struct Drawing {
        std::vector<DrawnPage> pages;
        /// The shapes DrawnPage::Glyph places, y down, drawn once each.
        std::vector<geo::BRep2d> glyphs;
        /// The images DrawnPage::Image places.
        std::vector<DrawnImage> images;
        Color4f background;
    };

    /// `drawing` as a PDF file, a page for each of its pages.
    [[nodiscard]] std::vector<std::uint8_t> drawingPdf(const Drawing& drawing);

    /// `drawing` as a PostScript file, a page for each of its pages.
    [[nodiscard]] std::vector<std::uint8_t> drawingPostScript(const Drawing& drawing);

    /// Page `page` of `drawing` as an SVG file.
    [[nodiscard]] std::vector<std::uint8_t> drawingSvg(const Drawing& drawing, std::size_t page);

    /// A number for a PDF, PostScript or SVG file.
    inline std::string drawingNumber(double value) {
        // As "%.4f" prints it.  Tens of thousandths are counted directly
        // unless the value lies so near halfway between two that rounding
        // its product could differ from rounding the value itself, or is too
        // large to count; those are left to std::to_chars, which rounds as
        // printf does but far more slowly.
        if (value < 5e-5 && value > -5e-5) {
            value = 0.0;
        }
        const double scaled = value * 1e4;
        const double rounded = std::nearbyint(scaled);
        if (std::abs(scaled) >= 1e15 || std::abs(std::abs(scaled - rounded) - 0.5) < 1e-6) {
            char buffer[400];
            const auto end = std::to_chars(buffer, buffer + sizeof buffer, value, std::chars_format::fixed, 4).ptr;
            return std::string(buffer, end);
        }
        const bool negative = rounded < 0.0;
        auto count = static_cast<unsigned long long>(negative ? -rounded : rounded);
        char buffer[32];
        char* at = buffer + sizeof buffer;
        for (int i = 0; i < 4; ++i) {
            *--at = static_cast<char>('0' + count % 10);
            count /= 10;
        }
        *--at = '.';
        do {
            *--at = static_cast<char>('0' + count % 10);
            count /= 10;
        } while (count != 0);
        if (negative) {
            *--at = '-';
        }
        return std::string(at, buffer + sizeof buffer);
    }

}  // namespace kicad::detail
