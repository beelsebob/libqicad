// Value types shared by KiCad's S-expression formats (boards and
// schematics): points, outlines, placement, colours, strokes, text effects,
// paper and title blocks, groups, text-box margins, table frames, line
// endings and variant fields.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "kicad/Unrecognized.hpp"
#include "kicad/common.hpp"

namespace kicad {

    /// A child of a typed form that this library does not interpret: a comment
    /// or an unrecognized form.
    using ExtraItem = std::variant<Comment, Unrecognized>;

    /// Children of a typed form that this library does not interpret (and
    /// comments), kept in their original relative order.
    using Extra = std::vector<ExtraItem>;

    // ---------------------------------------------------------------------------
    // Shared value types
    // ---------------------------------------------------------------------------

    struct Point {
        double x = 0.0;
        double y = 0.0;

        friend bool operator==(const Point&, const Point&) = default;
    };

    /// `(at X Y [ANGLE])`
    struct Placement {
        double x = 0.0;
        double y = 0.0;
        std::optional<double> angle;

        friend bool operator==(const Placement&, const Placement&) = default;
    };

    /// `(size WIDTH HEIGHT)`
    struct Size {
        double width = 0.0;
        double height = 0.0;

        friend bool operator==(const Size&, const Size&) = default;
    };

    /// `(color R G B A)`: integer red, green, blue and decimal alpha.
    struct Color {
        std::int64_t r = 0;
        std::int64_t g = 0;
        std::int64_t b = 0;
        double a = 0.0;

        friend bool operator==(const Color&, const Color&) = default;
    };

    /// `(arc (start X Y) (mid X Y) (end X Y))`: a circular arc in an outline.
    struct PathArc {
        Point start;
        Point mid;
        Point end;

        friend bool operator==(const PathArc&, const PathArc&) = default;
    };

    /// An element of a `pts` list: an `xy` point, an `arc` record, or another
    /// record (or a comment) kept as it is.
    using PathElement = std::variant<Point, PathArc, Comment, Unrecognized>;

    enum class StrokeType {
        Solid,
        Dash,
        Dot,
        DashDot,
        DashDotDot,
        Default
    };

    /// `(stroke (width W) (type STYLE) [(color R G B A)])`
    struct Stroke {
        std::optional<double> width;
        std::optional<StrokeType> type;
        std::optional<Color> color;
        Extra extra;

        friend bool operator==(const Stroke&, const Stroke&) = default;
    };

    struct Font {
        std::optional<double> height;  ///< `size` first value
        std::optional<double> width;   ///< `size` second value
        std::optional<std::string> face;
        std::optional<double> lineSpacing;
        std::optional<double> thickness;
        std::optional<bool> bold;
        std::optional<bool> italic;
        std::optional<Color> color;
        Extra extra;

        friend bool operator==(const Font&, const Font&) = default;
    };

    enum class HorizontalJustify {
        Center,
        Left,
        Right
    };
    enum class VerticalJustify {
        Center,
        Top,
        Bottom
    };

    /// `(justify ...)`: an omitted axis is centered.
    struct Justify {
        HorizontalJustify horizontal = HorizontalJustify::Center;
        VerticalJustify vertical = VerticalJustify::Center;
        bool mirror = false;

        friend bool operator==(const Justify&, const Justify&) = default;
    };

    /// `(effects (font ...) [(justify ...)] [(hide yes|no)] [(href URL)] ...)`.
    /// Other members are kept in `extra`.
    struct Effects {
        Font font;
        std::optional<Justify> justify;
        /// `(hide yes|no)`: hides graphic text.  Typed for schematics and symbol
        /// libraries (fields use their sibling `hide`); on boards `hide` is not
        /// an effects member.
        std::optional<bool> hide;
        /// `(href URL)`: typed for schematics and symbol libraries, whose
        /// specifications give the layout (kept in `extra` on boards).
        std::optional<std::string> hyperlink;
        Extra extra;

        friend bool operator==(const Effects&, const Effects&) = default;
    };

    /// `(custom_property NAME VALUE)`: a small metadata pair.
    struct CustomProperty {
        std::string name;
        std::string value;

        friend bool operator==(const CustomProperty&, const CustomProperty&) = default;
    };

    using CustomProperties = std::vector<CustomProperty>;

    /// `(group NAME [locked] (uuid UUID) ... (members UUID ...))`
    struct Group {
        std::string name;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        std::optional<std::string> libraryId;
        UuidList members;  ///< Object UUIDs; unresolved references are allowed.
        Extra extra;       ///< Custom properties and other members.

        friend bool operator==(const Group&, const Group&) = default;
    };

    /// `(paper NAME [portrait])` or `(paper User WIDTH HEIGHT [portrait])`;
    /// `page` is accepted as the legacy name.
    struct Paper {
        std::string name;  ///< e.g. "A4", or "User" with width and height.
        std::optional<double> width;
        std::optional<double> height;
        bool portrait = false;

        friend bool operator==(const Paper&, const Paper&) = default;
    };

    struct TitleBlock {
        std::optional<std::string> title;
        std::optional<std::string> date;
        std::optional<std::string> revision;
        std::optional<std::string> company;
        std::map<std::int64_t, std::string> comments;  ///< Index 1..9 -> text.
        Extra extra;

        friend bool operator==(const TitleBlock&, const TitleBlock&) = default;
    };

    /// `(margins LEFT TOP RIGHT BOTTOM)`
    struct Margins {
        double left = 0.0;
        double top = 0.0;
        double right = 0.0;
        double bottom = 0.0;

        friend bool operator==(const Margins&, const Margins&) = default;
    };

    /// `(span COLUMNS ROWS)`
    struct CellSpan {
        std::int64_t columns = 1;
        std::int64_t rows = 1;

        friend bool operator==(const CellSpan&, const CellSpan&) = default;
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

    /// `(field (name STRING) (value STRING))` inside a variant (of a footprint, or
    /// of a schematic symbol or sheet instance).
    struct VariantField {
        std::string name;
        std::string value;
        Extra extra;

        friend bool operator==(const VariantField&, const VariantField&) = default;
    };

}  // namespace kicad
