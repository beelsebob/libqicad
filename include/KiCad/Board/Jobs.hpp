// The jobs that derive results from a board in the background (see Board's
// `jobs` section).  Unrelated to kicad::Jobset, KiCad's own job files.
#pragma once

#include <cstddef>

namespace kicad::board {

    /// A job a board can run, in an order in which each needs only those
    /// before it.
    enum class JobKind : std::size_t {
        Snapshot,          ///< A copy of the board and its standard inputs.
        TextSubstitution,  ///< Its text as it is drawn, its variables expanded.
        SpatialIndex,      ///< Board::spatialIndex(): where the board's items are.
        Clearances,        ///< The clearances between its copper items.
        ZoneFill,          ///< Board::zoneFills(): every zone filled, in rank order.
        DesignRules,       ///< Board::designRuleReport(): the board checked, its fills as ZoneFill made them.
        count,
    };

}  // namespace kicad::board
