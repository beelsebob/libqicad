/// @file
/// Generated stackup tables.  The conventions of Board.hpp apply.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "QiCad/Board/TableItem.hpp"
#include "QiCad/Drawing.hpp"

namespace qicad::board {

    /// `(column (id ID) [(name STRING)] [(justify left|center|right)] [(width L)]
    /// [(hide B)])`
    struct StackupTableColumn {
        /// `layer`, `type`, `material`, `thickness`, `color`, `epsilon_r` or
        /// `loss_tangent`.
        std::string id;
        /// The heading; absent means the default for `id`.
        std::optional<std::string> name;
        /// Absent means right for `thickness`, `epsilon_r` and `loss_tangent`, and
        /// left for the others.
        std::optional<HorizontalJustification> justification;
        /// From 0, which means automatic, to 1000.
        double width = 0.0;
        /// A hidden column keeps its place here, but has no cells.
        bool hidden = false;
        Extra extra;  ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const StackupTableColumn&, const StackupTableColumn&) = default;
    };

    /// The unit a stackup table shows a thickness in.
    enum class StackupTableUnits {
        Millimetres,  ///< Millimetres.
        Inches,       ///< Inches.
        Mils          ///< Thousandths of an inch.
    };

    /// `(stackup_table (uuid U) [(locked B)] (layer L) [(units mm|inch|mils)]
    /// [(precision N)] [(column ...)...] [(row_keys (key ROW STRING)...)]
    /// TABLE-DATA...)`, from board::versions::stackupTables: a generated table of the
    /// board's stackup, on a documentation layer.  The table data is held as a
    /// TableItem's and is the saved state, not something to regenerate.
    struct StackupTableItem : TableItem {
        /// Of the lengths it shows.
        StackupTableUnits units = StackupTableUnits::Millimetres;
        /// Decimal places of those, from 0 to 6.
        std::int64_t precision = 3;
        /// In order of display; none means all seven, in the order `id` lists them.
        /// Columns with an unknown `id`, or one already used, are not shown, and are
        /// kept in `extra`.
        std::vector<StackupTableColumn> columns;
        /// What each row of cells is of, by its index, 0 being the heading:
        /// `L:F.Cu` for a layer, `D:F.Cu:0` for the first sublayer of the dielectric
        /// below one.
        std::map<std::int64_t, std::string> rowKeys;

        /// A copy in board coordinates with no parent(): itself, as it is
        /// only ever a top-level item.
        [[nodiscard]] StackupTableItem toBoardSpace() const { return *this; }

        friend bool operator==(const StackupTableItem&, const StackupTableItem&) = default;
    };

}  // namespace qicad::board
