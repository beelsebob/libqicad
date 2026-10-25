// Data model of the KiCad schematic file (`*.kicad_sch`).
//
// The conventions of board.hpp apply: forms with a specified layout are
// typed, and everything else is kept as `sexpr::Node`s in place, so a
// read/write cycle loses nothing.  `Schematic::items`, `LibSymbol::items` and
// `LibSymbolBody::items` keep their children in document order; other typed
// objects keep unrecognised members in `extra`.
//
// Schematics are always written in the current format (sch_versions::current)
// and older files are converted while they are read.  Where the specification
// requires a conversion without defining it, the reason is recorded in
// `Schematic::upgrade_blockers` and writing fails with
// ErrorCode::ConversionRefused.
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
inline constexpr std::int64_t paper_spelling = 20200506;      ///< `page` -> `paper`
inline constexpr std::int64_t pin_no_connect = 20210123;      ///< `unconnected` -> `no_connect`
inline constexpr std::int64_t item_uuids = 20210125;          ///< Item and pin UUIDs introduced
inline constexpr std::int64_t untrusted_pin_uuids = 20210126; ///< Placed-pin UUIDs regenerated
inline constexpr std::int64_t root_uuid = 20210406;           ///< Root UUID introduced
inline constexpr std::int64_t modern_overbar = 20210621;      ///< Old overbar notation before this
inline constexpr std::int64_t junction_uuid = 20211123;       ///< Junction UUIDs introduced
inline constexpr std::int64_t text_box_at_size = 20220328;    ///< Text box start/end -> at/size
inline constexpr std::int64_t field_id_legacy = 20220929;     ///< Property `id` dropped
inline constexpr std::int64_t instance_locations = 20221126;  ///< Instance data in current places
inline constexpr std::int64_t bar_delimits_atoms = 20240620;  ///< `|` delimits atoms
inline constexpr std::int64_t normalized_hide = 20241004;     ///< Bare `hide` before this
inline constexpr std::int64_t literal_tilde = 20250318;       ///< `~` meant "empty" before this
inline constexpr std::int64_t table_cell_uuids = 20250425;    ///< Table-cell UUIDs introduced
inline constexpr std::int64_t current_variants = 20260326;    ///< Current variant lists
inline constexpr std::int64_t image_scale = 20260623;         ///< Image-scale correction
} // namespace sch_versions

/// `(custom_property NAME VALUE)`: a small metadata pair.
struct CustomProperty {
    std::string name;
    std::string value;

    friend bool operator==(const CustomProperty&, const CustomProperty&) = default;
};
using CustomProperties = std::vector<CustomProperty>;

enum class SchFillType { None, Outline, Background, Color, Hatch, ReverseHatch, CrossHatch };

/// `(fill [(type TYPE)] [(color R G B A)])`.  A missing type means none.
struct SchFill {
    Opt<SchFillType> type;
    Opt<Color> color;
    Extra extra;

    friend bool operator==(const SchFill&, const SchFill&) = default;
};

/// `(property [private] NAME VALUE (at X Y ANGLE) ...)`.  Names are opaque,
/// except that sheets use "Sheetname" and "Sheetfile".
struct SchProperty {
    bool is_private = false;
    std::string name;
    std::string value;
    Placement at; ///< Required, with an angle.
    Opt<bool> hide;
    Opt<bool> show_name;
    Opt<bool> do_not_autoplace;
    Opt<Effects> effects;
    CustomProperties custom_properties;
    Extra extra;

    friend bool operator==(const SchProperty&, const SchProperty&) = default;
};

// ---------------------------------------------------------------------------
// Graphics
// ---------------------------------------------------------------------------

enum class LineEndingStyle { Arrow, Circle, Square, ArrowOpen, None };

/// `(start_shape|end_shape STYLE [(length L)] [(width W)] [(stroke ...)])`
struct LineEnding {
    LineEndingStyle style = LineEndingStyle::None;
    Opt<double> length;
    Opt<double> width;
    Opt<Stroke> stroke;
    Extra extra;

