// Data model of the KiCad schematic file (`*.kicad_sch`).
//
// The conventions of board.hpp apply: forms with a specified layout are
// typed, and everything else is kept as `sexpr::Node`s in place, so a
// read/write cycle loses nothing.  `Schematic::items`, `LibSymbol::items` and
// `LibSymbolBody::items` keep their children in document order; other typed
// objects keep unrecognised members in `extra`.
//
// Schematics are always written in the current format (sch_versions::current)
// and older files are converted while they are read.  A conversion that cannot
// be carried out would be recorded in `Schematic::upgrade_blockers`, making
// writing fail with ErrorCode::ConversionRefused; every conversion the
// specification currently requires is implemented, so the list stays empty.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/drawing.hpp"
#include "kicad/project.hpp"
#include "kicad/sexpr.hpp"

namespace kicad {

    /// Format versions that change how a schematic is read.
    namespace sch_versions {
        /// Newest format this library reads, and the format it writes.
        inline constexpr std::int64_t current = 20261015;
        /// The first S-expression schematic format.
        inline constexpr std::int64_t oldest = 20200310;
        inline constexpr std::int64_t paper_spelling = 20200506;            ///< `page` -> `paper`
        inline constexpr std::int64_t pin_no_connect = 20210123;            ///< `unconnected` -> `no_connect`
        inline constexpr std::int64_t item_uuids = 20210125;                ///< Item and pin UUIDs introduced
        inline constexpr std::int64_t untrusted_pin_uuids = 20210126;       ///< Placed-pin UUIDs reallocated
        inline constexpr std::int64_t root_uuid = 20210406;                 ///< Root UUID introduced
        inline constexpr std::int64_t overbar_text = 20210606;              ///< `~TEXT~` overbars in text before this
        inline constexpr std::int64_t overbar_bus_alias = 20210621;         ///< ...and in bus aliases before this
        inline constexpr std::int64_t junction_uuid = 20211123;             ///< Junction UUIDs introduced
        inline constexpr std::int64_t text_box_at_size = 20220328;          ///< Text box start/end -> at/size
        inline constexpr std::int64_t default_instance = 20220404;          ///< Placed-symbol `default_instance`
        inline constexpr std::int64_t field_id_legacy = 20220929;           ///< Property `id` became inert
        inline constexpr std::int64_t image_fixed_ppi = 20230121;           ///< Image scale assumed 300 PPI up to this
        inline constexpr std::int64_t per_symbol_instances = 20221002;      ///< Symbol instances under each symbol
        inline constexpr std::int64_t per_sheet_instances = 20221110;       ///< Sheet instances under each sheet
        inline constexpr std::int64_t instance_value_footprint = 20221126;  ///< Instance value/footprint removed
        inline constexpr std::int64_t bar_delimits_atoms = 20240620;        ///< `|` delimits atoms
        inline constexpr std::int64_t normalized_hide = 20241004;           ///< Bare `hide` before this
        inline constexpr std::int64_t literal_tilde = 20250318;             ///< `~` meant "empty" before this
        inline constexpr std::int64_t table_cell_uuids = 20250425;          ///< Table-cell UUIDs introduced
        inline constexpr std::int64_t variant_bom_semantics = 20260306;     ///< Variant `in_bom` inverted before this
        inline constexpr std::int64_t image_scale = 20260623;               ///< Image-scale correction
    }  // namespace sch_versions

    enum class SchFillType {
        None,
        Outline,
        Background,
        Color,
        Hatch,
        ReverseHatch,
        CrossHatch
    };

    /// `(fill [(type TYPE)] [(color R G B A)])`.  A missing type means none.
    struct SchFill {
        std::optional<SchFillType> type;
        std::optional<Color> color;
        Extra extra;

        friend bool operator==(const SchFill&, const SchFill&) = default;
    };

    /// `(property [private] NAME VALUE (at X Y ANGLE) ...)`.  Names are opaque,
    /// except that sheets use "Sheetname" and "Sheetfile".
    struct SchProperty {
        bool is_private = false;
        std::string name;
        std::string value;
        Placement at;  ///< Required, with an angle.
        std::optional<bool> hide;
        std::optional<bool> show_name;
        std::optional<bool> do_not_autoplace;
        std::optional<Effects> effects;
        CustomProperties custom_properties;
        Extra extra;

