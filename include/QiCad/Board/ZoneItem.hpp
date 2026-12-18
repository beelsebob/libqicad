// Copper zones and rule areas.  The conventions of Board.hpp apply.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "QiCad/Board/ParentedItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/PositionedItem.hpp"
#include "QiCad/Nets.hpp"

namespace qicad::board {

    // Zone settings are optional where the file may leave them out: an absent
    // setting inherits the project's `defaults.zones` value, which is not the
    // same as any explicit value.

    enum class HatchStyle {
        None,
        Edge,
        Full
    };

    /// `(hatch STYLE PITCH)`: the outline's display hatching, not hatch filling.
    struct ZoneHatch {
        HatchStyle style = HatchStyle::Edge;
        double pitch = 0.0;  ///< Non-negative; zero suppresses the hatch.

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
        std::optional<double> clearance;  ///< Non-negative.
        Extra extra;

        friend bool operator==(const ZoneConnectPads&, const ZoneConnectPads&) = default;
    };

    /// `(mode ...)`; legacy `segment` is read as `Polygon`.
    enum class ZoneFillMode {
        Polygon,
        Hatch,
        Thieving
    };

    enum class ZoneSmoothing {
        Chamfer,
        Fillet
    };

    /// `(island_removal_mode 0|1|2)`
    enum class IslandRemoval {
        Always,
        Never,
        BelowArea  ///< Islands smaller than `islandAreaMin`.
    };

    /// `(hatch_border_algorithm ...)`
    enum class HatchBorderAlgorithm {
        HatchThickness,
        MinThickness
    };

    enum class ThievingPattern {
        Dots,
        Squares,
        Hatch
    };

    /// `(thieving (type T) (size X) (gap X) (width X) (stagger BOOL)
    /// (orientation DEGREES))`, every member required.
    struct ZoneThieving {
        ThievingPattern pattern = ThievingPattern::Dots;
        double size = 0.0;   ///< Positive.
        double gap = 0.0;    ///< Positive.
        double width = 0.0;  ///< Positive.
        bool stagger = false;
        Angled orientation;
        Extra extra;

        friend bool operator==(const ZoneThieving&, const ZoneThieving&) = default;
    };

    /// Zone `(fill [yes] [(mode MODE)] ...)`: how to fill it.  `(mode polygon)`
    /// is the default and is not written.  Settings that do not apply to `mode`
    /// are kept and written back as they are.  Lengths are non-negative.  The
    /// `yes` says it has been filled, so is held with the fill itself (see
    /// StoredZoneFill).
    struct ZoneFill {
        ZoneFillMode mode = ZoneFillMode::Polygon;
        std::optional<double> thermalGap;
        std::optional<double> thermalBridgeWidth;
        std::optional<ZoneSmoothing> smoothing;  ///< None when absent.
        std::optional<double> radius;            ///< Chamfer distance or fillet radius.
        std::optional<IslandRemoval> islandRemoval;
        std::optional<double> islandAreaMin;  ///< May be negative (remove every island).
        std::optional<double> hatchThickness;
        std::optional<double> hatchGap;
        std::optional<Angled> hatchOrientation;
        std::optional<std::int64_t> hatchSmoothingLevel;  ///< Non-negative; 0 is none.
        std::optional<double> hatchSmoothingValue;
        std::optional<HatchBorderAlgorithm> hatchBorderAlgorithm;
        std::optional<double> hatchMinHoleArea;  ///< A ratio, despite the name.
        std::optional<ZoneThieving> thieving;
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

    enum class PlacementSourceType {
        Sheet,           ///< `sheetname`
        ComponentClass,  ///< `component_class`
        Group            ///< `group`
    };

    /// The selector of a placement rule area: what it places.
    struct ZonePlacementSource {
        PlacementSourceType type = PlacementSourceType::Sheet;
        std::string name;

        friend bool operator==(const ZonePlacementSource&, const ZonePlacementSource&) = default;
    };

    /// `(link UUID (placement BOOL) (routing BOOL) (connected_routing BOOL)
    /// (other_items BOOL) (group_items BOOL) (locked_items BOOL) [(anchor UUID)])`:
    /// a linked placement area and which classes of object it repeats.  A
    /// missing flag reads as its default; every flag is written.
    struct ZonePlacementLink {
        Uuid uuid;
        bool placement = true;
        bool routing = true;
        bool connectedRouting = false;
        bool otherItems = true;
        bool groupItems = false;
        bool lockedItems = true;
        std::optional<Uuid> anchor;
        Extra extra;

        friend bool operator==(const ZonePlacementLink&, const ZonePlacementLink&) = default;
    };

    /// `(placement (enabled BOOL) [SELECTOR] [(link ...)])`: makes the zone a
    /// placement rule area.  A missing `enabled` reads as false.
    struct ZonePlacement {
        bool enabled = false;
        std::optional<ZonePlacementSource> source;
        std::optional<ZonePlacementLink> link;
        Extra extra;

