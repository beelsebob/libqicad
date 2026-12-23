/// @file
/// Copper zones and rule areas.  The conventions of Board.hpp apply.
///
/// Zone settings are optional where the file may leave them out: an absent
/// setting inherits the project's `defaults.zones` value, which is not the
/// same as any explicit value.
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

    /// How a zone's outline is hatched when it is displayed.
    enum class HatchStyle {
        None,  ///< `none`: not at all.
        Edge,  ///< `edge`: along the edge.
        Full   ///< `full`: all over.
    };

    /// `(hatch STYLE PITCH)`: the outline's display hatching, not hatch filling.
    struct ZoneHatch {
        HatchStyle style = HatchStyle::Edge;  ///< How it is hatched.
        double pitch = 0.0;                   ///< Non-negative; zero suppresses the hatch.

        friend bool operator==(const ZoneHatch&, const ZoneHatch&) = default;
    };

    /// How a zone connects to the pads of its net.
    enum class PadConnection {
        ThermalReliefs,  ///< No keyword.
        Yes,             ///< `yes`: solidly.
        No,              ///< `no`: not at all.
        ThroughHoleOnly  ///< `thru_hole_only`: with thermal reliefs to plated through-hole pads, and solidly to others.
    };

    /// `(connect_pads [MODE] [(clearance X)])`
    struct ZoneConnectPads {
        PadConnection mode = PadConnection::ThermalReliefs;  ///< How it connects to the pads of its net.
        std::optional<double> clearance;                     ///< Non-negative.
        Extra extra;                                         ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const ZoneConnectPads&, const ZoneConnectPads&) = default;
    };

    /// `(mode ...)`; legacy `segment` is read as `Polygon`.
    enum class ZoneFillMode {
        Polygon,  ///< `polygon`: solid.
        Hatch,    ///< `hatch`: a grid.
        Thieving  ///< `thieving`: stamps of copper on no net, which balance plating.
    };

    /// How the corners of a fill are smoothed.
    enum class ZoneSmoothing {
        Chamfer,  ///< `chamfer`: cut off straight.
        Fillet    ///< `fillet`: rounded.
    };

    /// `(island_removal_mode 0|1|2)`
    enum class IslandRemoval {
        Always,    ///< Every island is removed.
        Never,     ///< No island is removed.
        BelowArea  ///< Islands smaller than `islandAreaMin`.
    };

    /// `(hatch_border_algorithm ...)`
    enum class HatchBorderAlgorithm {
        HatchThickness,  ///< `hatch_thickness`.
        MinThickness     ///< `min_thickness`.
    };

    /// What a thieving zone is filled with.
    enum class ThievingPattern {
        Dots,     ///< `dots`.
        Squares,  ///< `squares`.
        Hatch     ///< `hatch`: a grid.
    };

    /// `(thieving (type T) (size X) (gap X) (width X) (stagger BOOL)
    /// (orientation DEGREES))`, every member required.
    struct ZoneThieving {
        ThievingPattern pattern = ThievingPattern::Dots;  ///< What it is filled with.
        double size = 0.0;                                ///< Positive.
        double gap = 0.0;                                 ///< Positive.
        double width = 0.0;                               ///< Positive.
        bool stagger = false;                             ///< Whether every other row is moved by half its pitch.
        Angled orientation;                               ///< The angle the pattern is turned by.
        Extra extra;                                      ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const ZoneThieving&, const ZoneThieving&) = default;
    };

    /// Zone `(fill [yes] [(mode MODE)] ...)`: how to fill it.  `(mode polygon)`
    /// is the default and is not written.  Settings that do not apply to `mode`
    /// are kept and written back as they are.  Lengths are non-negative.  The
    /// `yes` says it has been filled, so is held with the fill itself (see
    /// StoredZoneFill).
    struct ZoneFill {
        ZoneFillMode mode = ZoneFillMode::Polygon;                 ///< How it is filled.
        std::optional<double> thermalGap;                          ///< The gap between a pad and the fill, with thermal reliefs.
        std::optional<double> thermalBridgeWidth;                  ///< The width of the spokes that cross that gap.
        /// How many spokes cross that gap, evenly round it, at least one; four when absent.  The
        /// format has no member for it, so a board's file holds it in `qicad_metadata.json`, a file
        /// embedded in the board (see ZonePolygon); a zone with no UUID, or in a footprint, is not
        /// written with it.
        std::optional<std::int64_t> thermalSpokeCount;
        std::optional<ZoneSmoothing> smoothing;                    ///< None when absent.
        std::optional<double> radius;                              ///< Chamfer distance or fillet radius.
        std::optional<IslandRemoval> islandRemoval;                ///< Which parts of the fill that touch nothing of the net are removed.
        std::optional<double> islandAreaMin;                       ///< May be negative (remove every island).
        std::optional<double> hatchThickness;                      ///< The width of the hatch's lines.
        std::optional<double> hatchGap;                            ///< The gap between the hatch's lines.
        /// The gaps that follow `hatchGap`, the lines being that far apart in turn, both ways,
        /// and then over again; none when every gap is `hatchGap`.  Held as
        /// `thermalSpokeCount` is.
        std::vector<double> furtherHatchGaps;
        std::optional<Angled> hatchOrientation;                    ///< The angle the hatch is turned by.
        std::optional<std::int64_t> hatchSmoothingLevel;           ///< Non-negative; 0 is none.
        std::optional<double> hatchSmoothingValue;                 ///< How much the hatch's corners are smoothed, a ratio.
        std::optional<HatchBorderAlgorithm> hatchBorderAlgorithm;  ///< What the width of the hatch's border is taken from.
        std::optional<double> hatchMinHoleArea;                    ///< A ratio, despite the name.
        std::optional<ZoneThieving> thieving;                      ///< The pattern of a thieving zone.
        Extra extra;                                               ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const ZoneFill&, const ZoneFill&) = default;
    };

    /// Whether a kind of item may be in a keepout area.
    enum class KeepoutRule {
        Allowed,    ///< `allowed`.
        NotAllowed  ///< `not_allowed`.
    };

    /// `(keepout (tracks RULE) (vias RULE) (copperpour RULE) (pads RULE) (footprints RULE))`
    struct ZoneKeepout {
        KeepoutRule tracks = KeepoutRule::NotAllowed;      ///< Whether tracks may be in it.
        KeepoutRule vias = KeepoutRule::NotAllowed;        ///< Whether vias may be in it.
        KeepoutRule copperpour = KeepoutRule::NotAllowed;  ///< Whether zones may fill it.
        KeepoutRule pads = KeepoutRule::Allowed;           ///< Whether pads may be in it.
        KeepoutRule footprints = KeepoutRule::Allowed;     ///< Whether footprints may be in it.
        Extra extra;                                       ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const ZoneKeepout&, const ZoneKeepout&) = default;
    };

    /// What a placement rule area chooses footprints by.
    enum class PlacementSourceType {
        Sheet,           ///< `sheetname`
        ComponentClass,  ///< `component_class`
        Group            ///< `group`
    };

    /// The selector of a placement rule area: what it places.
    struct ZonePlacementSource {
        PlacementSourceType type = PlacementSourceType::Sheet;  ///< What it chooses them by.
        std::string name;                                       ///< The name of the sheet, component class or group.

        friend bool operator==(const ZonePlacementSource&, const ZonePlacementSource&) = default;
    };

    /// `(link UUID (placement BOOL) (routing BOOL) (connected_routing BOOL)
    /// (other_items BOOL) (group_items BOOL) (locked_items BOOL) [(anchor UUID)])`:
    /// a linked placement area and which classes of object it repeats.  A
    /// missing flag reads as its default; every flag is written.
    struct ZonePlacementLink {
        Uuid uuid;                      ///< The UUID of the area it is linked to.
        bool placement = true;          ///< Whether the placement of footprints is repeated.
        bool routing = true;            ///< Whether routing is repeated.
        bool connectedRouting = false;  ///< Whether connected routing is repeated.
        bool otherItems = true;         ///< Whether other items are repeated.
        bool groupItems = false;        ///< Whether the items of groups are repeated.
        bool lockedItems = true;        ///< Whether locked items are repeated.
        std::optional<Uuid> anchor;     ///< The UUID of its anchor, if it has one.
        Extra extra;                    ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const ZonePlacementLink&, const ZonePlacementLink&) = default;
    };

    /// `(placement (enabled BOOL) [SELECTOR] [(link ...)])`: makes the zone a
    /// placement rule area.  A missing `enabled` reads as false.
    struct ZonePlacement {
        bool enabled = false;                       ///< Whether it is in force.
        std::optional<ZonePlacementSource> source;  ///< What it places.
        std::optional<ZonePlacementLink> link;      ///< The area it repeats.
        Extra extra;                                ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const ZonePlacement&, const ZonePlacement&) = default;
    };

    /// `(property (layer L) (hatch_position (xy X Y)))`: one layer's hatch
    /// phase offset, in board coordinates even in a footprint's zone.  A
    /// record for a layer that already has one is kept in the zone's `extra`.
    struct ZoneLayerProperties {
        std::string layer;      ///< The copper layer.
        Point2d hatchPosition;  ///< The point of the board a hatch's lines are counted from.
        Extra extra;            ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const ZoneLayerProperties&, const ZoneLayerProperties&) = default;
    };

    /// `(polygon (pts ...))`: the authoritative outline, as one loop.  Records
    /// in `pts` other than `xy` and `arc` are dropped when read.
    /// In memory it may have curves of any kind.  A file holds only lines and arcs, so
    /// others are written as lines within WriteOptions::maxError of them.  Béziers of a
    /// board's own zone that has a UUID are kept too, in a file embedded in the board,
    /// `qicad_metadata.json`, and are read back in place of their lines, unless the vertices are no
    /// longer where the curve puts them.  The file is not among Board::embeddedFiles() unless it holds
    /// something else.
    struct ZonePolygon {
        geo::BRep2d shape;  ///< The outline.
        Extra extra;        ///< What else it holds: comments, and members this library does not type.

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
        std::string layer;    ///< The copper layer it is on.
        bool island = false;  ///< Whether it touches nothing of its net.
        geo::BRep2d shape;    ///< The copper's shape.
        Extra extra;          ///< What else it holds: comments, and members this library does not type.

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
        std::vector<FilledPolygon> polygons;  ///< The parts of the fill.

        friend bool operator==(const StoredZoneFill&, const StoredZoneFill&) = default;
    };

    /// What a teardrop widens.
    enum class TeardropType {
        PadVia,   ///< At a pad or a via.
        TrackEnd  ///< At the end of a track, where it meets another.
    };

    /// `(teardrop (type padvia|track_end))`
    struct ZoneTeardrop {
        TeardropType type = TeardropType::PadVia;  ///< What it widens.
        Extra extra;                               ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const ZoneTeardrop&, const ZoneTeardrop&) = default;
    };

    /// `(attr [(teardrop ...)])`: a teardrop marks the zone as a teardrop area.
    struct ZoneAttributes {
        std::optional<ZoneTeardrop> teardrop;  ///< Set when the zone is a teardrop.
        Extra extra;                           ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const ZoneAttributes&, const ZoneAttributes&) = default;
    };

    /// `(zone ...)`: an area filled with copper, or kept free of it.
    struct ZoneItem : PositionedItem, ParentedItem {
    public:
        /// A zone with no outline, placed by `transform`.
        explicit ZoneItem(const geo::RigidTransform& transform = {})
        : PositionedItem(transform)
        {}
        
        std::optional<NetName> net;  ///< Its net, if any.
        /// Written as `(layer L)` when there is one layer, else `(layers ...)`.
        StringList layers;
        std::string name;                                  ///< Not written when empty.
        std::optional<ZoneAttributes> attributes;          ///< What it is, if not an ordinary zone.
        std::optional<ZoneHatch> hatch;                    ///< How its outline is displayed.
        std::optional<std::int64_t> priority;              ///< Which zone is filled first where two overlap: the higher.
        std::optional<ZoneConnectPads> connectPads;        ///< How it connects to pads, and how far it keeps from other nets.
        std::optional<double> minThickness;                ///< Non-negative.
        std::optional<ZoneFill> fill;                      ///< How it is filled.
        std::optional<ZoneKeepout> keepout;                ///< What it keeps out, if it is a rule area.
        std::optional<ZonePlacement> placement;            ///< What it places, if it is a placement rule area.
        std::vector<ZoneLayerProperties> layerProperties;  ///< Its own hatch phase on each layer that has one.
        std::vector<ZonePolygon> polygons;                 ///< Its outlines.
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
