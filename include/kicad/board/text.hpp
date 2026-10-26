// Board text and text boxes.  The conventions of board.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/drawing.hpp"

namespace kicad::board {

    /// `(gr_text TEXT (at X Y [ANGLE]) (layer LAYER [knockout]) (uuid U)
    /// (effects ...))`: text on the board, and a dimension's text.  A cached
    /// rendering (`render_cache`) is kept in `extra`.
    struct Text {
        std::string text;
        std::optional<Placement> at;
        std::optional<std::string> layer;
        /// `knockout` after the layer name: the text is cut out of a filled area.
        bool knockout = false;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        std::optional<Effects> effects;
        Extra extra;

        friend bool operator==(const Text&, const Text&) = default;
    };

    /// `(gr_text_box TEXT (start X Y) (end X Y) ...)` on the board, and
    /// `fp_text_box` in a footprint.  A box is either axis-aligned, from `start`
    /// to `end`, or given by its four corners in `pts` (with `angle`).
    struct TextBox {
        std::string text;
        std::optional<Point> start;
        std::optional<Point> end;
        std::optional<std::vector<PathElement>> pts;
        std::optional<double> angle;
        std::optional<Margins> margins;
        std::optional<std::string> layer;
        /// `knockout` after the layer name.
        bool knockout = false;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        std::optional<Effects> effects;
        std::optional<bool> border;
        std::optional<Stroke> stroke;
        Extra extra;

        friend bool operator==(const TextBox&, const TextBox&) = default;
    };

}  // namespace kicad::board
