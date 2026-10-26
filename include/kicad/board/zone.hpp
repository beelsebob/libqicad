// Copper zones and rule areas.  The conventions of board.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "kicad/board/nets.hpp"
#include "kicad/common.hpp"
#include "kicad/drawing.hpp"

namespace kicad::board {

    enum class HatchStyle {
        None,
        Edge,
        Full
    };

    /// `(hatch STYLE PITCH)`
    struct ZoneHatch {
        HatchStyle style = HatchStyle::Edge;
        double pitch = 0.0;

        friend bool operator==(const ZoneHatch&, const ZoneHatch&) = default;
    };

    enum class PadConnection {
        Yes,
        No,
        ThruHoleOnly
    };

    /// `(connect_pads [MODE] [(clearance X)])`
    struct ZoneConnectPads {
        std::optional<PadConnection> mode;
        std::optional<double> clearance;
        Extra extra;

        friend bool operator==(const ZoneConnectPads&, const ZoneConnectPads&) = default;
    };

    enum class ZoneFillMode {
        Segment,
        Polygon,
        Hatch,
        Thieving
    };

    /// Zone `(fill [yes] [(mode MODE)] TUNING ...)`; tuning members are in `extra`.
    struct ZoneFill {
        std::optional<bool> filled;
        std::optional<ZoneFillMode> mode;
        Extra extra;

        friend bool operator==(const ZoneFill&, const ZoneFill&) = default;
    };

    enum class KeepoutRule {
        Allowed,
        NotAllowed
    };

    /// `(keepout (tracks RULE) (vias RULE) (copperpour RULE) (pads RULE) (footprints RULE))`
    struct ZoneKeepout {
        std::optional<KeepoutRule> tracks;
        std::optional<KeepoutRule> vias;
        std::optional<KeepoutRule> copperpour;
        std::optional<KeepoutRule> pads;
        std::optional<KeepoutRule> footprints;
        Extra extra;

        friend bool operator==(const ZoneKeepout&, const ZoneKeepout&) = default;
    };

    /// `(polygon (pts ...))`: the authoritative outline.
    struct ZonePolygon {
        std::vector<PathElement> pts;
        Extra extra;

        friend bool operator==(const ZonePolygon&, const ZonePolygon&) = default;
    };

    /// `(filled_polygon [(layer L)] [(island BOOL)] (pts ...))`: cached fill.
    struct FilledPolygon {
        std::optional<std::string> layer;
        std::optional<bool> island;
        std::vector<PathElement> pts;
        Extra extra;

        friend bool operator==(const FilledPolygon&, const FilledPolygon&) = default;
    };

    struct Zone {
        std::optional<NetRef> net;
        /// Written as `(layer L)` when there is one layer, else `(layers ...)`.
        std::optional<StringList> layers;
        std::optional<std::string> name;
        std::optional<Uuid> uuid;
        std::optional<ZoneHatch> hatch;
        std::optional<std::int64_t> priority;
        std::optional<ZoneConnectPads> connect_pads;
        std::optional<double> min_thickness;
        std::optional<ZoneFill> fill;
        std::optional<ZoneKeepout> keepout;
        std::optional<bool> locked;
        std::vector<ZonePolygon> polygons;
        /// Cached fill results.  Clear these when changing the outline.
        std::vector<FilledPolygon> filled_polygons;
        Extra extra;  ///< e.g. `fill_segments` and other cache forms.

        friend bool operator==(const Zone&, const Zone&) = default;
    };

}  // namespace kicad::board
