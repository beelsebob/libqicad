/// @file
/// The region a board's Edge.Cuts shapes enclose, and what of them was left out
/// of it and why (see Board::outline()).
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
            drc::OutlineCondition condition = drc::OutlineCondition::Open;  ///< What is wrong.
            /// Where, in board coordinates: the two loose ends of a run that does
            /// not close, else where shapes meet that should not, the least by x
            /// and then y.  None for a board with no Edge.Cuts shapes.
            std::vector<Point2d> places;
            /// The Edge.Cuts shapes at fault, each once, in board order: those at
            /// the loose ends of a run, or those that meet.  None for a board with
            /// no Edge.Cuts shapes.
            std::vector<ItemReference> items;
            /// Whether any of what was left out for this lies outside the region,
            /// a cutout being outside it, by more than the join tolerance.  Only a
            /// hint: it is so of a board's edge that does not close round a cutout
            /// that does, leaving the cutout as the region, but also of a harmless
            /// line that overhangs the edge.  Always so of a region that is empty,
            /// unless there are no Edge.Cuts shapes.
            bool outsideRegion = false;

            friend bool operator==(const OutlineFault&, const OutlineFault&) = default;
        };

        /// A board's outline.
        struct Outline {
            /// What its sound loops enclose, in board coordinates: outer loops and
            /// cutouts.  Empty if there are none.
            geo::BRep2d region;
            /// What was left out of the region, and why.
            std::vector<OutlineFault> faults;

            friend bool operator==(const Outline&, const Outline&) = default;
        };

    }  // namespace board

}  // namespace qicad