        friend bool operator==(const SchProperty&, const SchProperty&) = default;
    };

    // ---------------------------------------------------------------------------
    // Graphics
    // ---------------------------------------------------------------------------

    enum class LineEndingStyle {
        Arrow,
        Circle,
        Square,
        ArrowOpen,
        None
    };

    /// `(start_shape|end_shape STYLE [(length L)] [(width W)] [(stroke ...)])`
    struct LineEnding {
        LineEndingStyle style = LineEndingStyle::None;
        std::optional<double> length;
        std::optional<double> width;
        std::optional<Stroke> stroke;
        Extra extra;

        friend bool operator==(const LineEnding&, const LineEnding&) = default;
    };

    enum class SchShape {
        Polyline,
        Arc,
        Circle,
        Rectangle,
        Bezier,
        Ellipse,
        EllipseArc
    };

    /// A graphic shape.  Required members by shape:
    ///   Polyline: pts (two or more points)   Arc: start, mid, end
    ///   Circle: center, radius               Rectangle: start, end (radius optional)
    ///   Bezier: pts with exactly four points
    ///   Ellipse: center, major_radius, minor_radius, rotation_angle
    ///   EllipseArc: as Ellipse plus start_angle and end_angle
    struct SchGraphic {
        SchShape shape = SchShape::Polyline;
        /// `(SHAPE private ...)`: library-internal artwork (symbol libraries).
        bool is_private = false;
        std::optional<std::vector<PathElement>> pts;
        std::optional<Point> start;
        std::optional<Point> mid;
        std::optional<Point> end;
        std::optional<Point> center;
        std::optional<double> radius;
        std::optional<double> major_radius;
        std::optional<double> minor_radius;
        std::optional<double> rotation_angle;
        std::optional<double> start_angle;
        std::optional<double> end_angle;
        std::optional<Stroke> stroke;
        std::optional<SchFill> fill;
        std::optional<LineEnding> start_shape;
        std::optional<LineEnding> end_shape;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        CustomProperties custom_properties;
        Extra extra;

        friend bool operator==(const SchGraphic&, const SchGraphic&) = default;
    };

    // ---------------------------------------------------------------------------
    // Connectivity and text
    // ---------------------------------------------------------------------------

    /// `wire` or `bus`.  Canonical forms have exactly two points; more are kept
    /// as one polyline, never split.
    struct SchWire {
        bool bus = false;
        std::vector<PathElement> pts;
        std::optional<Stroke> stroke;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        CustomProperties custom_properties;
        Extra extra;

        friend bool operator==(const SchWire&, const SchWire&) = default;
    };

    struct SchJunction {
        Placement at;
        std::optional<double> diameter;
        std::optional<Color> color;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        CustomProperties custom_properties;
        Extra extra;

        friend bool operator==(const SchJunction&, const SchJunction&) = default;
    };

    struct SchNoConnect {
        Placement at;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        CustomProperties custom_properties;
        Extra extra;

        friend bool operator==(const SchNoConnect&, const SchNoConnect&) = default;
    };

    /// `(bus_entry (at X Y) (size DX DY) ...)`: `size` is a signed displacement.
    struct SchBusEntry {
        Placement at;
        std::optional<Point> size;
        std::optional<Stroke> stroke;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        CustomProperties custom_properties;
        Extra extra;

        friend bool operator==(const SchBusEntry&, const SchBusEntry&) = default;
    };

    enum class SchTextKind {
        Text,
        Label,
        GlobalLabel,
        HierarchicalLabel,
        DirectiveLabel
    };

    /// Label and sheet-pin shapes.  Sheet pins use the first five; global,
    /// hierarchical and directive labels also accept Dot..Rectangle.
    enum class LabelShape {
        Input,
        Output,
        Bidirectional,
        TriState,
        Passive,
        Dot,
        Round,
        Diamond,
        Rectangle
    };

