// Data model of the KiCad board file (`*.kicad_pcb`).
//
// Conventions:
//  * Typed members are bound for the forms the format specification gives a
//    concrete layout for.  Everything else is kept as generic S-expression
//    nodes, so a read/write cycle does not lose data:
//      - `Board::items` and `Footprint::items` keep every child in its
//        original order; children this library does not type are kept as
//        `sexpr::Node`s in place.
//      - Other objects keep unrecognised children (and comments) in `extra`,
//        in their original relative order; they are written after the typed
//        members.
//  * Lengths are millimetres, angles degrees.  Booleans are written in the
//    normalized `(name yes)` / `(name no)` form; legacy presence-only forms
//    are accepted on read where the specification allows them.
//  * Boards are always written in the current format (pcb_versions::current).
//    Older boards are converted while they are read, so the model holds
//    current-format data: legacy arcs become start/mid/end arcs, legacy
//    footprint `at` placement becomes a `transform`, legacy code-only net
//    references are resolved to names, and legacy spellings (`page`,
//    `module`, group `id`) are renamed.  A footprint that cannot be converted
//    faithfully is kept verbatim and makes writing fail with
//    ErrorCode::ConversionRefused.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/drawing.hpp"
#include "kicad/project.hpp"
#include "kicad/sexpr.hpp"

namespace kicad {

/// Format versions that change how a board is read.
namespace pcb_versions {
/// Newest format this library reads, and the format it writes.
inline constexpr std::int64_t current = 20261018;
/// `paper` replaces `page` from this version.
inline constexpr std::int64_t paper_spelling = 20200512;
/// `footprint` replaces `module` from this version.
inline constexpr std::int64_t footprint_spelling = 20201115;
/// Up to and including this version, graphic arcs use legacy
/// centre/start/sweep geometry (converted to start/mid/end on read).
inline constexpr std::int64_t last_legacy_arcs = 20210925;
/// Before this version graphic shapes use a direct `(width W)` member,
/// converted on read to `(stroke (width W) (type solid))`.
inline constexpr std::int64_t graphic_stroke = 20211229;
/// Group `id` is the former UUID member in [from, before).
inline constexpr std::int64_t group_id_from = 20200811;
inline constexpr std::int64_t group_id_before = 20231215;
/// From this version `|` may not appear in an unquoted atom.
inline constexpr std::int64_t bar_delimits_atoms = 20240706;
/// From this version object net references are name-only; before it,
/// non-pad objects use `(net CODE)` and pads `(net CODE NAME)`.
inline constexpr std::int64_t name_net_references = 20251028;
/// From this version footprints use `transform` placement; before it, `at`.
inline constexpr std::int64_t footprint_transform = 20260616;
} // namespace pcb_versions

/// An object's net, `(net NAME)`.  Legacy code-based references are
/// resolved to names through the board's net table on read.
struct NetRef {
    std::string name;

    friend bool operator==(const NetRef&, const NetRef&) = default;
};

enum class FillType {
    Yes,          ///< Solid (also the compatibility boolean `yes`).
    No,           ///< None.
    Hatch,
    ReverseHatch,
    CrossHatch,
};

/// `(fill TYPE ...)`.  Newer fill settings are kept in `extra`.
struct Fill {
    Opt<FillType> type;
    Extra extra;

    friend bool operator==(const Fill&, const Fill&) = default;
};

// ---------------------------------------------------------------------------
// Text
// ---------------------------------------------------------------------------

/// Members shared by footprint text records and footprint properties.
struct TextAttributes {
    Opt<Placement> at;
    Opt<std::string> layer;
    Opt<Effects> effects;
    Opt<std::string> uuid;
    Opt<bool> hide;
    Opt<bool> locked;
    Opt<bool> unlocked; ///< Keep-upright control; not the inverse of `locked`.

    friend bool operator==(const TextAttributes&, const TextAttributes&) = default;
};

enum class TextRole { Reference, Value, User };

/// `(fp_text ROLE TEXT MEMBER ...)`
struct FootprintText {
    TextRole role = TextRole::User;
    std::string text;
    TextAttributes attributes;
    Extra extra;

