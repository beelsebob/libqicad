/// @file
/// How a stroke is drawn beyond its width: how its ends are finished, how its
/// corners are joined, and how it is broken into dashes.
#pragma once

#include <algorithm>
#include <concepts>
#include <vector>

namespace qicad::geo {

    /// How a stroke's ends, corners and dashes are drawn, its lengths stored
    /// as `T`.  The defaults are those PDF and PostScript start a page with:
    /// cut-off ends, mitred corners and no dashes.
    template <std::floating_point T>
    struct StrokeStyle {
        /// How each end of an open run, and of each dash, is finished.
        enum class Cap {
            /// Cut square across at the end itself.
            butt,
            /// A half circle about the end, half the width in radius.
            round,
            /// Cut square across half the width beyond the end.
            square,
        };
        /// How two edges meet where the run turns a corner.
        enum class Join {
            /// The outer sides carried on until they meet, unless that is
            /// more than `mitreLimit` widths from the corner, when bevelled.
            mitre,
            /// An arc about the corner, half the width in radius.
            round,
            /// A straight cut across between the outer sides' ends.
            bevel,
        };

        Cap cap = Cap::butt;      ///< How its ends are drawn.
        Join join = Join::mitre;  ///< How its corners are drawn.
        /// The longest a mitre may be, as a multiple of the width (the
        /// distance between its tip and inner corner over the width): at
        /// least 1.
        T mitreLimit = 10;
        /// Alternating lengths drawn and left out along the run, starting
        /// with a dash and repeating; an odd count repeats
        /// with dashes and gaps swapped.  Empty (or all zero) is solid.  A
        /// zero-length dash draws only its caps: a dot, when round.
        std::vector<T> dashes;
        /// How far into `dashes` the run starts.
        T dashOffset = T{};

        /// Whether `dashes` leaves anything out.
        [[nodiscard]] bool dashed() const noexcept {
            return std::any_of(dashes.begin(), dashes.end(), [](T d) { return d > T{}; });
        }

        friend bool operator==(const StrokeStyle&, const StrokeStyle&) = default;
    };

}  // namespace qicad::geo
