/// @file
/// Tables on boards and in footprints.  The conventions of Board.hpp apply.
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

    /// `(column (id ID) [(name STRING)] [(justify left|center|right)] [(width L)]
    /// [(hide B)])`: one column of a generated table, of a stackup table or of a
    /// drill chart.
    struct TableColumn {
        /// The column's identity: for a stackup table, `layer`, `type`,
        /// `material`, `thickness`, `color`, `epsilon_r` or `loss_tangent`; for
        /// a drill chart, one of its own.
        std::string id;
        /// The heading; absent means the default for `id`.
        std::optional<std::string> name;
        /// Absent means right for `thickness`, `epsilon_r` and `loss_tangent` in
        /// a stackup table, and right for `tolerance` in a drill chart, and left
        /// for the others.
        std::optional<HorizontalJustification> justification;
        /// From 0, which means automatic, to 1000.
        double width = 0.0;
        /// A hidden column keeps its place here, but has no cells.
        bool hidden = false;
        Extra extra;  ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const TableColumn&, const TableColumn&) = default;
    };

    /// `(table_cell TEXT (start X Y) (end X Y) ...)`: a text box in a table,
    /// whose `text` is held as a TextBoxItem's: its start is the position, and
    /// `end` and `points` stay in board coordinates.
    struct TableCell : PlacedItem {
    public:
        /// An empty cell at `position`, on `layer`.
        explicit TableCell(const geo::RigidTransform& position = {}, const std::string& layer = {})
        : PlacedItem(position, layer)
        {}

        qicad::Text text;  ///< The text in it and its effects.
        /// Members of `(effects ...)` other than the typed ones.
        Extra effectsExtra;
        std::optional<Point2d> end;       ///< Its corner opposite `position`, when it is not turned.
        std::vector<PathElement> points;  ///< Its corners, when it is turned.
        std::optional<Margins> margins;   ///< The space between its edges and its text.
        std::optional<CellSpan> span;     ///< How many columns and rows it spans.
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
        std::optional<std::int64_t> columnCount;    ///< How many columns it has.
        std::optional<bool> locked;                 ///< Whether it is locked.
        std::optional<std::string> layer;           ///< The layer it is drawn on.
        std::optional<TableBorder> border;          ///< How its outline is drawn.
        std::optional<TableSeparators> separators;  ///< How the lines between its cells are drawn.
        std::vector<double> columnWidths;           ///< How wide each column is.
        std::vector<double> rowHeights;             ///< How high each row is.
        std::vector<TableCell> cells;               ///< Its cells, a row at a time.
        std::optional<Uuid> uuid;                   ///< Its UUID, if it has one.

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
