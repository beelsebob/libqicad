/// @file
/// How long traces are to be, by themselves or as each other, and how far apart: this library's own, as KiCad has only the tracks and the groups that hold
/// them (see GroupItem::matching and TracePlace::length).
#pragma once

#include <optional>

namespace qicad::board {

    /// What the meanders that make traces longer are to be like.
    struct BusMeanders {
        /// Which sides of a trace they go to, as it goes along: `Either` is one side of each trace, whichever has room.
        enum class Sides {
            Left,
            Right,
            Either,
            Both
        };
        /// The angle they turn by, and whether on arcs.
        enum class Style {
            Slanted,
            SlantedRound,
            Square,
            SquareRound
        };
        /// Where along the bus they go: near where each trace gets shorter than the longest; as near its start or its end, or the middle of each, as they can;
        /// or where they have the traces next to each other couple least.
        enum class Mode {
            AtError,
            FromStart,
            FromEnd,
            Centred,
            Interleaved
        };

        double furthest = 4.0;  ///< How far from the line of the trace they go at the most, in millimetres.
        double longest = 5.0;   ///< How far along it each goes at the most, from where it leaves that to where it is back.
        Sides sides = Sides::Both;
        Style style = Style::SquareRound;
        double shortest =
            0.0;  ///< How far along it each goes at the least, and the trace itself from one to the next; nought for as short as the trace's width has it.
        Mode mode = Mode::AtError;

        friend bool operator==(const BusMeanders&, const BusMeanders&) = default;
    };

    /// How long a trace is to be, or how nearly as long as each other the traces of a group are, and how far apart those go.
    struct LengthMatching {
        /// How long a trace by itself is to be, in millimetres; none for however long it is.  Not for groups.
        std::optional<double> length = std::nullopt;
        /// How far from that it can be; or for a group, how much longer than the shortest of all the traces in it, those of groups in it too, the longest can be.
        std::optional<double> within = std::nullopt;
        BusMeanders meanders = {};  ///< What the meanders that make them longer are like.
        /// The least and the most that those next to each other in the group can be apart where they run side by side, from edge to edge, but for their
        /// meanders.  For a group in it, how far that is from what is next to it; its own say how far apart those in it are.
        std::optional<double> leastSeparation = std::nullopt, mostSeparation = std::nullopt;

        friend bool operator==(const LengthMatching&, const LengthMatching&) = default;
    };

}  // namespace qicad::board