    /// `text` and the labels: `(KIND "TEXT" ...)`.  Label angles must be
    /// cardinal when written.  Text from files before 20210606 has its `~TEXT~`
    /// overbars converted to `~{TEXT}`.
    ///
    /// In a library symbol (in a symbol library, or cached in a schematic's
    /// `lib_symbols`) the angle of a `text` is stored, and held here, in tenths
    /// of a degree; library text is hidden by `(hide yes)` in its effects (or a
    /// historical bare `hide` there).  Library text carrying `uuid`, `locked`,
    /// `exclude_from_sim`, `fields_autoplaced` or fields is not valid graphic
    /// text and is kept whole, verbatim.
    struct SchText {
        SchTextKind kind = SchTextKind::Text;
        /// `(text private "TEXT" ...)`: library-internal artwork (symbol libraries).
        bool is_private = false;
        std::string text;
        std::optional<bool> exclude_from_sim;  ///< `text`
        Placement at;                          ///< Required, with an angle.
        std::optional<LabelShape> shape;       ///< Required for global, hierarchical, directive labels.
        std::optional<double> length;          ///< Directive labels.
        std::optional<bool> fields_autoplaced;
        std::optional<Effects> effects;
        std::optional<Uuid> uuid;
        std::vector<SchProperty> properties;  ///< Label fields.
        std::optional<bool> locked;
        CustomProperties custom_properties;
        Extra extra;

        friend bool operator==(const SchText&, const SchText&) = default;
    };

    /// `(margins LEFT TOP RIGHT BOTTOM)`
    struct Margins {
        double left = 0.0;
        double top = 0.0;
        double right = 0.0;
        double bottom = 0.0;

        friend bool operator==(const Margins&, const Margins&) = default;
    };

    /// `(text_box "TEXT" (exclude_from_sim ..) (at X Y A) (size W H) ...)`.
    /// Older `(start)`/`(end)` boxes are converted to `at` (angle 0) and `size`
    /// on read.
    struct SchTextBox {
        /// `(text_box private "TEXT" ...)`: library-internal artwork (symbol libraries).
        bool is_private = false;
        std::string text;
        std::optional<bool> exclude_from_sim;
        Placement at;
        Size size;
        std::optional<Margins> margins;
        std::optional<Stroke> stroke;
        std::optional<SchFill> fill;
        std::optional<Effects> effects;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        CustomProperties custom_properties;
        Extra extra;

        friend bool operator==(const SchTextBox&, const SchTextBox&) = default;
    };

    /// `(span COLUMNS ROWS)`
    struct CellSpan {
        std::int64_t columns = 1;
        std::int64_t rows = 1;

        friend bool operator==(const CellSpan&, const CellSpan&) = default;
    };

    struct SchTableCell {
        std::string text;
        std::optional<bool> exclude_from_sim;
        Placement at;
        Size size;
        std::optional<Margins> margins;
        std::optional<CellSpan> span;
        std::optional<SchFill> fill;
        std::optional<Effects> effects;
        std::optional<Uuid> uuid;
        Extra extra;

        friend bool operator==(const SchTableCell&, const SchTableCell&) = default;
    };

    /// `(border (external yes|no) (header yes|no) [(stroke ...)])`
    struct TableBorder {
        std::optional<bool> external;
        std::optional<bool> header;
        std::optional<Stroke> stroke;
        Extra extra;

        friend bool operator==(const TableBorder&, const TableBorder&) = default;
    };

    /// `(separators (rows yes|no) (cols yes|no) [(stroke ...)])`
    struct TableSeparators {
        std::optional<bool> rows;
        std::optional<bool> cols;
        std::optional<Stroke> stroke;
        Extra extra;

        friend bool operator==(const TableSeparators&, const TableSeparators&) = default;
    };

    struct SchTable {
        std::optional<std::int64_t> column_count;
        std::optional<TableBorder> border;
        std::optional<TableSeparators> separators;
        std::optional<std::vector<double>> column_widths;
        std::optional<std::vector<double>> row_heights;
        std::optional<Uuid> uuid;
        std::vector<SchTableCell> cells;
        std::optional<bool> locked;
        CustomProperties custom_properties;
        Extra extra;

        friend bool operator==(const SchTable&, const SchTable&) = default;
    };

    /// `(image (at X Y) [(scale S)] (uuid U) (data BASE64-CHUNK ...) ...)`.
    /// For files before 20260623 the scale is converted on read to keep the
    /// displayed size, from the horizontal resolution libpng or libjpeg reports;
    /// an image neither can read keeps its stored scale.
    struct SchImage {
        Placement at;
        std::optional<double> scale;
        std::optional<Uuid> uuid;
        StringList data;  ///< Base64 chunks; concatenate before decoding.
        std::optional<bool> locked;
        CustomProperties custom_properties;
        Extra extra;

        friend bool operator==(const SchImage&, const SchImage&) = default;
    };