    friend bool operator==(const LineEnding&, const LineEnding&) = default;
};

enum class SchShape { Polyline, Arc, Circle, Rectangle, Bezier, Ellipse, EllipseArc };

/// A graphic shape.  Required members by shape:
///   Polyline: pts (two or more points)   Arc: start, mid, end
///   Circle: center, radius               Rectangle: start, end (radius optional)
///   Bezier: pts with exactly four points
///   Ellipse: center, major_radius, minor_radius, rotation_angle
///   EllipseArc: as Ellipse plus start_angle and end_angle
struct SchGraphic {
    SchShape shape = SchShape::Polyline;
    Opt<std::vector<PathElement>> pts;
    Opt<Point> start;
    Opt<Point> mid;
    Opt<Point> end;
    Opt<Point> center;
    Opt<double> radius;
    Opt<double> major_radius;
    Opt<double> minor_radius;
    Opt<double> rotation_angle;
    Opt<double> start_angle;
    Opt<double> end_angle;
    Opt<Stroke> stroke;
    Opt<SchFill> fill;
    Opt<LineEnding> start_shape;
    Opt<LineEnding> end_shape;
    Opt<std::string> uuid;
    Opt<bool> locked;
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
    Opt<Stroke> stroke;
    Opt<std::string> uuid;
    Opt<bool> locked;
    CustomProperties custom_properties;
    Extra extra;

    friend bool operator==(const SchWire&, const SchWire&) = default;
};

struct SchJunction {
    Placement at;
    Opt<double> diameter;
    Opt<Color> color;
    Opt<std::string> uuid;
    Extra extra;

    friend bool operator==(const SchJunction&, const SchJunction&) = default;
};

struct SchNoConnect {
    Placement at;
    Opt<std::string> uuid;
    Extra extra;

    friend bool operator==(const SchNoConnect&, const SchNoConnect&) = default;
};

/// `(bus_entry (at X Y) (size DX DY) ...)`: `size` is a signed displacement.
struct SchBusEntry {
    Placement at;
    Opt<Point> size;
    Opt<Stroke> stroke;
    Opt<std::string> uuid;
    Extra extra;

    friend bool operator==(const SchBusEntry&, const SchBusEntry&) = default;
};

enum class SchTextKind { Text, Label, GlobalLabel, HierarchicalLabel, DirectiveLabel };

/// Label and sheet-pin shapes.  Sheet pins use the first five; global,
/// hierarchical and directive labels also accept Dot..Rectangle.
enum class LabelShape { Input, Output, Bidirectional, TriState, Passive, Dot, Round, Diamond, Rectangle };

/// `text` and the labels: `(KIND "TEXT" ...)`.  Label angles must be
/// cardinal when written.
struct SchText {
    SchTextKind kind = SchTextKind::Text;
    std::string text;
    Opt<bool> exclude_from_sim; ///< `text`
    Placement at;               ///< Required, with an angle.
    Opt<LabelShape> shape;      ///< Required for global, hierarchical, directive labels.
    Opt<double> length;         ///< Directive labels.
    Opt<bool> fields_autoplaced;
    Opt<Effects> effects;
    Opt<std::string> uuid;
    std::vector<SchProperty> properties; ///< Label fields.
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
/// Older `(start)`/`(end)` boxes are converted to `at`/`size` on read.
struct SchTextBox {
    std::string text;
    Opt<bool> exclude_from_sim;
    Placement at;
    Size size;
    Opt<Margins> margins;
    Opt<Stroke> stroke;
    Opt<SchFill> fill;
    Opt<Effects> effects;
    Opt<std::string> uuid;
    Opt<bool> locked;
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
    Opt<bool> exclude_from_sim;
    Placement at;
    Size size;
    Opt<Margins> margins;
    Opt<CellSpan> span;
    Opt<SchFill> fill;
    Opt<Effects> effects;
    Opt<std::string> uuid;
    Extra extra;