    friend bool operator==(const FootprintText&, const FootprintText&) = default;
};

/// `(property NAME VALUE TEXT-MEMBER ...)` inside a footprint.
struct FootprintProperty {
    std::string name;
    std::string value;
    TextAttributes attributes;
    Extra extra;

    friend bool operator==(const FootprintProperty&, const FootprintProperty&) = default;
};

// ---------------------------------------------------------------------------
// Graphics (gr_* on the board, fp_* in footprints)
// ---------------------------------------------------------------------------

enum class GraphicShape { Line, Rect, Circle, Arc, Poly, Curve, Ellipse, EllipseArc };

/// A graphic primitive.  Required members by shape:
///   Line: start, end            Rect: start, end (radius optional)
///   Circle: center, end         Arc: start, mid, end
///   Poly: pts                   Curve: pts with exactly four xy points
///   Ellipse: center, major_radius, minor_radius, rotation_angle
///   EllipseArc: as Ellipse plus start_angle and end_angle
struct Graphic {
    GraphicShape shape = GraphicShape::Line;
    Opt<Point> start;
    Opt<Point> mid;
    Opt<Point> end;
    Opt<Point> center;
    Opt<double> radius;
    Opt<std::vector<PathElement>> pts;
    Opt<double> major_radius;
    Opt<double> minor_radius;
    Opt<double> rotation_angle;
    Opt<double> start_angle;
    Opt<double> end_angle;
    Opt<std::string> layer;
    Opt<Stroke> stroke;
    Opt<Fill> fill;
    Opt<NetRef> net;
    Opt<std::string> uuid;
    Opt<bool> locked;
    Extra extra;

    friend bool operator==(const Graphic&, const Graphic&) = default;
};

// ---------------------------------------------------------------------------
// Pads
// ---------------------------------------------------------------------------

enum class PadType { ThruHole, Smd, Connect, NpThruHole };
enum class PadShape { Circle, Rect, Oval, Trapezoid, RoundRect, Custom };

/// `(drill DIAMETER [(offset X Y)])` or `(drill oval WIDTH HEIGHT [(offset X Y)])`
struct Drill {
    bool oval = false;
    Opt<double> diameter; ///< Round hole.
    Opt<double> width;    ///< Oval hole.
    Opt<double> height;   ///< Oval hole.
    Opt<Point> offset;
    Extra extra;

    friend bool operator==(const Drill&, const Drill&) = default;
};

/// `(chamfer CORNER ...)`
struct ChamferCorners {
    bool top_left = false;
    bool top_right = false;
    bool bottom_left = false;
    bool bottom_right = false;

    friend bool operator==(const ChamferCorners&, const ChamferCorners&) = default;
};

/// `(pad NUMBER TYPE SHAPE MEMBER ...)`
struct Pad {
    std::string number;
    PadType type = PadType::Smd;
    PadShape shape = PadShape::Rect;
    Opt<Placement> at;
    Opt<Size> size;
    Opt<Drill> drill;
    Opt<StringList> layers;
    Opt<NetRef> net;
    Opt<std::string> pinfunction;
    Opt<std::string> pintype;
    Opt<double> roundrect_rratio;
    Opt<double> chamfer_ratio;
    Opt<ChamferCorners> chamfer;
    Opt<double> die_length;
    Opt<double> clearance;
    Opt<double> solder_mask_margin;
    Opt<double> solder_paste_margin;
    Opt<double> solder_paste_margin_ratio;
    Opt<double> thermal_width;
    Opt<double> thermal_gap;
    Opt<bool> remove_unused_layers;
    Opt<bool> keep_end_layers;
    Opt<bool> locked;
    Opt<std::string> uuid;
    Opt<sexpr::List> primitives; ///< Custom-pad primitives, kept verbatim.
    Opt<sexpr::List> padstack;   ///< Padstack details, kept verbatim.
    Extra extra;                 ///< e.g. `property`, `zone_connect`.

