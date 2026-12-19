/// @file
/// Internal: the board-wide drill counts its text can show.
#pragma once

#include <cstddef>

#include "QiCad/Board.hpp"

namespace qicad::detail {

    /// The board's drill operations, distinct hole locations and
    /// drill-symbol groups, from every hole a drill map can mark, grouped
    /// under the board's drill-symbol profile.
    struct DrillTotals {
        std::size_t operations = 0;
        std::size_t sites = 0;
        std::size_t groups = 0;
    };

    /// The totals of `board`.
    [[nodiscard]] DrillTotals drillTotals(const board::Content& board);

}  // namespace qicad::detail