    friend bool operator==(const SchTableCell&, const SchTableCell&) = default;
};

/// `(border (external yes|no) (header yes|no) [(stroke ...)])`
struct TableBorder {
    Opt<bool> external;
    Opt<bool> header;
    Opt<Stroke> stroke;
    Extra extra;

    friend bool operator==(const TableBorder&, const TableBorder&) = default;
};

/// `(separators (rows yes|no) (cols yes|no) [(stroke ...)])`
struct TableSeparators {
    Opt<bool> rows;
    Opt<bool> cols;
    Opt<Stroke> stroke;
    Extra extra;

    friend bool operator==(const TableSeparators&, const TableSeparators&) = default;
};

struct SchTable {
    Opt<std::int64_t> column_count;
    Opt<TableBorder> border;
    Opt<TableSeparators> separators;
    Opt<std::vector<double>> column_widths;
    Opt<std::vector<double>> row_heights;
    Opt<std::string> uuid;
    std::vector<SchTableCell> cells;
    Opt<bool> locked;
    CustomProperties custom_properties;
    Extra extra;

    friend bool operator==(const SchTable&, const SchTable&) = default;
};

/// `(image (at X Y) [(scale S)] (uuid U) (data BASE64-CHUNK ...) ...)`
struct SchImage {
    Placement at;
    Opt<double> scale;
    Opt<std::string> uuid;
    StringList data; ///< Base64 chunks; concatenate before decoding.
    Opt<bool> locked;
    CustomProperties custom_properties;
    Extra extra;

    friend bool operator==(const SchImage&, const SchImage&) = default;
};

/// `(rule_area FLAGS... [(locked yes)] (polyline ...) ...)`: exactly one
/// polyline boundary, closed by semantics.
struct SchRuleArea {
    Opt<bool> exclude_from_sim;
    Opt<bool> in_bom;
    Opt<bool> on_board;
    Opt<bool> dnp;
    Opt<bool> locked;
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
    Opt<NetChainEnd> from;
    Opt<NetChainEnd> to;
    Opt<std::string> net_class;
    Opt<Color> color;
    Opt<StringList> nets;
    Extra extra;

    friend bool operator==(const NetChain&, const NetChain&) = default;
};

// ---------------------------------------------------------------------------
// Instances
// ---------------------------------------------------------------------------

/// `(path UUID-PATH (reference R) (unit N) [(variant ...)]...)` under a
/// symbol's `instances`.  Variant lists are kept verbatim in `extra`.
struct SymbolInstance {
    std::string path;
    Opt<std::string> reference;
    Opt<std::int64_t> unit;
    Extra extra;

    friend bool operator==(const SymbolInstance&, const SymbolInstance&) = default;
};

/// `(path UUID-PATH (page PAGE) [(variant ...)]...)`, used by sheet
/// `instances` and the root `sheet_instances`.
struct SheetInstance {
    std::string path;
    Opt<std::string> page;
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

/// Legacy root-level `(symbol_instances (path ...) ...)` entry.
struct LegacySymbolInstance {
    std::string path;
    Opt<std::string> reference;
    Opt<std::int64_t> unit;
    Opt<std::string> value;
    Opt<std::string> footprint;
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

/// A placed pin: exactly `(pin NUMBER (uuid U) [(alternate NAME)])`.
struct SchSymbolPin {
    std::string number;
    Opt<std::string> uuid;
    Opt<std::string> alternate;