    friend bool operator==(const Pad&, const Pad&) = default;
};

// ---------------------------------------------------------------------------
// Zones
// ---------------------------------------------------------------------------

enum class HatchStyle { None, Edge, Full };

/// `(hatch STYLE PITCH)`
struct ZoneHatch {
    HatchStyle style = HatchStyle::Edge;
    double pitch = 0.0;

    friend bool operator==(const ZoneHatch&, const ZoneHatch&) = default;
};

enum class PadConnection { Yes, No, ThruHoleOnly };

/// `(connect_pads [MODE] [(clearance X)])`
struct ZoneConnectPads {
    Opt<PadConnection> mode;
    Opt<double> clearance;
    Extra extra;

    friend bool operator==(const ZoneConnectPads&, const ZoneConnectPads&) = default;
};

enum class ZoneFillMode { Segment, Polygon, Hatch, Thieving };

/// Zone `(fill [yes] [(mode MODE)] TUNING ...)`; tuning members are in `extra`.
struct ZoneFill {
    Opt<bool> filled;
    Opt<ZoneFillMode> mode;
    Extra extra;

    friend bool operator==(const ZoneFill&, const ZoneFill&) = default;
};

enum class KeepoutRule { Allowed, NotAllowed };

/// `(keepout (tracks RULE) (vias RULE) (copperpour RULE) (pads RULE) (footprints RULE))`
struct ZoneKeepout {
    Opt<KeepoutRule> tracks;
    Opt<KeepoutRule> vias;
    Opt<KeepoutRule> copperpour;
    Opt<KeepoutRule> pads;
    Opt<KeepoutRule> footprints;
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
    Opt<std::string> layer;
    Opt<bool> island;
    std::vector<PathElement> pts;
    Extra extra;

    friend bool operator==(const FilledPolygon&, const FilledPolygon&) = default;
};

struct Zone {
    Opt<NetRef> net;
    /// Written as `(layer L)` when there is one layer, else `(layers ...)`.
    Opt<StringList> layers;
    Opt<std::string> name;
    Opt<std::string> uuid;
    Opt<ZoneHatch> hatch;
    Opt<std::int64_t> priority;
    Opt<ZoneConnectPads> connect_pads;
    Opt<double> min_thickness;
    Opt<ZoneFill> fill;
    Opt<ZoneKeepout> keepout;
    Opt<bool> locked;
    std::vector<ZonePolygon> polygons;
    /// Cached fill results.  Clear these when changing the outline.
    std::vector<FilledPolygon> filled_polygons;
    Extra extra; ///< e.g. `fill_segments` and other cache forms.

    friend bool operator==(const Zone&, const Zone&) = default;
};

// ---------------------------------------------------------------------------
// Tracks and vias
// ---------------------------------------------------------------------------

/// `segment`: a straight track.
struct Segment {
    Point start;
    Point end;
    Opt<double> width;
    Opt<std::string> layer;
    Opt<NetRef> net;
    Opt<std::string> uuid;
    Opt<bool> locked;
    Extra extra;

    friend bool operator==(const Segment&, const Segment&) = default;
};

/// `arc`: a routed arc (start, mid, end).
struct TrackArc {
    Point start;
    Point mid;
    Point end;
    Opt<double> width;
    Opt<std::string> layer;
    Opt<NetRef> net;
    Opt<std::string> uuid;
    Opt<bool> locked;
    Extra extra;

    friend bool operator==(const TrackArc&, const TrackArc&) = default;
};

enum class ViaType {
    Through, ///< No type atom.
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
    Opt<double> size;  ///< Diameter.
    Opt<double> drill; ///< Diameter.
    Opt<ViaLayers> layers;
    Opt<NetRef> net;
    Opt<std::string> uuid;
    Opt<bool> locked;
    Opt<bool> free;
    Opt<bool> remove_unused_layers;
    Opt<bool> keep_end_layers;
    Opt<bool> start_end_only;
    Extra extra; ///< Padstack, protection and other members.

