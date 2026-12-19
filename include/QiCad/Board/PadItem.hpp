/// @file
/// Footprint pads and their drills.  The conventions of Board.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "QiCad/Board/ParentedItem.hpp"
#include "QiCad/Board/ShapeItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/PositionedItem.hpp"
#include "QiCad/Nets.hpp"
#include "QiCad/Unrecognized.hpp"

namespace qicad::board {

    /// How a pad is mounted.
    enum class PadType {
        ThroughHole,           ///< `thru_hole`: a plated hole through the board.
        Smd,                   ///< `smd`: on the surface, with solder paste.
        Connect,               ///< `connect`: on the surface, an edge connector's contact.
        NonPlatedThroughHole,  ///< `np_thru_hole`: a hole through the board that is not plated.
        /// `non_component`, from board::versions::nonComponentPads (refused by the
        /// written format).
        NonComponent
    };
    /// The shape of a pad's copper.
    enum class PadShape {
        Circle,          ///< `circle`.
        Rectangle,       ///< `rect`.
        Oval,            ///< `oval`: a rectangle with round ends.
        Trapezoid,       ///< `trapezoid`.
        RoundRectangle,  ///< `roundrect`: a rectangle whose corners are rounded or chamfered.
        Custom           ///< `custom`: an anchor and the shapes joined to it.
    };

    /// Generic pad property, `(property pad_prop_...)`.
    enum class PadProperty {
        Bga,             ///< `pad_prop_bga`: a ball grid array's pad.
        FiducialGlobal,  ///< `pad_prop_fiducial_glob`: a fiducial for the whole board.
        FiducialLocal,   ///< `pad_prop_fiducial_loc`: a fiducial for the footprint.
        Testpoint,       ///< `pad_prop_testpoint`: a test point.
        Heatsink,        ///< `pad_prop_heatsink`: a pad that takes heat away.
        Castellated,     ///< `pad_prop_castellated`: a pad cut through by the board's edge.
        Mechanical,      ///< `pad_prop_mechanical`: a pad that holds the part.
        Pressfit         ///< `pad_prop_pressfit`: a hole the pin is pressed into.
    };

