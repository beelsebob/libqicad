// Routed tracks (segments and arcs) and vias.  The conventions of Board.hpp
// apply.
#pragma once

#include <optional>
#include <string>

#include "KiCad/Board/Nets.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"

namespace kicad::board {

    /// `segment`: a straight track.
    struct Segment {
        Point2d start;
        Point2d end;
        std::optional<double> width;
        std::optional<std::string> layer;
        std::optional<NetReference> net;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        Extra extra;

        /// The smallest axis-aligned box containing the segment, widened on
        /// every side by half the track width.
        [[nodiscard]] geometry::Box2d boundingBox() const;

        friend bool operator==(const Segment&, const Segment&) = default;
    };

    /// `arc`: a routed arc (start, mid, end).
    struct TrackArc {
        Point2d start;
        Point2d mid;
        Point2d end;
        std::optional<double> width;
        std::optional<std::string> layer;
        std::optional<NetReference> net;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        Extra extra;

        /// The smallest axis-aligned box containing the arc, widened on every
        /// side by half the track width.
        [[nodiscard]] geometry::Box2d boundingBox() const;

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
        Point2d at;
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

        /// The square around the via's diameter, centred on its position.
        [[nodiscard]] geometry::Box2d boundingBox() const;

        friend bool operator==(const Via&, const Via&) = default;
    };

}  // namespace kicad::board
