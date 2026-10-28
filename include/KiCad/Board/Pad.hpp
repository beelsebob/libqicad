// Footprint pads and their drills.  The conventions of Board.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "KiCad/Board/GraphicItem.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/Item.hpp"
#include "KiCad/Nets.hpp"
#include "KiCad/Unrecognized.hpp"

namespace kicad::board {

    enum class PadType {
        ThroughHole,
        Smd,
        Connect,
        NonPlatedThroughHole
    };
    enum class PadShape {
        Circle,
        Rectangle,
        Oval,
        Trapezoid,
        RoundRectangle,
        Custom
    };

    /// Generic pad property, `(property pad_prop_...)`.
    enum class PadProperty {
        Bga,
        FiducialGlobal,
        FiducialLocal,
        Testpoint,
        Heatsink,
        Castellated,
        Mechanical,
        Pressfit
    };

    /// `(drill DIAMETER [(offset X Y)])` or `(drill oval WIDTH HEIGHT [(offset X Y)])`
    struct Drill {
        bool oval = false;
        std::optional<double> diameter;  ///< Round hole.
        std::optional<double> width;     ///< Oval hole.
        std::optional<double> height;    ///< Oval hole.
        std::optional<Point2d> offset;
        Extra extra;

        friend bool operator==(const Drill&, const Drill&) = default;
    };

    /// `(backdrill (size DIAMETER) (layers START END))`, and the same layout for
    /// `tertiary_drill`.
    struct LayerSpanDrill {
        std::optional<double> size;
        std::optional<std::string> startLayer;
        std::optional<std::string> endLayer;
        Extra extra;

        friend bool operator==(const LayerSpanDrill&, const LayerSpanDrill&) = default;
    };

    enum class PostMachiningKind {
        Counterbore,
        Countersink
    };

    /// `(front_post_machining KIND [(size L)] [(depth L)] [(angle A)])`, and the
    /// same layout for `back_post_machining`.
    struct PostMachining {
        PostMachiningKind kind = PostMachiningKind::Counterbore;
        std::optional<double> size;
        std::optional<double> depth;
        std::optional<Angled> angle;
        Extra extra;

        friend bool operator==(const PostMachining&, const PostMachining&) = default;
    };

    /// `(chamfer CORNER ...)`
    struct ChamferCorners {
        bool topLeft = false;
        bool topRight = false;
        bool bottomLeft = false;
        bool bottomRight = false;

        friend bool operator==(const ChamferCorners&, const ChamferCorners&) = default;
    };

    /// A primitive of a custom pad's `primitives`: a graphic, or a record kept as
    /// it is.  A primitive's `(width W)` is held as its stroke's width; a
    /// primitive is written with `(width W)` unless its stroke says more.
    using PadPrimitive = std::variant<GraphicItem, Comment, Unrecognized>;

    /// `(clearance outline|convexhull)` in a custom pad's `options`.
    enum class PadClearanceType {
        Outline,     ///< `outline`
        ConvexHull,  ///< `convexhull`
    };

    /// `(anchor rect|circle)` in a custom pad's `options`: the simple copper
    /// shape at the pad centre to which the primitives are added.
    enum class PadAnchor {
        Rectangle,  ///< `rect`: the full width and height.
        Circle,     ///< `circle`: the width as its diameter.
    };

    /// `(options (clearance ...) (anchor ...))` of a custom pad.
    struct PadOptions {
        std::optional<PadClearanceType> clearance;
        std::optional<PadAnchor> anchor;  ///< Rectangle when missing.
        Extra extra;

        friend bool operator==(const PadOptions&, const PadOptions&) = default;
    };

    enum class PadstackMode {
        Normal,          ///< `normal`: one shape on every copper layer.
        FrontInnerBack,  ///< `front_inner_back`: front, inner and back shapes.
        Custom,          ///< `custom`: a shape per copper layer.
    };

    /// `(layer NAME MEMBER...)` in a padstack: the pad on one copper layer
    /// (`F.Cu`, `B.Cu`, an inner layer, or `Inner` for every inner layer).
    struct PadstackLayer {
        std::string name;
        std::optional<PadShape> shape;  ///< `(shape SHAPE)`
        std::optional<Vector2d> size;
        std::optional<Point2d> offset;
        std::optional<Point2d> rectangleDelta;
        std::optional<double> roundrectRratio;
        std::optional<double> chamferRatio;
        std::optional<ChamferCorners> chamfer;
        std::optional<double> thermalBridgeWidth;
        std::optional<Angled> thermalBridgeAngle;
        std::optional<double> thermalGap;
        std::optional<std::int64_t> zoneConnect;  ///< As for Pad::zoneConnect.
        std::optional<double> clearance;
        std::optional<PadOptions> options;
        std::vector<PadPrimitive> primitives;
        Extra extra;