    /// `(drill DIAMETER [(offset X Y)])` or `(drill oval WIDTH HEIGHT [(offset X Y)])`
    struct Drill {
        bool oval = false;               ///< Whether it is a slot with round ends, rather than round.
        std::optional<double> diameter;  ///< Round hole.
        std::optional<double> width;     ///< Oval hole.
        std::optional<double> height;    ///< Oval hole.
        std::optional<Point2d> offset;   ///< How far the pad's copper is moved from the hole.
        Extra extra;                     ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const Drill&, const Drill&) = default;
    };

    /// `(backdrill (size DIAMETER) (layers START END))`, and the same layout for
    /// `tertiary_drill`.
    struct LayerSpanDrill {
        std::optional<double> size;             ///< Its diameter.
        std::optional<std::string> startLayer;  ///< The layer it starts from.
        std::optional<std::string> endLayer;    ///< The layer it ends at.
        Extra extra;                            ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const LayerSpanDrill&, const LayerSpanDrill&) = default;
    };

    /// The profile machined into a hole's mouth.
    enum class PostMachiningKind {
        Counterbore,  ///< A wider hole with a flat floor.
        Countersink   ///< A cone.
    };

    /// `(front_post_machining KIND [(size L)] [(depth L)] [(angle DEGREES)])`, and
    /// the same layout for `back_post_machining`.  The angle is the cone's whole angle.
    struct PostMachining {
        PostMachiningKind kind = PostMachiningKind::Counterbore;  ///< Which profile it is.
        std::optional<double> size;                               ///< Its diameter at the surface.
        std::optional<double> depth;                              ///< How deep it goes.
        std::optional<Angled> angle;                              ///< The whole angle of its cone, for a countersink.
        Extra extra;                                              ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const PostMachining&, const PostMachining&) = default;
    };

    /// `(chamfer CORNER ...)`
    struct ChamferCorners {
        bool topLeft = false;      ///< Whether the top left corner is cut off.
        bool topRight = false;     ///< Whether the top right corner is cut off.
        bool bottomLeft = false;   ///< Whether the bottom left corner is cut off.
        bool bottomRight = false;  ///< Whether the bottom right corner is cut off.

        friend bool operator==(const ChamferCorners&, const ChamferCorners&) = default;
    };

    /// `(gr_vector (start X1 Y1) (end X2 Y2))` in a custom pad's `primitives`:
    /// the centre line of one thermal spoke, not copper.  A pad with any of
    /// these has its thermal relief's spokes along them instead of the
    /// standard four.  The points are in the pad's frame.
    struct PadThermalVector {
        Point2d start;  ///< Where the spoke starts.
        Point2d end;    ///< Where the spoke ends.
        Extra extra;    ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const PadThermalVector&, const PadThermalVector&) = default;
    };

    /// A primitive of a custom pad's `primitives`: a graphic, a thermal spoke's
    /// centre line, or a record kept as it is.  A primitive's `(width W)` is
    /// held as its stroke's width; a primitive is written with `(width W)`
    /// unless its stroke says more.
    using PadPrimitive = std::variant<ShapeItem, PadThermalVector, Comment, Unrecognized>;

    /// How a padstack's shapes vary from layer to layer.
    enum class PadstackMode {
        Normal,          ///< `normal`: one shape on every copper layer.
        FrontInnerBack,  ///< `front_inner_back`: front, inner and back shapes.
        Custom,          ///< `custom`: a shape per copper layer.
    };

    /// `(layer NAME MEMBER...)` in a padstack: the pad on one copper layer
    /// (`F.Cu`, `B.Cu`, an inner layer, or `Inner` for every inner layer).
    struct PadstackLayer {
        std::string name;                          ///< The copper layer, or `Inner` for every inner one.
        std::optional<PadShape> shape;             ///< `(shape SHAPE)`
        std::optional<Vector2d> size;              ///< The width and height of the copper.
        std::optional<Point2d> offset;             ///< How far the copper is moved from the hole.
        std::optional<Point2d> rectangleDelta;     ///< How much a trapezoid's sides differ, as PadItem::rectangleDelta.
        std::optional<double> roundrectRratio;     ///< The radius of its corners, as a part of its shorter side.
        std::optional<double> chamferRatio;        ///< The size of its chamfers, as a part of its shorter side.
        std::optional<ChamferCorners> chamfer;     ///< The corners that are cut off.
        std::optional<double> thermalBridgeWidth;  ///< The width of the spokes of its thermal relief.
        std::optional<Angled> thermalBridgeAngle;  ///< The angle of those spokes.
        std::optional<double> thermalGap;          ///< The gap of its thermal relief.
        std::optional<std::int64_t> zoneConnect;   ///< As for PadItem::zoneConnect.
        std::optional<double> clearance;           ///< Its own clearance.
        std::vector<PadPrimitive> primitives;      ///< The primitives of a custom shape.
        Extra extra;                               ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const PadstackLayer&, const PadstackLayer&) = default;
    };

    /// `(padstack (mode MODE) (layer ...)...)`: per-layer pad shapes.  Members
    /// with no documented layout (mask, paste and drill details) are kept in
    /// `extra`.
    struct Padstack {
        std::optional<PadstackMode> mode;   ///< How its shapes vary from layer to layer.
        std::vector<PadstackLayer> layers;  ///< What it is on each layer.
        Extra extra;                        ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const Padstack&, const Padstack&) = default;
    };

    /// `(sim_electrical_type source|sink)`, from board::versions::padSimulation
    /// (refused by the written format).
    enum class PadSimulationType {
        Source,  ///< `source`.
        Sink,    ///< `sink`.
    };

    /// The legacy members of a PadItem (PadItem::_legacy).
    struct PadLegacy {
        /// A `die_delay` read from a file before versions::dieDelayTime,
        /// where it is a length in millimetres.  There is no lossless conversion
        /// to picoseconds, so a pad holding one cannot be written.
        std::optional<double> dieDelayLength;

        friend bool operator==(const PadLegacy&, const PadLegacy&) = default;
    };

    /// `(pad NUMBER TYPE SHAPE MEMBER ...)`
    struct PadItem : public PositionedItem, ParentedItem {
    public:
        /// A pad at `rigidTransform`.
        explicit PadItem(const geo::RigidTransform& rigidTransform = {})
        : PositionedItem(rigidTransform)
        {}
        
        std::string number;                            ///< Its number, which need not be one (`A1`), and may be empty.
        PadType type = PadType::Smd;                   ///< How it is mounted.
        PadShape shape = PadShape::Rectangle;          ///< The shape of its copper.
        std::optional<Vector2d> size;                  ///< The width and height of its copper.
        std::optional<Drill> drill;                    ///< Its hole.
        StringList layers;                             ///< The layers it is on, `*.Cu` and the like included.
        std::optional<NetName> net;                    ///< Its net, if any.
        std::optional<std::string> pinFunction;        ///< The name of the symbol's pin it stands for.
        std::optional<std::string> pinType;            ///< The electrical type of that pin.
        std::optional<double> roundrectRratio;         ///< The radius of its corners, as a part of its shorter side.
        std::optional<double> chamferRatio;            ///< The size of its chamfers, as a part of its shorter side.
        std::optional<ChamferCorners> chamfer;         ///< The corners that are cut off.
        std::optional<Point2d> rectangleDelta;         ///< `(rect_delta DX DY)`
        std::optional<double> dieLength;               ///< The length of its connection inside the package.
        std::optional<double> dieDelay;                ///< Picoseconds.
        std::optional<double> clearance;               ///< Its own clearance.
        std::optional<double> solderMaskMargin;        ///< How much larger than the copper its mask opening is, on every side.
        std::optional<double> solderPasteMargin;       ///< How much larger than the copper its paste is, on every side.
        std::optional<double> solderPasteMarginRatio;  ///< As `solderPasteMargin`, but as a part of the pad's size.
        /// -1 inherited, 0 none, 1 thermal, 2 solid, 3 through-hole-only thermal.
        /// Other values are refused by strict reading and writing; -1 is not
        /// written.
        std::optional<std::int64_t> zoneConnect;
        StringList zoneLayerConnections;  ///< Copper layers its land is kept on under `remove_unused_layers`, for a zone to connect.
        /// `thermal_bridge_width`; `thermal_width` is read as its legacy spelling.
        std::optional<double> thermalBridgeWidth;
        std::optional<Angled> thermalBridgeAngle;                   ///< The angle of the spokes of its thermal relief.
        std::optional<double> thermalGap;                           ///< The gap of its thermal relief.
        std::optional<bool> removeUnusedLayers;                     ///< Whether its land is left out of layers nothing connects to it on.
        std::optional<bool> keepEndLayers;                          ///< Whether its lands on the outer layers are kept all the same.
        std::optional<LayerSpanDrill> backdrill;                    ///< The hole that drills away the unused end of its barrel.
        std::optional<LayerSpanDrill> tertiaryDrill;                ///< A further such hole.
        std::optional<PostMachining> frontPostMachining;            ///< The profile machined into its front.
        std::optional<PostMachining> backPostMachining;             ///< The profile machined into its back.
        std::optional<PadProperty> property;                        ///< What it is for.
        CustomProperties customProperties;                          ///< Its `custom_property` records.
        std::optional<PadSimulationType> simulationElectricalType;  ///< Whether current enters or leaves the board by it, in a simulation.
        std::vector<PadPrimitive> primitives;                       ///< Custom-pad primitives.
        std::optional<Padstack> padstack;                           ///< What it is on each copper layer, when that varies.

        /// Kept only for older files; the leading underscore marks it as legacy.
        PadLegacy _legacy;

        /// A copy in board coordinates with no parent(), its size,
        /// drill, offsets, primitives and padstack scaled by the rules of
        /// Board::copperShapes() (backdrills and post-machining by the mean
        /// scale, as a round drill).  What it inherits from its footprint
        /// (clearance, margins, zone connection) is not filled in.
        [[nodiscard]] PadItem toBoardSpace() const;

        friend bool operator==(const PadItem&, const PadItem&) = default;
    private:
        /// The smallest axis-aligned box containing the pad as placed: its
        /// size (widened by half of a trapezoid's rectangle delta), the size of
        /// every padstack layer, and its custom primitives, centred on the
        /// pad's position and turned by its angle.
        [[nodiscard]] Result<geo::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

}  // namespace qicad::board
