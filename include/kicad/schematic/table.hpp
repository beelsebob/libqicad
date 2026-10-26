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

namespace kicad::schematic {

    struct TableCell {
        std::string text;
        std::optional<bool> excludeFromSim;
        Placement at;
        Size size;
        std::optional<Margins> margins;
        std::optional<CellSpan> span;
        std::optional<Fill> fill;
        std::optional<Effects> effects;
        std::optional<Uuid> uuid;
        Extra extra;

        friend bool operator==(const TableCell&, const TableCell&) = default;
    };

    struct Table {
        std::optional<std::int64_t> columnCount;
        std::optional<TableBorder> border;
        std::optional<TableSeparators> separators;
        std::optional<std::vector<double>> columnWidths;
        std::optional<std::vector<double>> rowHeights;
        std::optional<Uuid> uuid;
        std::vector<TableCell> cells;
        std::optional<bool> locked;
        CustomProperties customProperties;
        Extra extra;

        friend bool operator==(const Table&, const Table&) = default;
    };

}  // namespace kicad::schematic
