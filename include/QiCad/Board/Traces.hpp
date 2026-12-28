/// @file
/// Traces: tracks that run on from one another, each drawn and edited as one polyline.  The
/// board format has only the tracks, so which make a trace is this library's own to say (see
/// SegmentItem::trace).
#pragma once

#include <cstddef>
#include <span>
#include <vector>

#include "QiCad/Board/Item.hpp"

namespace qicad::board {

    /// How close two ends of tracks must be to meet, in millimetres.
    inline constexpr double traceTolerance = 0.01;

    /// One track of a trace.
    struct TracePiece {
        std::size_t item = 0;   ///< Which of the items it is.
        bool reversed = false;  ///< Whether the trace runs along it from its end to its start.

        friend bool operator==(const TracePiece&, const TracePiece&) = default;
    };

    /// Tracks that run on from one another.
    struct Trace {
        std::vector<TracePiece> pieces;  ///< In the order they follow each other; at least one.

        friend bool operator==(const Trace&, const Trace&) = default;
    };

    /// The traces of `items`, in the order of the first item of each.  Every segment and arc is in
    /// one: by itself if it has no TracePlace.  Tracks given the same trace are more than one
    /// where they do not meet, or are on another layer or net.
    [[nodiscard]] std::vector<Trace> traces(std::span<const Item> items);

    /// A group whose members are the tracks of traces, and other such groups: a bus, as KiCad has it.
    struct TraceGroup {
        std::size_t item = 0;                ///< Which of the items the group is.
        std::optional<std::size_t> parent;   ///< Which of the groups found with it holds it, if one does.
        std::vector<std::size_t> traces;     ///< Which of the traces it holds itself, in order.
        std::vector<std::size_t> groups;     ///< Which of the groups found with it it holds itself, in order.

        friend bool operator==(const TraceGroup&, const TraceGroup&) = default;
    };

    /// The groups of `items` that hold `traces`, those of the same items: each GroupItem that has LengthMatching, or no
    /// members but tracks, vias and such groups, and holds at least two traces or groups of them itself; one with only one
    /// counts as that.  A trace is in
    /// the group that the first of its tracks to be in any is in.
    [[nodiscard]] std::vector<TraceGroup> traceGroups(std::span<const Item> items, std::span<const Trace> traces);

    /// Gives a trace to each track of `items` that has none, joining those that meet end to end:
    /// where the ends of just two tracks are within traceTolerance of each other, on one layer and
    /// net, with neither a via nor the centre of a pad there.  Tracks that have a trace are joined
    /// only to ones that had none.  A trace may change its width on the way, but not whether it is
    /// locked.  Tracks of a trace that a group holds some of are made members of it.  The items it changed, in order.
    std::vector<std::size_t> stitchTraces(std::span<Item> items);

}  // namespace qicad::board