    /// `(rule_area FLAGS... [(locked yes)] (polyline ...) ...)`: exactly one
    /// polyline boundary, closed by semantics.
    struct SchRuleArea {
        std::optional<bool> exclude_from_sim;
        std::optional<bool> in_bom;
        std::optional<bool> on_board;
        std::optional<bool> dnp;
        std::optional<bool> locked;
        SchGraphic boundary;
        CustomProperties custom_properties;
        Extra extra;

        friend bool operator==(const SchRuleArea&, const SchRuleArea&) = default;
    };

    /// `(bus_alias "NAME" (members "MEMBER" ...))`
    struct BusAlias {
        std::string name;
        StringList members;
        Extra extra;

        friend bool operator==(const BusAlias&, const BusAlias&) = default;
    };

    /// `(from REFERENCE PIN-NUMBER)` / `(to ...)`
    struct NetChainEnd {
        std::string reference;
        std::string pin;

        friend bool operator==(const NetChainEnd&, const NetChainEnd&) = default;
    };

    /// `(net_chain NAME (from ...) (to ...) [(net_class N)] [(color ...)] [(nets ...)])`
    struct NetChain {
        std::string name;
        std::optional<NetChainEnd> from;
        std::optional<NetChainEnd> to;
        std::optional<std::string> net_class;
        std::optional<Color> color;
        std::optional<StringList> nets;
        Extra extra;

        friend bool operator==(const NetChain&, const NetChain&) = default;
    };

    // ---------------------------------------------------------------------------
    // Instances
    // ---------------------------------------------------------------------------

    /// `(path UUID-PATH (reference R) (unit N) [(variant ...)]...)` under a
    /// symbol's `instances`.  Variant lists are kept verbatim in `extra` (with
    /// `in_bom` inverted for files before 20260306, whose bit had the opposite
    /// meaning).
    struct SymbolInstance {
        std::string path;
        std::optional<std::string> reference;
        std::optional<std::int64_t> unit;
        Extra extra;

        friend bool operator==(const SymbolInstance&, const SymbolInstance&) = default;
    };

    /// `(path UUID-PATH (page PAGE) [(variant ...)]...)`, used by sheet
    /// `instances` and the root `sheet_instances`.
    struct SheetInstance {
        std::string path;
        std::optional<std::string> page;
        Extra extra;

        friend bool operator==(const SheetInstance&, const SheetInstance&) = default;
    };

    /// `(project NAME (path ...) ...)` inside `instances`.
    template <class Path>
    struct InstanceProject {
        std::string name;
        std::vector<Path> paths;
        Extra extra;

        friend bool operator==(const InstanceProject&, const InstanceProject&) = default;
    };

    /// Legacy root-level `(symbol_instances (path ...) ...)` entry.  The path is
    /// the full instance path, ending in the placed symbol's UUID.
    struct LegacySymbolInstance {
        std::string path;
        std::optional<std::string> reference;
        std::optional<std::int64_t> unit;
        std::optional<std::string> value;
        std::optional<std::string> footprint;
        Extra extra;

        friend bool operator==(const LegacySymbolInstance&, const LegacySymbolInstance&) = default;
    };

    // ---------------------------------------------------------------------------
    // Symbols and sheets
    // ---------------------------------------------------------------------------

    /// `(mirror x)`, `(mirror y)` or `(mirror x y)`.
    struct Mirror {
        bool x = false;
        bool y = false;

        friend bool operator==(const Mirror&, const Mirror&) = default;
    };

    /// A placed pin: exactly `(pin NUMBER (uuid U) [(alternate NAME)])`.  The
    /// UUID is the placed pin's own identity (library pins have none).
    struct SchSymbolPin {
        std::string number;
        std::optional<Uuid> uuid;
        std::optional<std::string> alternate;

        friend bool operator==(const SchSymbolPin&, const SchSymbolPin&) = default;
    };