    friend bool operator==(const SchSymbolPin&, const SchSymbolPin&) = default;
};

/// A placed symbol.  In current files `unit`, `body_style`, the five
/// assembly flags and `uuid` are required; the angle must be cardinal.
struct SchSymbol {
    Opt<std::string> lib_name;
    std::string lib_id;
    Placement at;
    Opt<std::int64_t> unit;       ///< 0 selects common artwork.
    Opt<std::int64_t> body_style; ///< 0 is the normal body style.
    Opt<Mirror> mirror;
    Opt<bool> exclude_from_sim;
    Opt<bool> in_bom;
    Opt<bool> on_board;
    Opt<bool> in_pos_files;
    Opt<bool> dnp;
    Opt<bool> fields_autoplaced;
    Opt<std::string> uuid;
    std::vector<SchProperty> properties;
    std::vector<SchSymbolPin> pins;
    Opt<std::vector<InstanceProject<SymbolInstance>>> instances;
    CustomProperties custom_properties;
    Extra extra;

    friend bool operator==(const SchSymbol&, const SchSymbol&) = default;
};

/// `(pin "TEXT" SHAPE (at X Y ANGLE) (uuid U) (effects ...))` on a sheet.
struct SchSheetPin {
    std::string text;
    LabelShape shape = LabelShape::Input; ///< One of the first five shapes.
    Placement at;
    Opt<std::string> uuid;
    Opt<Effects> effects;
    Extra extra;

    friend bool operator==(const SchSheetPin&, const SchSheetPin&) = default;
};

/// A hierarchical sheet symbol: `(sheet (at X Y) (size W H) ...)`.
struct SchSheet {
    Placement at;
    Size size;
    Opt<bool> exclude_from_sim;
    Opt<bool> in_bom;
    Opt<bool> on_board;
    Opt<bool> dnp;
    Opt<bool> fields_autoplaced;
    Opt<Stroke> stroke;
    Opt<SchFill> fill;
    Opt<std::string> uuid;
    std::vector<SchProperty> properties;
    std::vector<SchSheetPin> pins;
    Opt<std::vector<InstanceProject<SheetInstance>>> instances;
    CustomProperties custom_properties;
    Extra extra;

    /// The `Sheetname` and `Sheetfile` property values, if present.
    [[nodiscard]] Opt<std::string> sheet_name() const;
    [[nodiscard]] Opt<std::string> sheet_file() const;

    friend bool operator==(const SchSheet&, const SchSheet&) = default;
};

// ---------------------------------------------------------------------------
// Library symbols
// ---------------------------------------------------------------------------

enum class PinElectricalType {
    Input, Output, Bidirectional, TriState, Passive, Unspecified,
    PowerIn, PowerOut, OpenCollector, OpenEmitter, Free, NoConnect,
};

enum class PinGraphicStyle {
    Line, Inverted, Clock, InvertedClock, InputLow, ClockLow, OutputLow, EdgeClockHigh, NonLogic,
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
    Opt<Effects> effects;
    Extra extra;

    friend bool operator==(const PinText&, const PinText&) = default;
};

/// `(pin ELECTRICAL-TYPE GRAPHICAL-STYLE ...)` in a library body.  The
/// angle must be cardinal when written.
struct LibPin {
    PinElectricalType type = PinElectricalType::Passive;
    PinGraphicStyle style = PinGraphicStyle::Line;
    Opt<Placement> at;
    Opt<double> length;
    Opt<PinText> name;
    Opt<PinText> number;
    Opt<bool> hide;
    std::vector<PinAlternate> alternates;
    Opt<std::string> uuid;
    CustomProperties custom_properties;
    Extra extra;

    friend bool operator==(const LibPin&, const LibPin&) = default;
};

/// A child of a library symbol body.
using LibBodyItem = std::variant<SchGraphic, SchText, SchTextBox, LibPin, sexpr::Node>;

/// A nested `(symbol BODY-NAME ...)` body.  The name encodes the unit and
/// body style; see body_unit_and_style().
struct LibSymbolBody {
    std::string name;
    std::vector<LibBodyItem> items;

    friend bool operator==(const LibSymbolBody&, const LibSymbolBody&) = default;
};

enum class PowerKind { Global, Local };

/// `(pin_names [(offset LENGTH)] [(hide yes|no)])`
struct PinNames {
    Opt<double> offset;
    Opt<bool> hide;
    Extra extra;

