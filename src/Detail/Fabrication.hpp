// Internal: what the Gerber and drill exports share.
#pragma once

#include <optional>
#include <string>

#include "KiCad/Board.hpp"
#include "KiCad/Environment.hpp"

namespace kicad::detail {

    /// The board a manufacturing export reads: the board itself, or a copy
    /// with its zones refilled, and the environment to read it in.
    struct Prepared {
        std::optional<Board> refilled;
        Environment environment;
    };

    /// `out` made ready for `self`: its zones refilled on a copy when
    /// `refill`, the environment's board the one read and its variant
    /// `variant` when given.
    [[nodiscard]] Result<void> prepareFabrication(const Board& self, const Environment& base, bool refill, const std::optional<std::string>& variant,
                                                  Prepared& out);

}  // namespace kicad::detail