    /// A placed symbol.  In current files `unit`, `body_style`, the five
    /// assembly flags and `uuid` are required; the angle must be cardinal.
    struct SchSymbol {
        std::optional<std::string> lib_name;
        std::string lib_id;
        Placement at;
        std::optional<std::int64_t> unit;        ///< 0 selects common artwork.
        std::optional<std::int64_t> body_style;  ///< 1 is normal, 2 the De Morgan alternative when present.
        std::optional<Mirror> mirror;
        std::optional<bool> exclude_from_sim;
        std::optional<bool> in_bom;
        std::optional<bool> on_board;
        std::optional<bool> in_pos_files;
        std::optional<bool> dnp;
        std::optional<bool> fields_autoplaced;
        std::optional<Uuid> uuid;
        std::vector<SchProperty> properties;
        std::vector<SchSymbolPin> pins;
        std::optional<std::vector<InstanceProject<SymbolInstance>>> instances;
        CustomProperties custom_properties;
        Extra extra;

        friend bool operator==(const SchSymbol&, const SchSymbol&) = default;
    };

    /// `(pin "TEXT" SHAPE (at X Y ANGLE) (uuid U) (effects ...))` on a sheet.
    struct SchSheetPin {
        std::string text;
        LabelShape shape = LabelShape::Input;  ///< One of the first five shapes.
        Placement at;
        std::optional<Uuid> uuid;
        std::optional<Effects> effects;
        Extra extra;

        friend bool operator==(const SchSheetPin&, const SchSheetPin&) = default;
    };

    /// A hierarchical sheet symbol: `(sheet (at X Y) (size W H) ...)`.
    struct SchSheet {
        Placement at;
        Size size;
        std::optional<bool> exclude_from_sim;
        std::optional<bool> in_bom;
        std::optional<bool> on_board;
        std::optional<bool> dnp;
        std::optional<bool> fields_autoplaced;
        std::optional<Stroke> stroke;
        std::optional<SchFill> fill;
        std::optional<Uuid> uuid;
        std::vector<SchProperty> properties;
        std::vector<SchSheetPin> pins;
        std::optional<std::vector<InstanceProject<SheetInstance>>> instances;
        CustomProperties custom_properties;
        Extra extra;

        /// The `Sheetname` and `Sheetfile` property values, if present.
        [[nodiscard]] std::optional<std::string> sheet_name() const;
        [[nodiscard]] std::optional<std::string> sheet_file() const;

        friend bool operator==(const SchSheet&, const SchSheet&) = default;
    };

    // ---------------------------------------------------------------------------
    // Embedded files
    // ---------------------------------------------------------------------------

    enum class EmbeddedFileType {
        Datasheet,
        Font,
        Model,
        Worksheet,
        Other
    };

    /// `(file (name N) (type TYPE) [(data | CHUNK... |)] (checksum C))` in
    /// `embedded_files`.  `data` holds the base64 chunks between the literal `|`
    /// atoms; concatenated and decoded they are the compressed payload.  The
    /// checksum applies to the decoded file and is never recomputed.
    struct EmbeddedFile {
        std::string name;
        EmbeddedFileType type = EmbeddedFileType::Other;
        std::optional<StringList> data;
        std::optional<std::string> checksum;
        Extra extra;

        friend bool operator==(const EmbeddedFile&, const EmbeddedFile&) = default;
    };

    /// A child of `embedded_files`: a typed file, or a record kept verbatim
    /// (one without a name or of an unknown type, and comments).
    using EmbeddedFileEntry = std::variant<EmbeddedFile, sexpr::Node>;

    // ---------------------------------------------------------------------------
    // Library symbols
    // ---------------------------------------------------------------------------

    enum class PinElectricalType {
        Input,
        Output,
        Bidirectional,
        TriState,
        Passive,
        Unspecified,
        PowerIn,
        PowerOut,
        OpenCollector,
        OpenEmitter,
        Free,
        NoConnect,
    };

    enum class PinGraphicStyle {
        Line,
        Inverted,
        Clock,
        InvertedClock,
        InputLow,
        ClockLow,
        OutputLow,
        EdgeClockHigh,
        NonLogic,
    };

    /// `(alternate NAME ELECTRICAL-TYPE GRAPHICAL-STYLE)`
    struct PinAlternate {
        std::string name;
        PinElectricalType type = PinElectricalType::Passive;
        PinGraphicStyle style = PinGraphicStyle::Line;

        friend bool operator==(const PinAlternate&, const PinAlternate&) = default;
    };

    /// `(name STRING [(effects ...)])` / `(number STRING [(effects ...)])`
    struct PinText {
        std::string text;
        std::optional<Effects> effects;
        Extra extra;

        friend bool operator==(const PinText&, const PinText&) = default;
    };

