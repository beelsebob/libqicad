/// @file
/// Generated drill charts and maps.  The conventions of Board.hpp apply.
#pragma once

#include <optional>
#include <string>

#include "QiCad/Board/ParentedItem.hpp"
#include "QiCad/Board/TableItem.hpp"
#include "QiCad/Clearances.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Geometry/Angle.hpp"
#include "QiCad/Nets.hpp"
#include "QiCad/PlacedItem.hpp"

namespace qicad::board {

    /// `(drill_chart (uuid U) [(locked B)] (layer L) ... TABLE-DATA...)`, from
    /// board::versions::drillCharts: a generated table, on a documentation
    /// layer.  The table data is held as a TableItem's and is the saved state,
    /// not something to regenerate; the generator settings (`units`,
    /// `precision`, `column`, `row_keys`, `filter`, `totals`, `row_shapes`),
    /// whose layouts the specification does not give, are kept in `extra`.
    struct DrillChartItem : TableItem {
        /// In order of display; none means the schema's default visible set, in
        /// which `tolerance` is right-aligned and hidden.
        std::vector<TableColumn> columns;
        /// A copy in board coordinates with no parent(): itself, as it is
        /// only ever a top-level item.
        [[nodiscard]] DrillChartItem toBoardSpace() const { return *this; }

        friend bool operator==(const DrillChartItem&, const DrillChartItem&) = default;
    };

    /// One hole drilled through a board, from Board::drilledHoles().
    struct DrilledHole {
        /// The via or pad.
        ItemReference reference;
        /// In board coordinates.
        Point2d centre;
        /// How long and wide it is, along its own axes: equal for a round hole,
        /// else a slot with round ends.
        Vector2d size;
        /// How a slot is turned on the board, as a position's angle.
        Angled angle;
        bool plated = true;  ///< Whether it is plated.
        /// The outermost copper layers it goes through, the one nearer the
        /// front first.
        std::string startLayer;
        std::string endLayer;        ///< The end of `startLayer`'s span nearer the back.
        std::optional<NetName> net;  ///< Its net, if any.

        friend bool operator==(const DrilledHole&, const DrilledHole&) = default;
    };

    /// `(span all|START END [backdrill] [npth])`
    struct DrillMapSpan {
        /// Both absent for `all`.
        std::optional<std::string> startLayer;
        std::optional<std::string> endLayer;  ///< The other end of the span.
        bool backdrill = false;               ///< Whether it is the backdrills of that span.
        bool npth = false;                    ///< Whether it is the unplated holes of that span.

        friend bool operator==(const DrillMapSpan&, const DrillMapSpan&) = default;
    };

    /// `(drill_map (uuid U) [(locked B)] (layer L) (offset X Y) (size L)
    /// (span ...) (outline_slots B) (guide_cross B) ...)`, from
    /// board::versions::drillCharts: a generated drill-symbol map, on a
    /// documentation layer.  It draws the board's holes and outline, moved by
    /// `offset`, so its geometry depends on the board: see
    /// Board::drillMapBoundingBox() and Board::drillMapHitTest().
    ///
    /// `offset` is held as the item's position.
    struct DrillMapItem : public PlacedItem, ParentedItem {
    public:
        /// A map of the board's holes moved by `position`, on `layer`.
        explicit DrillMapItem(const geo::RigidTransform& position = {}, const std::string& layer = {})
        : PlacedItem(position, layer)
        {}

        double size = 0.0;                 ///< The size of its symbols.
        DrillMapSpan span;                 ///< The holes it shows.
        std::optional<bool> outlineSlots;  ///< Whether slots are drawn by their outlines.
        std::optional<bool> guideCross;    ///< Whether its symbols have crosses to guide the eye.

        /// A copy in board coordinates with no parent(): itself, as it is
        /// only ever a top-level item.
        [[nodiscard]] DrillMapItem toBoardSpace() const { return *this; }

        friend bool operator==(const DrillMapItem&, const DrillMapItem&) = default;
    private:
        /// Fails with ErrorCode::InvalidArgument: the board is required.
        [[nodiscard]] Result<geo::Box2d> _localBoundingBox(const Environment& environment) const override;
        /// False: the board is required.
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

}  // namespace qicad::board
