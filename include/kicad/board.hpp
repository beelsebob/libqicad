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
//    version-independent data: legacy arcs become start/mid/end arcs, legacy
//    code-only net references are resolved to names, legacy spellings
//    (`page`, `module`, group `id`) are renamed, and footprint children are
//    held in the footprint's own frame, with `at` placement read as a
//    `transform`.  The writer emits the current format's `at` placement and
//    maps children back to its frame; a footprint that cannot be mapped (a
//    non-unit scale, or contents whose legacy frame is unspecified) makes
//    writing fail with ErrorCode::ConversionRefused.  Legacy children that
//    cannot be read into the footprint's frame are kept as read, under the
//    placement recorded in Footprint::unresolved_frame.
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
        /// The format this library writes.
        inline constexpr std::int64_t current = 20260206;
        /// Newest format this library reads.  Forms of the later milestones are
        /// typed or kept verbatim; those it can identify are refused when writing
        /// (see the milestones below).
        inline constexpr std::int64_t newest_readable = 20261018;
        /// The version of a board without a `version` member (a legacy fallback).
        inline constexpr std::int64_t unversioned_board = 20201115;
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
        /// Groups begin at this version, with `id` as the former UUID member in
        /// [from, before).
        inline constexpr std::int64_t group_id_from = 20200811;
        inline constexpr std::int64_t group_id_before = 20231215;
        /// From this version `|` may not appear in an unquoted atom.
        inline constexpr std::int64_t bar_delimits_atoms = 20240706;
        /// From this version object net references are name-only; before it,
        /// non-pad objects use `(net CODE)` and pads `(net CODE NAME)`.
        inline constexpr std::int64_t name_net_references = 20251028;
        /// From this version pad `die_delay` is in picoseconds; before it, a length
        /// in millimetres.
        inline constexpr std::int64_t die_delay_time = 20250927;
        /// From this version footprints use `transform` placement; before it, `at`.
        inline constexpr std::int64_t footprint_transform = 20260616;
        // Milestones after the written format.  Their forms cannot be written in it
        // and are refused, except bold stroke-font thickness, which is converted.
        inline constexpr std::int64_t extruded_bodies = 20260410;    ///< `(model (type extruded) ...)`
        inline constexpr std::int64_t ellipses = 20260508;           ///< `*_ellipse`, `*_ellipse_arc`
        inline constexpr std::int64_t dielectric_models = 20260511;  ///< stackup `dielectric_model`, `spec_frequency`
        inline constexpr std::int64_t net_chains = 20260512;         ///< `net_chains`
        inline constexpr std::int64_t copper_thieving = 20260513;    ///< zone fill `(mode thieving)`; read only from here
        inline constexpr std::int64_t pad_simulation = 20260521;     ///< pad `sim_electrical_type`
        inline constexpr std::int64_t cell_knockout = 20260603;      ///< `table_cell` `knockout`
        inline constexpr std::int64_t image_scale = 20260623;        ///< image scale interpretation
        inline constexpr std::int64_t constraints = 20260624;        ///< `constraint`
        inline constexpr std::int64_t grid_items = 20260728;         ///< `grid_item`
        inline constexpr std::int64_t via_stitching = 20260816;      ///< `generated` of type `via_stitch`
        inline constexpr std::int64_t line_endings = 20260818;       ///< graphic `start_shape`, `end_shape`
        /// From this version a bold stroke font's `thickness` is its base width (the
        /// rendered width is 1.6 times it); before it, the rendered width.
        inline constexpr std::int64_t font_base_thickness = 20260826;
        inline constexpr std::int64_t exclude_from_sim = 20260828;   ///< `attr exclude_from_sim`, variant override
        inline constexpr std::int64_t via_stacks = 20260830;         ///< `generated` of type `via_stack`
        inline constexpr std::int64_t custom_properties = 20260831;  ///< `custom_property`
        inline constexpr std::int64_t drill_charts = 20260901;       ///< `drill_chart`, `drill_map`
        inline constexpr std::int64_t footprint_height = 20261017;   ///< footprint `height`
        inline constexpr std::int64_t placement_links = 20261018;    ///< rule-area zone `link`
    }  // namespace pcb_versions

    /// An object's net, `(net NAME)`.  Legacy code-based references are
    /// resolved to names through the board's net table on read.
    struct NetRef {
        std::string name;
        /// A legacy code-only reference `(net CODE)` in a footprint file, which
        /// has no net table to resolve it (`name` is then empty).  It has no
        /// current representation: a library write omits it with the other net
        /// assignments, and any other write refuses it.
        std::optional<std::int64_t> code = std::nullopt;

        friend bool operator==(const NetRef&, const NetRef&) = default;
    };

    enum class FillType {
        Yes,  ///< Solid (also the compatibility boolean `yes`).
        No,   ///< None.
        Hatch,
        ReverseHatch,
        CrossHatch,
    };

    /// `(fill TYPE ...)`.  Newer fill settings are kept in `extra`.
    struct Fill {
        std::optional<FillType> type;
        Extra extra;

        friend bool operator==(const Fill&, const Fill&) = default;
    };

    // ---------------------------------------------------------------------------
    // Text
    // ---------------------------------------------------------------------------

    /// Members shared by footprint text records and footprint properties.
    struct TextAttributes {
        std::optional<Placement> at;
        std::optional<std::string> layer;
        std::optional<Effects> effects;
        std::optional<Uuid> uuid;
        std::optional<bool> hide;
        std::optional<bool> locked;
        std::optional<bool> unlocked;  ///< Keep-upright control; not the inverse of `locked`.

        friend bool operator==(const TextAttributes&, const TextAttributes&) = default;
    };

    enum class TextRole {
        Reference,
        Value,
        User
    };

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

    enum class GraphicShape {
        Line,
        Rect,
        Circle,
        Arc,
        Poly,
        Curve,
        Ellipse,
        EllipseArc
    };

    /// A graphic primitive.  Required members by shape:
    ///   Line: start, end            Rect: start, end (radius optional)
    ///   Circle: center, end         Arc: start, mid, end
    ///   Poly: pts                   Curve: pts with exactly four xy points
    ///   Ellipse: center, major_radius, minor_radius, rotation_angle
    ///   EllipseArc: as Ellipse plus start_angle and end_angle
    struct Graphic {
        GraphicShape shape = GraphicShape::Line;
        std::optional<Point> start;
        std::optional<Point> mid;
        std::optional<Point> end;
        std::optional<Point> center;
        std::optional<double> radius;
        std::optional<std::vector<PathElement>> pts;
        std::optional<double> major_radius;
        std::optional<double> minor_radius;
        std::optional<double> rotation_angle;
        std::optional<double> start_angle;
        std::optional<double> end_angle;
        std::optional<std::string> layer;
        std::optional<Stroke> stroke;
        std::optional<Fill> fill;
        std::optional<NetRef> net;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        Extra extra;

        friend bool operator==(const Graphic&, const Graphic&) = default;
    };

    // ---------------------------------------------------------------------------
    // Pads
    // ---------------------------------------------------------------------------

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
        /// A `die_delay` read from a file before pcb_versions::die_delay_time,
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
        std::optional<sexpr::List> primitives;  ///< Custom-pad primitives, kept verbatim.
        std::optional<sexpr::List> padstack;    ///< Padstack details, kept verbatim.
        Extra extra;

        friend bool operator==(const Pad&, const Pad&) = default;
    };

    // ---------------------------------------------------------------------------
    // Zones
    // ---------------------------------------------------------------------------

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

    // ---------------------------------------------------------------------------
    // Tracks and vias
    // ---------------------------------------------------------------------------

    /// `segment`: a straight track.
    struct Segment {
        Point start;
        Point end;
        std::optional<double> width;
        std::optional<std::string> layer;
        std::optional<NetRef> net;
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
        std::optional<NetRef> net;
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
        std::optional<NetRef> net;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        std::optional<bool> free;
        std::optional<bool> remove_unused_layers;
        std::optional<bool> keep_end_layers;
        std::optional<bool> start_end_only;
        Extra extra;  ///< Padstack, protection and other members.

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

    /// `(xyz X Y Z)`: a model-space vector.
    struct Vector3 {
        double x = 0.0;
        double y = 0.0;
        double z = 0.0;

        friend bool operator==(const Vector3&, const Vector3&) = default;
    };

    /// An external 3D model, `(model PATH [(hide BOOL)] [(opacity NUMBER)]
    /// [(offset (xyz X Y Z))] [(scale (xyz X Y Z))] [(rotate (xyz X Y Z))])`.
    /// A legacy `(at (xyz ...))` offset in inches is read into `offset` in mm.
    struct Model3D {
        std::string path;
        std::optional<bool> hide;
        std::optional<double> opacity;
        std::optional<Vector3> offset;
        std::optional<Vector3> scale;
        std::optional<Vector3> rotate;
        Extra extra;

        friend bool operator==(const Model3D&, const Model3D&) = default;
    };

    /// `(field (name STRING) (value STRING))` inside a footprint variant.
    struct VariantField {
        std::string name;
        std::string value;
        Extra extra;

        friend bool operator==(const VariantField&, const VariantField&) = default;
    };

    /// `(variant (name STRING) [(dnp BOOL)] [(exclude_from_bom BOOL)]
    /// [(exclude_from_pos_files BOOL)] (field ...) ...)`
    struct FootprintVariant {
        std::string name;
        std::optional<bool> dnp;
        std::optional<bool> exclude_from_bom;
        std::optional<bool> exclude_from_pos_files;
        std::vector<VariantField> fields;
        Extra extra;

        friend bool operator==(const FootprintVariant&, const FootprintVariant&) = default;
    };

    /// `(unit (name STRING) (pins PAD-NUMBER ...))`: gate-swap metadata.
    struct FootprintUnit {
        std::string name;
        StringList pins;
        Extra extra;

        friend bool operator==(const FootprintUnit&, const FootprintUnit&) = default;
    };

    /// A reference point, `(point (at X Y) [(size L)] [(layer L)] [(uuid U)]
    /// [(custom_property ...)] ...)`, on a board or in a footprint.
    struct ReferencePoint {
        Point at;
        std::optional<double> size;
        std::optional<std::string> layer;
        std::optional<Uuid> uuid;
        CustomProperties custom_properties;
        Extra extra;

        friend bool operator==(const ReferencePoint&, const ReferencePoint&) = default;
    };

    /// A child of a footprint: typed, or kept verbatim (text boxes, tables,
    /// images, barcodes, dimensions, typed 3D bodies, embedded files, comments,
    /// ...).
    using FootprintItem = std::variant<FootprintProperty, FootprintText, Graphic, Pad, Zone, Group, Model3D, FootprintVariant, ReferencePoint, sexpr::Node>;

    /// `(footprint LIB-ID MEMBER ...)`; `module` is accepted as the legacy name.
    struct Footprint {
        std::string lib_id;
        std::optional<std::int64_t> version;
        std::optional<std::string> generator;
        std::optional<std::string> generator_version;
        std::optional<std::string> layer;
        std::optional<Uuid> uuid;
        std::optional<FootprintTransform> transform;
        std::optional<bool> locked;
        std::optional<bool> placed;
        std::optional<std::string> descr;
        std::optional<std::string> tags;
        std::optional<std::string> path;
        std::optional<std::string> sheetname;
        std::optional<std::string> sheetfile;
        /// `(attr ...)` atoms, unknown ones included.  The legacy `virtual` is
        /// read as `exclude_from_pos_files` and `exclude_from_bom`.
        std::optional<StringList> attributes;
        std::optional<StringList> private_layers;
        std::optional<double> height;
        std::optional<StringList> net_tie_pad_groups;
        std::optional<bool> duplicate_pad_numbers_are_jumpers;
        /// `(jumper_pad_groups (PAD-NUMBER ...) ...)`
        std::optional<std::vector<StringList>> jumper_pad_groups;
        std::optional<double> solder_mask_margin;
        std::optional<double> solder_paste_margin;
        std::optional<double> solder_paste_margin_ratio;
        std::optional<double> clearance;
        std::optional<std::int64_t> zone_connect;  ///< As for Pad::zone_connect.
        /// `(component_classes (class NAME) ...)`
        std::optional<StringList> component_classes;
        std::optional<bool> embedded_fonts;
        /// `(stackup (layer NAME) ...)`: the inner-layer treatment.
        std::optional<StringList> stackup;
        /// `(units (unit ...) ...)`
        std::optional<std::vector<FootprintUnit>> units;
        CustomProperties custom_properties;
        std::vector<FootprintItem> items;
        /// Set when the footprint was read in the legacy `at` frame with children
        /// that cannot be mapped into its own frame (text boxes, whose legacy frame
        /// is not specified, and zones with an outline record other than `xy` or
        /// `arc`): those are kept as read, expressed under this placement.  The footprint can then only be
        /// written with this same placement (as `at`), not moved, nor written
        /// into a library without it unless it is the identity.
        std::optional<FootprintTransform> unresolved_frame;

        friend bool operator==(const Footprint&, const Footprint&) = default;
    };

    /// Format versions of footprint-library files (`*.kicad_mod`).  Footprints
    /// and boards share one version sequence and its version-gated rules.
    namespace fp_versions {
        /// The format this library writes.
        inline constexpr std::int64_t current = pcb_versions::current;
        /// Newest format this library reads.
        inline constexpr std::int64_t newest_readable = pcb_versions::newest_readable;
        /// The effective version of a footprint file without a `version` member:
        /// the unversioned legacy baseline, before every date gate.  (Footprint
        /// files carry their own version from 20201116.)
        inline constexpr std::int64_t unversioned = 0;
    }  // namespace fp_versions

    /// A footprint-library item file (`*.kicad_mod`): one `footprint` record.
    ///
    /// `footprint.version` holds the version the file declared, if any
    /// (informational: the content is held version-independently, and writing
    /// always declares fp_versions::current).  In a board, a footprint's own
    /// version is kept as read but not written: the board version governs it.  Members that belong to a placed
    /// footprint or a particular copy (`transform`, `placed`, `path`,
    /// `sheetname`, `sheetfile`, UUIDs, a `library:` prefix on the name, and
    /// `net`, `pinfunction` and `pintype` assignments) are read and kept, but
    /// are not written unless WriteOptions::keep_board_instance_data is set.
    struct FootprintFile {
        Footprint footprint;
        /// Comments outside the `footprint` list.
        std::vector<sexpr::Comment> leading_comments;
        std::vector<sexpr::Comment> trailing_comments;

        /// A new, empty footprint named `name` at the current format version.
        [[nodiscard]] static FootprintFile make_new(std::string name);

        friend bool operator==(const FootprintFile&, const FootprintFile&) = default;
    };

    // ---------------------------------------------------------------------------
    // Board
    // ---------------------------------------------------------------------------

    enum class LayerType {
        Signal,
        Power,
        Mixed,
        Jumper,
        Auxiliary,
        Front,
        Back,
        User
    };

    /// `(ID NAME TYPE [hide | DISPLAY-NAME])`
    struct LayerDefinition {
        std::int64_t id = 0;
        std::string name;  ///< Canonical name: the stable identity.
        LayerType type = LayerType::Signal;
        bool hidden = false;
        std::optional<std::string> display_name;

        friend bool operator==(const LayerDefinition&, const LayerDefinition&) = default;
    };

    struct GeneralSettings {
        std::optional<double> thickness;
        std::optional<bool> legacy_teardrops;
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
        std::int64_t code = 0;  ///< 0 is the unconnected net.
        std::string name;

        friend bool operator==(const NetDefinition&, const NetDefinition&) = default;
    };

    /// A top-level object: typed, or kept verbatim (board text, dimensions,
    /// tables, images, targets, constraints, generated objects, variants, net
    /// chains, embedded resources, comments, ...).
    using BoardItem = std::variant<Footprint, Graphic, Segment, TrackArc, Via, Zone, Group, ReferencePoint, sexpr::Node>;

    /// A `.kicad_pcb` document.
    struct Board {
        /// The format version the board was read from (informational: the
        /// content is held version-independently, and writing always declares
        /// pcb_versions::current).
        std::int64_t version = pcb_versions::current;
        std::optional<std::string> generator;
        std::optional<std::string> generator_version;
        std::optional<GeneralSettings> general;
        std::optional<Paper> paper;
        std::optional<TitleBlock> title_block;
        std::optional<std::vector<LayerDefinition>> layers;
        std::optional<sexpr::List> setup;  ///< Fabrication settings and stackup, kept verbatim.
        std::vector<BoardProperty> properties;
        std::vector<NetDefinition> nets;  ///< Codes must be unique.
        std::vector<BoardItem> items;
        /// Comments outside the `kicad_pcb` list.
        std::vector<sexpr::Comment> leading_comments;
        std::vector<sexpr::Comment> trailing_comments;

        /// A new, empty board at the current format version.
        [[nodiscard]] static Board make_new();

        friend bool operator==(const Board&, const Board&) = default;
    };

}  // namespace kicad
