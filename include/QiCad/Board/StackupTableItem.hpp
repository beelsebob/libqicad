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
        std::vector<TableColumn> columns;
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
