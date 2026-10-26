// Schematic tables.  The conventions of schematic.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/drawing.hpp"
#include "kicad/schematic/graphic.hpp"
#include "kicad/schematic/text.hpp"

namespace kicad {

    /// `(span COLUMNS ROWS)`
    struct CellSpan {
        std::int64_t columns = 1;
        std::int64_t rows = 1;

        friend bool operator==(const CellSpan&, const CellSpan&) = default;
    };

    struct SchTableCell {
        std::string text;
        std::optional<bool> exclude_from_sim;
        Placement at;
        Size size;
        std::optional<Margins> margins;
        std::optional<CellSpan> span;
        std::optional<SchFill> fill;
        std::optional<Effects> effects;
        std::optional<Uuid> uuid;
        Extra extra;

        friend bool operator==(const SchTableCell&, const SchTableCell&) = default;
    };

    /// `(border (external yes|no) (header yes|no) [(stroke ...)])`
    struct TableBorder {
        std::optional<bool> external;
        std::optional<bool> header;
        std::optional<Stroke> stroke;
        Extra extra;

        friend bool operator==(const TableBorder&, const TableBorder&) = default;
    };

    /// `(separators (rows yes|no) (cols yes|no) [(stroke ...)])`
    struct TableSeparators {
        std::optional<bool> rows;
        std::optional<bool> cols;
        std::optional<Stroke> stroke;
        Extra extra;

        friend bool operator==(const TableSeparators&, const TableSeparators&) = default;
    };

    struct SchTable {
        std::optional<std::int64_t> column_count;
        std::optional<TableBorder> border;
        std::optional<TableSeparators> separators;
        std::optional<std::vector<double>> column_widths;
        std::optional<std::vector<double>> row_heights;
        std::optional<Uuid> uuid;
        std::vector<SchTableCell> cells;
        std::optional<bool> locked;
        CustomProperties custom_properties;
        Extra extra;

        friend bool operator==(const SchTable&, const SchTable&) = default;
    };

}  // namespace kicad
