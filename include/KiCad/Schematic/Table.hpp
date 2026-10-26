// Schematic tables.  The conventions of Schematic.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/Schematic/Graphic.hpp"
#include "KiCad/Schematic/Text.hpp"

namespace kicad::schematic {

    /// `(table_cell "TEXT" ...)`: a text box in a table.  `text` holds the
    /// text, its placement and its effects (see kicad::Text).
    struct TableCell {
        kicad::Text text;
        /// Members of `(effects ...)` other than the typed ones.
        Extra effectsExtra;
        std::optional<bool> excludeFromSimulation;
        Vector2d size;
        std::optional<Margins> margins;
        std::optional<CellSpan> span;
        std::optional<Fill> fill;
        std::optional<Uuid> uuid;
        Extra extra;

        friend bool operator==(const TableCell&, const TableCell&) = default;
    };

    struct Table {
        std::optional<std::int64_t> columnCount;
        std::optional<TableBorder> border;
        std::optional<TableSeparators> separators;
        std::vector<double> columnWidths;
        std::vector<double> rowHeights;
        std::optional<Uuid> uuid;
        std::vector<TableCell> cells;
        std::optional<bool> locked;
        CustomProperties customProperties;
        Extra extra;

        friend bool operator==(const Table&, const Table&) = default;
    };

}  // namespace kicad::schematic