        friend bool operator==(const ZonePlacement&, const ZonePlacement&) = default;
    };

    /// `(property (layer L) (hatch_position (xy X Y)))`: one layer's hatch
    /// phase offset, in board coordinates even in a footprint's zone.  A
    /// record for a layer that already has one is kept in the zone's `extra`.
    struct ZoneLayerProperties {
        std::string layer;
        Point2d hatchPosition;
        Extra extra;

        friend bool operator==(const ZoneLayerProperties&, const ZoneLayerProperties&) = default;
    };

    /// `(polygon (pts ...))`: the authoritative outline, as one loop.  Records
    /// in `pts` other than `xy` and `arc` are dropped when read.
    struct ZonePolygon {
        geo::BRep2d shape;
        Extra extra;

        friend bool operator==(const ZonePolygon&, const ZonePolygon&) = default;
    };

    /// `(filled_polygon [(layer L)] [(island BOOL)] (pts ...))`: one part of a
    /// zone's fill.  Filling a zone derives its fill from the board, so it is
    /// not part of the zone: see board::ZoneFills, and StoredZoneFill for what a
    /// file holds.
    /// A file holds one loop of straight lines and arcs, read as it is; in
    /// memory the shape may be any region, curves and holes included.  It is
    /// written as one record for each of its parts, holes bridged to the part
    /// they are in and curves flattened to lines within
    /// WriteOptions::maxError, as the file format expects; a shape of one
    /// loop is only flattened.  An empty layer and a false island are not
    /// written.  In a footprint it is held in the footprint's frame, as the
    /// zone's outline is, though files store it in board coordinates.
    struct FilledPolygon {
        std::string layer;
        bool island = false;
        geo::BRep2d shape;
        Extra extra;

        friend bool operator==(const FilledPolygon&, const FilledPolygon&) = default;
    };

    /// One zone's fill as a file holds it.  A board::Content or
    /// board::FootprintContent holds these beside its `items`, so that it is a
    /// value with everything its file has; a Board moves them to its zoneFills()
    /// when it is made.
    struct StoredZoneFill {
        /// The zone's index among the `items` beside this.
        std::size_t item = 0;
        /// Whether the zone's `fill` says `yes`.
        bool filled = false;
        std::vector<FilledPolygon> polygons;

        friend bool operator==(const StoredZoneFill&, const StoredZoneFill&) = default;
    };

    enum class TeardropType {
        PadVia,
        TrackEnd
    };

    /// `(teardrop (type padvia|track_end))`
    struct ZoneTeardrop {
        TeardropType type = TeardropType::PadVia;
        Extra extra;

        friend bool operator==(const ZoneTeardrop&, const ZoneTeardrop&) = default;
    };

    /// `(attr [(teardrop ...)])`: a teardrop marks the zone as a teardrop area.
    struct ZoneAttributes {
        std::optional<ZoneTeardrop> teardrop;
        Extra extra;

        friend bool operator==(const ZoneAttributes&, const ZoneAttributes&) = default;
    };

    struct ZoneItem : PositionedItem, ParentedItem {
    public:
        explicit ZoneItem(const geo::RigidTransform& transform = {})
        : PositionedItem(transform)
        {}
        
        std::optional<NetName> net;
        /// Written as `(layer L)` when there is one layer, else `(layers ...)`.
        StringList layers;
        std::string name;  ///< Not written when empty.
        std::optional<ZoneAttributes> attributes;
        std::optional<ZoneHatch> hatch;
        std::optional<std::int64_t> priority;
        std::optional<ZoneConnectPads> connectPads;
        std::optional<double> minThickness;  ///< Non-negative.
        std::optional<ZoneFill> fill;
        std::optional<ZoneKeepout> keepout;
        std::optional<ZonePlacement> placement;
        std::vector<ZoneLayerProperties> layerProperties;
        std::vector<ZonePolygon> polygons;
        /// Names are unique ignoring ASCII case; a repeated name read from a
        /// file keeps its first spelling and its last value.
        CustomProperties customProperties;

        /// Whether the zone is a copper-thieving fill, `(mode thieving)`.
        [[nodiscard]] bool isThieving() const { return fill && fill->mode == ZoneFillMode::Thieving; }

        /// The net the zone fills and connects as: none for a thieving zone,
        /// whatever `net` says, else `net`.
        [[nodiscard]] std::optional<NetName> effectiveNet() const { return isThieving() ? std::nullopt : net; }

        /// A copy in board coordinates with no parent(), its outline
        /// scaled and its lengths kept.  Its fill is the board's, not its own
        /// (see Board::zoneFills()).
        [[nodiscard]] ZoneItem toBoardSpace() const;

        friend bool operator==(const ZoneItem&, const ZoneItem&) = default;
    private:
        /// The smallest axis-aligned box containing every outline polygon (not
        /// the cached fill); the empty box at the origin for a zone with no
        /// outline points.
        [[nodiscard]] Result<geo::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

}  // namespace qicad::board
