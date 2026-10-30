// Copper zones and rule areas.  The conventions of Board.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/Geometry/BRep.hpp"
#include "KiCad/PositionedItem.hpp"
#include "KiCad/Nets.hpp"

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
        ThermalReliefs,  ///< No keyword.
        Yes,
        No,
        ThroughHoleOnly
    };

    /// `(connect_pads [MODE] [(clearance X)])`
    struct ZoneConnectPads {
        PadConnection mode = PadConnection::ThermalReliefs;
        double clearance = 0.0;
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
    /// `(mode polygon)` is the default and is not written.
    struct ZoneFill {
        bool filled = false;
        ZoneFillMode mode = ZoneFillMode::Polygon;
        Extra extra;

        friend bool operator==(const ZoneFill&, const ZoneFill&) = default;
    };

    enum class KeepoutRule {
        Allowed,
        NotAllowed
    };

    /// `(keepout (tracks RULE) (vias RULE) (copperpour RULE) (pads RULE) (footprints RULE))`
    struct ZoneKeepout {
        KeepoutRule tracks = KeepoutRule::NotAllowed;
        KeepoutRule vias = KeepoutRule::NotAllowed;
        KeepoutRule copperpour = KeepoutRule::NotAllowed;
        KeepoutRule pads = KeepoutRule::Allowed;
        KeepoutRule footprints = KeepoutRule::Allowed;
        Extra extra;

        friend bool operator==(const ZoneKeepout&, const ZoneKeepout&) = default;
    };

    /// `(polygon (pts ...))`: the authoritative outline, as one loop.  Records
    /// in `pts` other than `xy` and `arc` are dropped when read.
    struct ZonePolygon {
        geometry::BRep2d shape;
        Extra extra;

        friend bool operator==(const ZonePolygon&, const ZonePolygon&) = default;
    };

    /// `(filled_polygon [(layer L)] [(island BOOL)] (pts ...))`: cached fill, as
    /// one loop.  An empty layer and a false island are not written.
    struct FilledPolygon {
        std::string layer;
        bool island = false;
        geometry::BRep2d shape;
        Extra extra;

        friend bool operator==(const FilledPolygon&, const FilledPolygon&) = default;
    };

    struct ZoneItem : PositionedItem {
    public:
        explicit ZoneItem(const geometry::RigidTransform& transform = {})
        : PositionedItem(transform)
        {}
        
        std::optional<NetName> net;
        /// Written as `(layer L)` when there is one layer, else `(layers ...)`.
        StringList layers;
        std::string name;  ///< Not written when empty.
        std::optional<ZoneHatch> hatch;
        std::optional<std::int64_t> priority;
        std::optional<ZoneConnectPads> connectPads;
        std::optional<double> minThickness;
        std::optional<ZoneFill> fill;
        std::optional<ZoneKeepout> keepout;
        std::vector<ZonePolygon> polygons;
        /// Cached fill results.  Clear these when changing the outline.
        std::vector<FilledPolygon> filledPolygons;

        friend bool operator==(const ZoneItem&, const ZoneItem&) = default;
    private:
        /// The smallest axis-aligned box containing every outline polygon (not
        /// the cached fill); the empty box at the origin for a zone with no
        /// outline points.
        [[nodiscard]] Result<geometry::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

}  // namespace kicad::board
