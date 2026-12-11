// Schematic tables.  The conventions of Schematic.hpp apply.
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
        explicit TableCell(const geo::RigidTransform& position = {})
        : PositionedItem(position)
        {}

        qicad::Text text;
        /// Members of `(effects ...)` other than the typed ones.
        Extra effectsExtra;
        std::optional<bool> excludeFromSimulation;
        Vector2d size;
        std::optional<Margins> margins;
        std::optional<CellSpan> span;
        std::optional<Fill> fill;

        friend bool operator==(const TableCell&, const TableCell&) = default;

    private:
        /// The cell's box, as for TextBoxItem, without a stroke (a cell has
        /// none).
        [[nodiscard]] Result<geo::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

    struct TableItem : qicad::Item {
        std::optional<std::int64_t> columnCount;
        std::optional<TableBorder> border;
        std::optional<TableSeparators> separators;
        std::vector<double> columnWidths;
        std::vector<double> rowHeights;
        std::optional<Uuid> uuid;
        std::vector<TableCell> cells;
        std::optional<bool> locked;
        CustomProperties customProperties;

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
