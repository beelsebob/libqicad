// A board drawn as pages of painting operations, in drawing coordinates,
// for Board::pdfData, postScriptData and svgData to write out each in its
// own format.
#pragma once

#include <cstddef>
#include <cstdio>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "KiCad/Board.hpp"
#include "KiCad/Environment.hpp"

namespace kicad::detail {

    /// Maps drawing coordinates (the stylesheet's transform applied to
    /// board millimetres, y down) onto page points, y up.
    struct PageMapping {
        double scale = 1.0;
        Vector2d origin;  ///< The drawing point at the page's lower left corner.
        double pageHeight = 0.0;

        [[nodiscard]] Vector2d operator()(const Vector2d& p) const {
            return Vector2d((p.x() - origin.x()) * scale, pageHeight - (p.y() - origin.y()) * scale);
        }
    };

    /// One page of a drawn board.  Its operations paint in order, each in the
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
        /// Stroke `shape` `width` wide.
        struct Stroke {
            geo::BRep2d shape;
            double width;
        };
        /// Stroke `lines` `width` wide, clipped to `region` by the non-zero
        /// winding rule.
        struct Hatch {
            geo::BRep2d region;
            std::vector<std::pair<Vector2d, Vector2d>> lines;
            double width;
        };
        /// Fill BoardDrawing::glyphs[`glyph`], placed by `matrix`.
        struct Glyph {
            std::size_t glyph;
            geo::Matrix3x3d matrix;
        };
        using Operation = std::variant<SetColour, Fill, Stroke, Hatch, Glyph>;

        /// A footprint's popup: where it is and what it says.
        struct Popup {
            geo::Box2d box;
            std::string text;
        };

        std::string title;
        Color4f titleColour;
        std::vector<Operation> operations;
        std::vector<Popup> popups;
    };

    /// A board's pages, all `width` by `height` points, each filled with
    /// `background` before its operations, mapped onto the page by `mapping`.
    struct BoardDrawing {
        std::vector<DrawnPage> pages;
        /// The shapes DrawnPage::Glyph places, y down, drawn once each.
        std::vector<geo::BRep2d> glyphs;
        Color4f background;
        double width = 0.0;
        double height = 0.0;
        PageMapping mapping;
    };

    /// `board` drawn as Board::pdfData describes.
    Result<BoardDrawing> drawBoard(const Board& board, const Environment& environment, FootprintPopupStyle footprintPopups);

    /// A number for a PDF, PostScript or SVG file.
    inline std::string drawingNumber(double value) {
        char buffer[32];
        std::snprintf(buffer, sizeof buffer, "%.4f", value < 5e-5 && value > -5e-5 ? 0.0 : value);
        return buffer;
    }

}  // namespace kicad::detail
