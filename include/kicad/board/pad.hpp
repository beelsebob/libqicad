// Footprint pads and their drills.  The conventions of board.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "kicad/board/graphic.hpp"
#include "kicad/board/nets.hpp"
#include "kicad/common.hpp"
#include "kicad/drawing.hpp"
#include "kicad/unrecognized.hpp"

namespace kicad::board {

    enum class PadType {
        ThruHole,
        Smd,
        Connect,
        NpThruHole
    };
    enum class PadShape {
        Circle,
        Rect,
        Oval,
        Trapezoid,
        RoundRect,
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
        std::optional<Point> offset;
        Extra extra;

        friend bool operator==(const Drill&, const Drill&) = default;
    };

    /// `(backdrill (size DIAMETER) (layers START END))`, and the same layout for
    /// `tertiary_drill`.
    struct LayerSpanDrill {
        std::optional<double> size;
        std::optional<std::string> start_layer;
        std::optional<std::string> end_layer;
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
        std::optional<double> angle;
        Extra extra;

        friend bool operator==(const PostMachining&, const PostMachining&) = default;
    };

    /// `(chamfer CORNER ...)`
    struct ChamferCorners {
        bool top_left = false;
        bool top_right = false;
        bool bottom_left = false;
        bool bottom_right = false;

        friend bool operator==(const ChamferCorners&, const ChamferCorners&) = default;
    };

    /// A primitive of a custom pad's `primitives`: a graphic, or a record kept as
    /// it is.  A primitive's `(width W)` is held as its stroke's width; a
    /// primitive is written with `(width W)` unless its stroke says more.
    using PadPrimitive = std::variant<Graphic, Comment, Unrecognized>;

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
        std::optional<Size> size;
        std::optional<Point> offset;
        std::optional<Point> rect_delta;
        std::optional<double> roundrect_rratio;
        std::optional<double> chamfer_ratio;
        std::optional<ChamferCorners> chamfer;
        std::optional<double> thermal_bridge_width;
        std::optional<double> thermal_bridge_angle;
        std::optional<double> thermal_gap;
        std::optional<std::int64_t> zone_connect;  ///< As for Pad::zone_connect.
        std::optional<double> clearance;
        std::optional<std::vector<PadPrimitive>> primitives;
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

    /// `(sim_electrical_type source|sink)`, from board::versions::pad_simulation
    /// (refused by the written format).
    enum class PadSimulationType {
        Source,
        Sink,
    };

    /// `(pad NUMBER TYPE SHAPE MEMBER ...)`
    struct Pad {
        std::string number;
        PadType type = PadType::Smd;
        PadShape shape = PadShape::Rect;
        std::optional<Placement> at;
        std::optional<Size> size;
        std::optional<Drill> drill;
        std::optional<StringList> layers;
        std::optional<NetRef> net;
        std::optional<std::string> pinfunction;
        std::optional<std::string> pintype;
        std::optional<double> roundrect_rratio;
        std::optional<double> chamfer_ratio;
        std::optional<ChamferCorners> chamfer;
        std::optional<Point> rect_delta;  ///< `(rect_delta DX DY)`
        std::optional<double> die_length;
        std::optional<double> die_delay;  ///< Picoseconds.
        /// A `die_delay` read from a file before versions::die_delay_time,
        /// where it is a length in millimetres.  There is no lossless conversion
        /// to picoseconds, so a pad holding one cannot be written.
        std::optional<double> legacy_die_delay_length;
        std::optional<double> clearance;
        std::optional<double> solder_mask_margin;
        std::optional<double> solder_paste_margin;
        std::optional<double> solder_paste_margin_ratio;
        /// -1 inherited, 0 none, 1 thermal, 2 solid, 3 through-hole-only thermal.
        /// Other values are refused by strict reading and writing; -1 is not
        /// written.
        std::optional<std::int64_t> zone_connect;
        std::optional<StringList> zone_layer_connections;
        /// `thermal_bridge_width`; `thermal_width` is read as its legacy spelling.
        std::optional<double> thermal_bridge_width;
        std::optional<double> thermal_bridge_angle;
        std::optional<double> thermal_gap;
        std::optional<bool> remove_unused_layers;
        std::optional<bool> keep_end_layers;
        std::optional<LayerSpanDrill> backdrill;
        std::optional<LayerSpanDrill> tertiary_drill;
        std::optional<PostMachining> front_post_machining;
        std::optional<PostMachining> back_post_machining;
        std::optional<bool> locked;
        std::optional<Uuid> uuid;
        std::optional<PadProperty> property;
        CustomProperties custom_properties;
        std::optional<PadSimulationType> sim_electrical_type;
        std::optional<std::vector<PadPrimitive>> primitives;  ///< Custom-pad primitives.
        std::optional<Padstack> padstack;
        Extra extra;

        friend bool operator==(const Pad&, const Pad&) = default;
    };

}  // namespace kicad::board