    friend bool operator==(const Via&, const Via&) = default;
};

// ---------------------------------------------------------------------------
// Footprints
// ---------------------------------------------------------------------------

/// `(transform (translate X Y) (rotate DEGREES) (scale SX SY))`.  Child
/// geometry is in the footprint's own coordinate system.
struct FootprintTransform {
    Point translate;
    double rotate = 0.0;
    Point scale{1.0, 1.0};

    friend bool operator==(const FootprintTransform&, const FootprintTransform&) = default;
};

/// A child of a footprint: typed, or kept verbatim (models, text boxes,
/// images, dimensions, descriptive forms such as `height`, comments, ...).
using FootprintItem = std::variant<FootprintProperty, FootprintText, Graphic, Pad, Zone, Group, sexpr::Node>;

/// `(footprint LIB-ID MEMBER ...)`; `module` is accepted as the legacy name.
struct Footprint {
    std::string lib_id;
    Opt<std::int64_t> version;
    Opt<std::string> generator;
    Opt<std::string> generator_version;
    Opt<std::string> layer;
    Opt<std::string> uuid;
    Opt<FootprintTransform> transform;
    Opt<bool> locked;
    Opt<bool> placed;
    Opt<std::string> descr;
    Opt<std::string> tags;
    Opt<std::string> path;
    Opt<std::string> sheetname;
    Opt<std::string> sheetfile;
    /// `(attr ...)` atoms, unknown ones included.
    Opt<StringList> attributes;
    Opt<StringList> private_layers;
    std::vector<FootprintItem> items;

    friend bool operator==(const Footprint&, const Footprint&) = default;
};

// ---------------------------------------------------------------------------
// Board
// ---------------------------------------------------------------------------

enum class LayerType { Signal, Power, Mixed, Jumper, Auxiliary, Front, Back, User };

/// `(ID NAME TYPE [hide | DISPLAY-NAME])`
struct LayerDefinition {
    std::int64_t id = 0;
    std::string name; ///< Canonical name: the stable identity.
    LayerType type = LayerType::Signal;
    bool hidden = false;
    Opt<std::string> display_name;

    friend bool operator==(const LayerDefinition&, const LayerDefinition&) = default;
};

struct GeneralSettings {
    Opt<double> thickness;
    Opt<bool> legacy_teardrops;
    Extra extra;

    friend bool operator==(const GeneralSettings&, const GeneralSettings&) = default;
};

/// Board-level `(property NAME VALUE)`.
struct BoardProperty {
    std::string name;
    std::string value;

    friend bool operator==(const BoardProperty&, const BoardProperty&) = default;
};

/// Board-level `(net CODE NAME)`.
struct NetDefinition {
    std::int64_t code = 0; ///< 0 is the unconnected net.
    std::string name;

    friend bool operator==(const NetDefinition&, const NetDefinition&) = default;
};

/// A top-level object: typed, or kept verbatim (board text, dimensions,
/// tables, images, targets, constraints, generated objects, variants, net
/// chains, embedded resources, comments, ...).
using BoardItem = std::variant<Footprint, Graphic, Segment, TrackArc, Via, Zone, Group, sexpr::Node>;

/// A `.kicad_pcb` document.
struct Board {
    /// The format version the board was read from (informational: the
    /// content is held in the current format, and writing always declares
    /// pcb_versions::current).
    std::int64_t version = pcb_versions::current;
    Opt<std::string> generator;
    Opt<std::string> generator_version;
    Opt<GeneralSettings> general;
    Opt<Paper> paper;
    Opt<TitleBlock> title_block;
    Opt<std::vector<LayerDefinition>> layers;
    Opt<sexpr::List> setup; ///< Fabrication settings and stackup, kept verbatim.
    std::vector<BoardProperty> properties;
    std::vector<NetDefinition> nets; ///< Codes must be unique.
    std::vector<BoardItem> items;
    /// Comments outside the `kicad_pcb` list.
    std::vector<sexpr::Comment> leading_comments;
    std::vector<sexpr::Comment> trailing_comments;

    /// A new, empty board at the current format version.
    [[nodiscard]] static Board make_new();

    friend bool operator==(const Board&, const Board&) = default;
};

} // namespace kicad
