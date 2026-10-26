// Board text and text boxes.  The conventions of Board.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"

namespace kicad::board {

    /// `(gr_text TEXT (at X Y [ANGLE]) (layer LAYER [knockout]) (uuid U)
    /// (effects ...))`: text on the board, and a dimension's text.  `text`
    /// holds the text, its placement (an omitted `at` is (0 0) and is written)
    /// and its effects (see kicad::Text; `hidden` is unused).  A cached
    /// rendering (`render_cache`) is kept in `extra`.
    struct TextItem {
        kicad::Text text;
        /// Members of `(effects ...)` other than the typed ones.
        Extra effectsExtra;
        std::optional<std::string> layer;
        /// `knockout` after the layer name: the text is cut out of a filled area.
        bool knockout = false;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        Extra extra;

        friend bool operator==(const TextItem&, const TextItem&) = default;
    };

    /// `(gr_text_box TEXT (start X Y) (end X Y) ...)` on the board, and
    /// `fp_text_box` in a footprint.  A box is either axis-aligned, from
    /// `start` to `end`, or given by its four corners in `pts` (with `angle`).
    /// `text` holds the text and its effects (see kicad::Text; `hidden` is
    /// unused); its placement is the box's start and `(angle A)`.  The start is
    /// written when there are no corner points.
    struct TextBoxItem {
        kicad::Text text;
        /// Members of `(effects ...)` other than the typed ones.
        Extra effectsExtra;
        std::optional<Point2d> end;
        std::vector<PathElement> points;
        std::optional<Margins> margins;
        std::optional<std::string> layer;
        /// `knockout` after the layer name.
        bool knockout = false;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        std::optional<bool> border;
        std::optional<Stroke> stroke;
        Extra extra;

        friend bool operator==(const TextBoxItem&, const TextBoxItem&) = default;
    };

}  // namespace kicad::board
