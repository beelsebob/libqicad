// Routed tracks (segments and arcs) and vias.  The conventions of Board.hpp
// apply.
#pragma once

#include <optional>
#include <string>

#include "kicad/board/nets.hpp"
#include "kicad/common.hpp"
#include "kicad/drawing.hpp"

namespace kicad::board {

    /// `segment`: a straight track.
    struct Segment {
        Point start;
        Point end;
        std::optional<double> width;
        std::optional<std::string> layer;
        std::optional<NetReference> net;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        Extra extra;

        friend bool operator==(const Segment&, const Segment&) = default;
    };

    /// `arc`: a routed arc (start, mid, end).
    struct TrackArc {
        Point start;
        Point mid;
        Point end;
        std::optional<double> width;
        std::optional<std::string> layer;
        std::optional<NetReference> net;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        Extra extra;

        friend bool operator==(const TrackArc&, const TrackArc&) = default;
    };

    enum class ViaType {
        Through,  ///< No type atom.
        Blind,
        Buried,
        Micro,
    };

    struct ViaLayers {
        std::string start;
        std::string end;

        friend bool operator==(const ViaLayers&, const ViaLayers&) = default;
    };

    /// `(via [blind|buried|micro] MEMBER ...)`
    struct Via {
        ViaType type = ViaType::Through;
        Point at;
        std::optional<double> size;   ///< Diameter.
        std::optional<double> drill;  ///< Diameter.
        std::optional<ViaLayers> layers;
        std::optional<NetReference> net;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        std::optional<bool> free;
        std::optional<bool> removeUnusedLayers;
        std::optional<bool> keepEndLayers;
        std::optional<bool> startEndOnly;
        Extra extra;  ///< Padstack, protection and other members.

        friend bool operator==(const Via&, const Via&) = default;
    };

}  // namespace kicad::board
