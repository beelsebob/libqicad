// The region a board's Edge.Cuts shapes enclose, and what is wrong with them
// when they enclose none (see Board::outline()).
#pragma once

#include <string_view>
#include <vector>

#include "QiCad/Clearances.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Vector.hpp"

namespace qicad {

    namespace drc {

        /// What is wrong with an outline, the board's or a courtyard's.
        enum class OutlineCondition {
            Missing,       ///< Nothing to make one of.
            Open,          ///< A run of shapes that does not close.
            SelfCrossing,  ///< A loop that crosses or runs back over itself, enclosing no one region.
            Crossing,      ///< Two loops that cross, or one twice over.
        };

        /// `not a closed shape`, and the like.
        [[nodiscard]] std::string_view to_string(OutlineCondition condition) noexcept;

    }  // namespace drc

    namespace board {

        /// One thing wrong with a board's outline.
        struct OutlineFault {
            drc::OutlineCondition condition = drc::OutlineCondition::Open;
            /// Where, in board coordinates: the two loose ends of a run that does
            /// not close, else where shapes meet that should not, the least by x
            /// and then y.  None for a board with no Edge.Cuts shapes.
            std::vector<Point2d> places;
            /// The Edge.Cuts shapes at fault, each once, in board order: those at
            /// the loose ends of a run, or those that meet.  None for a board with
            /// no Edge.Cuts shapes.
            std::vector<ItemReference> items;

            friend bool operator==(const OutlineFault&, const OutlineFault&) = default;
        };

        /// A board's outline.
        struct Outline {
            /// What it encloses, in board coordinates: outer loops and cutouts.
            /// Empty if there is any fault.
            geo::BRep2d region;
            std::vector<OutlineFault> faults;

            friend bool operator==(const Outline&, const Outline&) = default;
        };

    }  // namespace board

}  // namespace qicad
