// Tables on boards and in footprints.  The conventions of Board.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "QiCad/Board/ParentedItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/PlacedItem.hpp"

namespace qicad::board {

    /// `(table_cell TEXT (start X Y) (end X Y) ...)`: a text box in a table,
    /// whose `text` is held as a TextBoxItem's: its start is the position, and
    /// `end` and `points` stay in board coordinates.
    struct TableCell : PlacedItem {
    public:
        explicit TableCell(const geo::RigidTransform& position = {}, const std::string& layer = {})
        : PlacedItem(position, layer)
        {}

        qicad::Text text;
        /// Members of `(effects ...)` other than the typed ones.
        Extra effectsExtra;
        std::optional<Point2d> end;
        std::vector<PathElement> points;
        std::optional<Margins> margins;
        std::optional<CellSpan> span;
        /// `(knockout B)`, from board::versions::cellKnockout (refused by the
        /// written format).
        std::optional<bool> knockout;

        friend bool operator==(const TableCell&, const TableCell&) = default;

    private:
        /// The cell's frame, as for TextBoxItem, without a stroke (a cell has
        /// none).
        [[nodiscard]] Result<geo::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

    /// `(table (column_count N) (layer L) [(border ...)] [(separators ...)]
    /// [(column_widths W...)] [(row_heights H...)] (cells (table_cell ...)...))`
    struct TableItem : qicad::Item, ParentedItem {
        std::optional<std::int64_t> columnCount;
        std::optional<bool> locked;
        std::optional<std::string> layer;
        std::optional<TableBorder> border;
        std::optional<TableSeparators> separators;
        std::vector<double> columnWidths;
        std::vector<double> rowHeights;
        std::vector<TableCell> cells;
        std::optional<Uuid> uuid;

        /// The smallest axis-aligned box containing every cell's frame, widened
        /// on every side by half the border stroke width unless the external
        /// border is turned off; the empty box at the origin for a table with
        /// no cells.
        [[nodiscard]] Result<geo::Box2d> boundingBox(const Environment& environment) const override;
        /// The bounding box, unturned.
        [[nodiscard]] Result<geo::OrientedBox2d> orientedBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool hitTest(const Environment& environment, const Point3d& point) const override;

        /// A copy in board coordinates with no parent(), its cells,
        /// columns and rows scaled by the rules of Board::copperShapes().
        [[nodiscard]] TableItem toBoardSpace() const;

        friend bool operator==(const TableItem&, const TableItem&) = default;
    };

}  // namespace qicad::board
