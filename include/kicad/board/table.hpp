// Tables on boards and in footprints.  The conventions of board.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/drawing.hpp"

namespace kicad::board {

    /// `(table_cell TEXT (start X Y) (end X Y) ...)`: a text box in a table.
    struct TableCell {
        std::string text;
        std::optional<Point> start;
        std::optional<Point> end;
        std::optional<std::vector<PathElement>> pts;
        std::optional<double> angle;
        std::optional<Margins> margins;
        std::optional<CellSpan> span;
        std::optional<std::string> layer;
        std::optional<Uuid> uuid;
        std::optional<Effects> effects;
        /// `(knockout B)`, from board::versions::cell_knockout (refused by the
        /// written format).
        std::optional<bool> knockout;
        Extra extra;

        friend bool operator==(const TableCell&, const TableCell&) = default;
    };

    /// `(table (column_count N) (layer L) [(border ...)] [(separators ...)]
    /// [(column_widths W...)] [(row_heights H...)] (cells (table_cell ...)...))`
    struct Table {
        std::optional<std::int64_t> column_count;
        std::optional<bool> locked;
        std::optional<std::string> layer;
        std::optional<TableBorder> border;
        std::optional<TableSeparators> separators;
        std::optional<std::vector<double>> column_widths;
        std::optional<std::vector<double>> row_heights;
        std::vector<TableCell> cells;
        std::optional<Uuid> uuid;
        Extra extra;

        friend bool operator==(const Table&, const Table&) = default;
    };

}  // namespace kicad::board
