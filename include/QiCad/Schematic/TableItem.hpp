/// @file
/// Schematic tables.  The conventions of Schematic.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Item.hpp"
#include "QiCad/PositionedItem.hpp"
#include "QiCad/Schematic/ShapeItem.hpp"
#include "QiCad/Schematic/TextItem.hpp"

namespace qicad::schematic {

    /// `(table_cell "TEXT" ...)`: a text box in a table.  `text` holds the
    /// text and its effects (see qicad::Text); the item's position is its
    /// placement.
    struct TableCell : qicad::PositionedItem {
    public:
        /// An empty cell at `position`.
        explicit TableCell(const geo::RigidTransform& position = {})
        : PositionedItem(position)
        {}

        qicad::Text text;  ///< The text in it and its effects.
        /// Members of `(effects ...)` other than the typed ones.
        Extra effectsExtra;
        std::optional<bool> excludeFromSimulation;  ///< Whether it is left out of simulation.
        Vector2d size;                              ///< Its width and height.
        std::optional<Margins> margins;             ///< The space between its edges and its text.
        std::optional<CellSpan> span;               ///< How many columns and rows it spans.
        std::optional<Fill> fill;                   ///< How it is filled.

        friend bool operator==(const TableCell&, const TableCell&) = default;

    private:
        /// The cell's box, as for TextBoxItem, without a stroke (a cell has
        /// none).
        [[nodiscard]] Result<geo::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

    /// `(table ...)`: cells in columns and rows.
    struct TableItem : qicad::Item {
        std::optional<std::int64_t> columnCount;    ///< How many columns it has.
        std::optional<TableBorder> border;          ///< How its outline is drawn.
        std::optional<TableSeparators> separators;  ///< How the lines between its cells are drawn.
        std::vector<double> columnWidths;           ///< How wide each column is.
        std::vector<double> rowHeights;             ///< How high each row is.
        std::optional<Uuid> uuid;                   ///< Its UUID, if it has one.
        std::vector<TableCell> cells;               ///< Its cells, a row at a time.
        std::optional<bool> locked;                 ///< Whether it is locked.
        CustomProperties customProperties;          ///< Its `custom_property` records.

        /// The smallest axis-aligned box containing every cell, widened on
        /// every side by half the border stroke width unless the external
        /// border is turned off; the empty box at the origin for a table with
        /// no cells.
        [[nodiscard]] Result<geo::Box2d> boundingBox(const Environment& environment) const override;
        /// The bounding box, unturned.
        [[nodiscard]] Result<geo::OrientedBox2d> orientedBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool hitTest(const Environment& environment, const Point3d& point) const override;

        friend bool operator==(const TableItem&, const TableItem&) = default;
    };

}  // namespace qicad::schematic