    /// `(pin ELECTRICAL-TYPE GRAPHICAL-STYLE ...)` in a library body.  The
    /// angle must be cardinal when written.  Library pins have no UUID.
    struct LibPin {
        PinElectricalType type = PinElectricalType::Passive;
        PinGraphicStyle style = PinGraphicStyle::Line;
        std::optional<Placement> at;
        std::optional<double> length;
        std::optional<PinText> name;
        std::optional<PinText> number;
        std::optional<bool> hide;
        std::vector<PinAlternate> alternates;
        CustomProperties custom_properties;
        Extra extra;

        friend bool operator==(const LibPin&, const LibPin&) = default;
    };

    /// A child of a library symbol body.
    using LibBodyItem = std::variant<SchGraphic, SchText, SchTextBox, LibPin, sexpr::Node>;

    /// A nested `(symbol BODY-NAME ...)` body.  The name encodes the unit and
    /// body style as `LIBRARY-ID_UNIT_STYLE`, where LIBRARY-ID is the complete
    /// cached ID (library prefix included); see body_unit_and_style().  Unit 0 is
    /// common to all units; style 1 is normal, style 2 the De Morgan alternate
    /// when `body_styles` declares it, and later styles the declared names.
    struct LibSymbolBody {
        std::string name;
        /// `(unit_name NAME)`: the unit's display name (typed in symbol
        /// libraries; kept in `items` in a schematic's cache).
        std::optional<std::string> unit_name;
        std::vector<LibBodyItem> items;

        friend bool operator==(const LibSymbolBody&, const LibSymbolBody&) = default;
    };

    enum class PowerKind {
        Global,
        Local
    };

    /// `(pin_names [(offset LENGTH)] [(hide yes|no)])`
    struct PinNames {
        std::optional<double> offset;
        std::optional<bool> hide;
        Extra extra;

        friend bool operator==(const PinNames&, const PinNames&) = default;
    };

    /// `(pin_numbers [(hide yes|no)])`
    struct PinNumbers {
        std::optional<bool> hide;
        Extra extra;

        friend bool operator==(const PinNumbers&, const PinNumbers&) = default;
    };

    /// `(body_styles [demorgan] [STYLE-NAME ...])`
    struct BodyStyles {
        bool demorgan = false;
        StringList names;

        friend bool operator==(const BodyStyles&, const BodyStyles&) = default;
    };

    /// `(footprint FOOTPRINT-LIBRARY-ID [(map MAP-NAME)])` in `associated_footprints`.
    struct AssociatedFootprint {
        std::string footprint;
        std::optional<std::string> map;  ///< Names one of the symbol's pin maps.
        Extra extra;

        friend bool operator==(const AssociatedFootprint&, const AssociatedFootprint&) = default;
    };

    /// `(associated_footprints (footprint ...) ...)`
    struct AssociatedFootprints {
        std::vector<AssociatedFootprint> footprints;
        Extra extra;  ///< Other children, kept verbatim.

        friend bool operator==(const AssociatedFootprints&, const AssociatedFootprints&) = default;
    };

    /// `(entry PIN-NUMBER PAD-NUMBER)`: both are strings, not necessarily numeric.
    struct SymbolPinMapEntry {
        std::string pin;
        std::string pad;

        friend bool operator==(const SymbolPinMapEntry&, const SymbolPinMapEntry&) = default;
    };

    /// `(pin_map MAP-NAME (entry ...) ...)`: a named pin-to-pad relation.
    struct SymbolPinMap {
        std::string name;
        std::vector<SymbolPinMapEntry> entries;
        Extra extra;

        friend bool operator==(const SymbolPinMap&, const SymbolPinMap&) = default;
    };

    /// `(pin_maps (pin_map ...) ...)`
    struct SymbolPinMaps {
        std::vector<SymbolPinMap> maps;
        Extra extra;  ///< Other children, kept verbatim.

        friend bool operator==(const SymbolPinMaps&, const SymbolPinMaps&) = default;
    };

    /// A child of a library symbol: a property, a body, or kept verbatim
    /// (comments and unknown members).  Drawing items and pins outside any body (compatible input for unit 1, style 1) are moved
    /// into the `NAME_1_1` body when read.
    using LibSymbolItem = std::variant<SchProperty, LibSymbolBody, sexpr::Node>;

