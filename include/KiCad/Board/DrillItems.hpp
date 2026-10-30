// Generated drill charts and maps.  The conventions of Board.hpp apply.
#pragma once

#include <optional>
#include <string>

#include "KiCad/Board/TableItem.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/PlacedItem.hpp"

namespace kicad::board {

    /// `(drill_chart (uuid U) [(locked B)] (layer L) ... TABLE-DATA...)`, from
    /// board::versions::drillCharts: a generated table, on a documentation
    /// layer.  The table data is held as a TableItem's and is the saved state,
    /// not something to regenerate; the generator settings (`units`,
    /// `precision`, `column`, `row_keys`, `filter`, `totals`, `row_shapes`),
    /// whose layouts the specification does not give, are kept in `extra`.
    struct DrillChartItem : TableItem {
        friend bool operator==(const DrillChartItem&, const DrillChartItem&) = default;
    };

    /// `(span all|START END [backdrill] [npth])`
    struct DrillMapSpan {
        /// Both absent for `all`.
        std::optional<std::string> startLayer;
        std::optional<std::string> endLayer;
        bool backdrill = false;
        bool npth = false;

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
    struct DrillMapItem : public PlacedItem {
    public:
        explicit DrillMapItem(const geometry::RigidTransform& position = {}, const std::string& layer = {})
        : PlacedItem(position, layer)
        {}

        double size = 0.0;
        DrillMapSpan span;
        std::optional<bool> outlineSlots;
        std::optional<bool> guideCross;

        friend bool operator==(const DrillMapItem&, const DrillMapItem&) = default;
    private:
        /// Fails with ErrorCode::InvalidArgument: the board is required.
        [[nodiscard]] Result<geometry::Box2d> _localBoundingBox(const Environment& environment) const override;
        /// False: the board is required.
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

}  // namespace kicad::board