    friend bool operator==(const PinNames&, const PinNames&) = default;
};

/// `(pin_numbers [(hide yes|no)])`
struct PinNumbers {
    Opt<bool> hide;
    Extra extra;

    friend bool operator==(const PinNumbers&, const PinNumbers&) = default;
};

/// `(body_styles [demorgan] [STYLE-NAME ...])`
struct BodyStyles {
    bool demorgan = false;
    StringList names;

    friend bool operator==(const BodyStyles&, const BodyStyles&) = default;
};

/// A child of a library symbol: a property, a body, or kept verbatim
/// (associated footprints, pin maps, comments, ...).
using LibSymbolItem = std::variant<SchProperty, LibSymbolBody, sexpr::Node>;

/// A cached library definition: `(symbol "LIB-ID" ...)` in `lib_symbols`.
struct LibSymbol {
    std::string lib_id;
    Opt<std::string> extends;
    /// `(power)` or `(power global)` -> Global, `(power local)` -> Local.
    Opt<PowerKind> power;
    Opt<PinNames> pin_names;
    Opt<PinNumbers> pin_numbers;
    Opt<BodyStyles> body_styles;
    Opt<bool> exclude_from_sim;
    Opt<bool> in_bom;
    Opt<bool> on_board;
    Opt<bool> in_pos_files;
    Opt<bool> duplicate_pin_numbers_are_jumpers;
    std::vector<LibSymbolItem> items;

    friend bool operator==(const LibSymbol&, const LibSymbol&) = default;
};

/// The (unit, style) a body name encodes as `LIBRARY-ID_UNIT_STYLE`, or
/// std::nullopt for a name that does not follow the convention.
[[nodiscard]] std::optional<std::pair<std::int64_t, std::int64_t>> body_unit_and_style(const LibSymbol& symbol,
                                                                                       const LibSymbolBody& body);

/// A child of `lib_symbols`: a definition, or kept verbatim.
using LibraryEntry = std::variant<LibSymbol, sexpr::Node>;

// ---------------------------------------------------------------------------
// Document
// ---------------------------------------------------------------------------

/// A top-level object: typed, or kept verbatim (comments and any form this
/// library does not type).
using SchItem = std::variant<SchSymbol, SchWire, SchGraphic, SchJunction, SchNoConnect, SchBusEntry, SchText,
                             SchTextBox, SchTable, SchImage, SchRuleArea, SchSheet, Group, BusAlias, NetChain,
                             sexpr::Node>;

/// A `.kicad_sch` document.
struct Schematic {
    /// The format version the schematic was read from (informational:
    /// writing always declares sch_versions::current).
    std::int64_t version = sch_versions::current;
    Opt<std::string> generator;
    Opt<std::string> generator_version;
    Opt<std::string> uuid; ///< Root sheet UUID; required in current files.
    Opt<Paper> paper;
    Opt<TitleBlock> title_block;
    Opt<std::vector<LibraryEntry>> lib_symbols; ///< Ids must be unique.
    std::vector<SchItem> items;
    Opt<std::vector<SheetInstance>> sheet_instances;
    /// Legacy root annotation store (older files).
    Opt<std::vector<LegacySymbolInstance>> symbol_instances;
    Opt<bool> embedded_fonts;
    /// Conversions an older file needs that the specification does not
    /// define.  While non-empty the schematic cannot be written; an
    /// application that has resolved them itself may clear the list.
    std::vector<Error> upgrade_blockers;
    std::vector<sexpr::Comment> leading_comments;
    std::vector<sexpr::Comment> trailing_comments;

    /// A new, empty schematic at the current format version, with a fresh
    /// root UUID.
    [[nodiscard]] static Schematic make_new();

    friend bool operator==(const Schematic&, const Schematic&) = default;
};

/// A new random (version 4) UUID in canonical 8-4-4-4-12 form.
[[nodiscard]] std::string new_uuid();

} // namespace kicad