    /// A library symbol definition: `(symbol "NAME" ...)` in a symbol library,
    /// or `(symbol "LIB-ID" ...)` cached in a schematic's `lib_symbols`.
    ///
    /// The members from `jumper_pin_groups` on have layouts in the symbol-library
    /// specification and are typed in symbol libraries; in a schematic's cache
    /// they are kept verbatim in `items`.  They are written whenever present.
    struct LibSymbol {
        std::string lib_id;
        std::optional<std::string> extends;
        /// `(power)` or `(power global)` -> Global, `(power local)` -> Local.
        std::optional<PowerKind> power;
        std::optional<PinNames> pin_names;
        std::optional<PinNumbers> pin_numbers;
        std::optional<BodyStyles> body_styles;
        std::optional<bool> exclude_from_sim;
        std::optional<bool> in_bom;
        std::optional<bool> on_board;
        std::optional<bool> in_pos_files;
        std::optional<bool> duplicate_pin_numbers_are_jumpers;
        /// Properties, bodies and other children in document order.
        std::vector<LibSymbolItem> items;
        /// `(jumper_pin_groups ("1" "2") ...)`: pins that may share a number as
        /// jumpers, one list of pin numbers per group.
        std::optional<std::vector<StringList>> jumper_pin_groups;
        std::optional<AssociatedFootprints> associated_footprints;
        std::optional<SymbolPinMaps> pin_maps;
        std::optional<bool> embedded_fonts;
        std::optional<std::vector<EmbeddedFileEntry>> embedded_files;

        friend bool operator==(const LibSymbol&, const LibSymbol&) = default;
    };

    /// The (unit, style) a body name encodes as `LIBRARY-ID_UNIT_STYLE`, or
    /// std::nullopt for a name that does not follow the convention.
    [[nodiscard]] std::optional<std::pair<std::int64_t, std::int64_t>> body_unit_and_style(const LibSymbol& symbol, const LibSymbolBody& body);

    /// A child of `lib_symbols`: a definition, or kept verbatim.
    using LibraryEntry = std::variant<LibSymbol, sexpr::Node>;

    // ---------------------------------------------------------------------------
    // Document
    // ---------------------------------------------------------------------------

    /// A top-level object: typed, or kept verbatim (comments and any form this
    /// library does not type).
    using SchItem = std::variant<SchSymbol, SchWire, SchGraphic, SchJunction, SchNoConnect, SchBusEntry, SchText, SchTextBox, SchTable, SchImage, SchRuleArea,
                                 SchSheet, Group, BusAlias, NetChain, sexpr::Node>;

    /// A `.kicad_sch` document.
    struct Schematic {
        /// The format version the schematic was read from (informational:
        /// writing always declares sch_versions::current).
        std::int64_t version = sch_versions::current;
        std::optional<std::string> generator;
        std::optional<std::string> generator_version;
        std::optional<Uuid> uuid;  ///< Root sheet UUID; required in current files.
        std::optional<Paper> paper;
        std::optional<TitleBlock> title_block;
        std::optional<std::vector<LibraryEntry>> lib_symbols;  ///< Ids must be unique.
        std::vector<SchItem> items;
        /// Root sheet instances.  In files before 20221110 these held the whole
        /// hierarchy: entries naming a sheet in this file are moved to that
        /// sheet's `instances` on read (paths before 20221002 are first prefixed
        /// with the root UUID).
        std::optional<std::vector<SheetInstance>> sheet_instances;
        /// Legacy root annotation store.  In files older than the current format
        /// each entry naming a placed symbol in this file is moved to that
        /// symbol's `instances` on read (under ReadOptions::project_name), with
        /// its value and footprint moved to the symbol's fields; entries naming
        /// symbols in other files remain here.
        std::optional<std::vector<LegacySymbolInstance>> symbol_instances;
        std::optional<bool> embedded_fonts;
        std::optional<std::vector<EmbeddedFileEntry>> embedded_files;
        /// Conversions an older file needs that cannot be carried out.  While
        /// non-empty the schematic cannot be written; an application that has
        /// resolved them itself may clear the list.
        std::vector<Error> upgrade_blockers;
        std::vector<sexpr::Comment> leading_comments;
        std::vector<sexpr::Comment> trailing_comments;

        /// A new, empty schematic at the current format version, with a fresh
        /// root UUID.
        [[nodiscard]] static Schematic make_new();

        friend bool operator==(const Schematic&, const Schematic&) = default;
    };

}  // namespace kicad
