/// @file
/// Board text and text boxes.  The conventions of Board.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "QiCad/Board/ParentedItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/PlacedItem.hpp"

namespace qicad::board {

    /// `(gr_text TEXT (at X Y [ANGLE]) (layer LAYER [knockout]) (uuid U)
    /// (effects ...))`: text on the board, and a dimension's text.  `text`
    /// holds the text, its placement (an omitted `at` is (0 0) and is written)
    /// and its effects (see qicad::Text; `hidden` is unused).  A cached
    /// rendering (`render_cache`) is kept in `extra`.
    struct TextItem : public PlacedItem, ParentedItem {
    public:
        /// An empty text at `position`, on `layer`.
        explicit TextItem(const geo::RigidTransform& position = {}, const std::string& layer = {})
        : PlacedItem(position, layer)
        {}

        qicad::Text text;  ///< The text and its effects.
        /// Members of `(effects ...)` other than the typed ones.
        Extra effectsExtra;
        /// `knockout` after the layer name: the text is cut out of a filled area.
        bool knockout = false;

        /// The outlines of the text's glyphs as placed, from
        /// qicad::Text::polygons (which see for the fonts looked up in `environment`
        /// and the errors).
        [[nodiscard]] Result<std::vector<geo::Polygon2d>> polygons(const Environment& environment) const;

        /// The outlines of the text's glyphs as placed, as one shape with its
        /// curves kept, from qicad::Text::brep (which see for the turn of its
        /// loops, the fonts looked up in `environment` and the errors).
        [[nodiscard]] Result<geo::BRep2d> brep(const Environment& environment) const;
        
        /// A copy in board coordinates with no parent(): itself, as it is
        /// only ever a top-level item.
        [[nodiscard]] TextItem toBoardSpace() const { return *this; }

        friend bool operator==(const TextItem&, const TextItem&) = default;
    private:
        /// The smallest axis-aligned box containing the text as placed, from
        /// qicad::Text::measure (which see for the fonts looked up in `environment`
        /// and the errors).
        [[nodiscard]] Result<geo::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

    /// `(gr_text_box TEXT (start X Y) (end X Y) ...)` on the board, and
    /// `fp_text_box` in a footprint.  A box is either axis-aligned, from
    /// `start` to `end`, or given by its four corners in `pts` (with `angle`).
    /// `text` holds the text and its effects (see qicad::Text; `hidden` is
    /// unused); its placement is the box's start and `(angle A)`.  The start is
    /// written when there are no corner points.
    struct TextBoxItem : PlacedItem, ParentedItem {
    public:
        /// An empty text box at `position`, on `layer`.
        explicit TextBoxItem(const geo::RigidTransform& position = {}, const std::string& layer = {})
        : PlacedItem(position, layer)
        {}

        Text text;  ///< The text in it and its effects.
        /// Members of `(effects ...)` other than the typed ones.
        Extra effectsExtra;
        std::optional<Point2d> end;       ///< Its corner opposite `position`, when it is not turned.
        std::vector<PathElement> points;  ///< Its corners, when it is turned.
        std::optional<Margins> margins;   ///< The space between its edges and its text.
        /// `knockout` after the layer name.
        bool knockout = false;
        std::optional<bool> border;    ///< Whether its outline is drawn.
        std::optional<Stroke> stroke;  ///< How its outline is drawn.

        /// The outlines of the text's glyphs, set inside the frame: the frame (its
        /// corners turned back by the text's angle about its placement) less
        /// its margins (none when absent), with the text placed at the edge or
        /// middle its justification names on each axis (centred when absent;
        /// mirrored text starts from the opposite side) and turned with the
        /// frame, then outlined by qicad::Text::polygons (which see for
        /// the fonts looked up in `environment` and the errors).  Lines are not
        /// wrapped to the box's width.
        [[nodiscard]] Result<std::vector<geo::Polygon2d>> polygons(const Environment& environment) const;

        /// The outlines of the text's glyphs, set inside the frame as for
        /// polygons(), as one shape with its curves kept (see
        /// qicad::Text::brep).
        [[nodiscard]] Result<geo::BRep2d> brep(const Environment& environment) const;
        
        /// A copy in board coordinates with no parent(), its text
        /// and box scaled by the rules of Board::copperShapes().
        [[nodiscard]] TextBoxItem toBoardSpace() const;

        friend bool operator==(const TextBoxItem&, const TextBoxItem&) = default;
    private:
        /// The smallest axis-aligned box containing the box's frame: its corner
        /// points when it has them, else its start and end, widened on every
        /// side by half the stroke width unless `border` is false.  The text
        /// inside is not measured.
        [[nodiscard]] Result<geo::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

}  // namespace qicad::board
