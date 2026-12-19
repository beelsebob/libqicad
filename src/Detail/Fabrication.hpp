/// @file
/// Internal: what the Gerber and drill exports share.
#pragma once

#include <optional>
#include <string>

#include "QiCad/Board.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Geometry/BRep.hpp"

namespace qicad::detail {

    /// The board a manufacturing export reads: the board itself, or a copy
    /// with its zones refilled, and the environment to read it in.
    struct Prepared {
        std::optional<Board> refilled;
        Environment environment;
    };

    /// `out` made ready for `self`: its zones refilled on a copy when
    /// `refill`, under the custom `rules` when given, the environment's board
    /// the one read and its variant `variant` when given.
    [[nodiscard]] Result<void> prepareFabrication(const Board& self, const Environment& base, bool refill, const CustomRules* rules,
                                                  const std::optional<std::string>& variant, Prepared& out);

    /// The image of `layer` (any layer of `board`) as a Gerber plot under a
    /// fresh plot job draws it under the custom `rules`, if any (see
    /// Board::gerberData()), its flashes, regions and strokes united into one
    /// shape, in board coordinates.  `environment` must name `board`.
    [[nodiscard]] Result<geo::BRep2d> plotImage(const Board& board, const Environment& environment, const std::string& layer, const CustomRules* rules);

}  // namespace qicad::detail