        friend bool operator==(const PadstackLayer&, const PadstackLayer&) = default;
    };

    /// `(padstack (mode MODE) (layer ...)...)`: per-layer pad shapes.  Members
    /// with no documented layout (mask, paste and drill details) are kept in
    /// `extra`.
    struct Padstack {
        std::optional<PadstackMode> mode;
        std::vector<PadstackLayer> layers;
        Extra extra;

        friend bool operator==(const Padstack&, const Padstack&) = default;
    };

    /// `(sim_electrical_type source|sink)`, from board::versions::padSimulation
    /// (refused by the written format).
    enum class PadSimulationType {
        Source,
        Sink,
    };

    /// The legacy members of a Pad (Pad::_legacy).
    struct PadLegacy {
        /// A `die_delay` read from a file before versions::dieDelayTime,
        /// where it is a length in millimetres.  There is no lossless conversion
        /// to picoseconds, so a pad holding one cannot be written.
        std::optional<double> dieDelayLength;

        friend bool operator==(const PadLegacy&, const PadLegacy&) = default;
    };

    /// `(pad NUMBER TYPE SHAPE MEMBER ...)`
    struct Pad : kicad::Item {
        std::string number;
        PadType type = PadType::Smd;
        PadShape shape = PadShape::Rectangle;
        std::optional<geometry::RigidTransform> at;
        std::optional<Vector2d> size;
        std::optional<Drill> drill;
        StringList layers;
        std::optional<NetName> net;
        std::optional<std::string> pinfunction;
        std::optional<std::string> pintype;
        std::optional<double> roundrectRratio;
        std::optional<double> chamferRatio;
        std::optional<ChamferCorners> chamfer;
        std::optional<Point2d> rectangleDelta;  ///< `(rect_delta DX DY)`
        std::optional<double> dieLength;
        std::optional<double> dieDelay;  ///< Picoseconds.
        std::optional<double> clearance;
        std::optional<double> solderMaskMargin;
        std::optional<double> solderPasteMargin;
        std::optional<double> solderPasteMarginRatio;
        /// -1 inherited, 0 none, 1 thermal, 2 solid, 3 through-hole-only thermal.
        /// Other values are refused by strict reading and writing; -1 is not
        /// written.
        std::optional<std::int64_t> zoneConnect;
        StringList zoneLayerConnections;
        /// `thermal_bridge_width`; `thermal_width` is read as its legacy spelling.
        std::optional<double> thermalBridgeWidth;
        std::optional<Angled> thermalBridgeAngle;
        std::optional<double> thermalGap;
        std::optional<bool> removeUnusedLayers;
        std::optional<bool> keepEndLayers;
        std::optional<LayerSpanDrill> backdrill;
        std::optional<LayerSpanDrill> tertiaryDrill;
        std::optional<PostMachining> frontPostMachining;
        std::optional<PostMachining> backPostMachining;
        std::optional<bool> locked;
        std::optional<Uuid> uuid;
        std::optional<PadProperty> property;
        CustomProperties customProperties;
        std::optional<PadSimulationType> simulationElectricalType;
        std::optional<PadOptions> options;     ///< Custom-pad options.
        std::vector<PadPrimitive> primitives;  ///< Custom-pad primitives.
        std::optional<Padstack> padstack;
        Extra extra;

        /// Kept only for older files; the leading underscore marks it as legacy.
        PadLegacy _legacy;

        /// The smallest axis-aligned box containing the pad as placed: its
        /// size (widened by half of a trapezoid's rectangle delta), the size of
        /// every padstack layer, and its custom primitives, centred on the
        /// pad's position and turned by its angle.
        [[nodiscard]] Result<geometry::Box2d> boundingBox(const Environment& environment) const override;
        [[nodiscard]] bool hitTest(const Environment& environment, const Point2d& point) const override;

        friend bool operator==(const Pad&, const Pad&) = default;
    };

}  // namespace kicad::board
