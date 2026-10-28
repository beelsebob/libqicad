// Value types shared by KiCad's S-expression formats (boards and
// schematics): points, outlines, placement, colours, strokes, fonts,
// paper and title blocks, groups, text-box margins, table frames, line
// endings, variant fields, text, and simple geometry (lines, rectangles,
// polygons and bitmaps).
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/Geometry/BRep.hpp"
#include "KiCad/Geometry/Box.hpp"
#include "KiCad/Geometry/Line.hpp"
#include "KiCad/Geometry/Polygon.hpp"
#include "KiCad/Geometry/RigidTransform.hpp"
#include "KiCad/Geometry/Vector.hpp"
#include "KiCad/Unrecognized.hpp"

namespace kicad {

    /// A child of a typed form that this library does not interpret: a comment
    /// or an unrecognized form.
    using ExtraItem = std::variant<Comment, Unrecognized>;

    /// Children of a typed form that this library does not interpret (and
    /// comments), kept in their original relative order.
    using Extra = std::vector<ExtraItem>;

    // ---------------------------------------------------------------------------
    // Shared value types
    //
    // Points (`(xy X Y)`, `(start X Y)`, ...) are Point2d, sizes (`(size WIDTH
    // HEIGHT)`) are Vector2d with the width in x and the height in y, and
    // colours (`(color R G B A)`) are Color4f: red, green and blue are integers
    // from 0 to 255 in the file, and alpha a decimal from 0 to 1 (see Geometry/Vector.hpp).
    // Placements (`(at X Y [ANGLE])`) are geometry::RigidTransform (see
    // Geometry/RigidTransform.hpp).
    // ---------------------------------------------------------------------------

    /// `(arc (start X Y) (mid X Y) (end X Y))`: a circular arc in an outline.
    struct PathArc {
        Point2d start;
        Point2d mid;
        Point2d end;

        friend bool operator==(const PathArc&, const PathArc&) = default;
    };

    /// An element of a `pts` list: an `xy` point, an `arc` record, or another
    /// record (or a comment) kept as it is.
    using PathElement = std::variant<Point2d, PathArc, Comment, Unrecognized>;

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
        std::optional<Color4f> color;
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
        std::optional<Color4f> color;
        Extra extra;

        /// The size of `text` when set in this font's outline face, in
        /// millimetres: its width in x and its height in y.
        ///
        /// The face named `face` is looked for first in `fontPaths`, in order
        /// (each a font file, or a directory searched with its subdirectories),
        /// then, when `useSystemFonts` is set, among the fonts installed on the
        /// system (through Fontconfig).  Of the faces with that family or full
        /// name in the first place that has any, the one closest to `bold` and
        /// `italic` is used; a regular face stands in for a missing bold or
        /// italic one, and is measured as it is.
        ///
        /// The face's em square is `height` tall and `width` wide (either stands
        /// in for the other when absent).  Lines, separated by `\n`, are laid out
        /// with HarfBuzz (so kerning applies) and are the face's line height
        /// times `lineSpacing` (by default 1) apart.  The width is the advance of
        /// the widest line, and the height runs from the face's ascender above
        /// the first line's baseline to its descender below the last line's.
        ///
        /// Fails with ErrorCode::FontNotFound when no face of that name is
        /// found; ErrorCode::InvalidArgument for a stroke font (no face, `KiCad
        /// Font` or `Default Font`) or a font with no positive size;
        /// ErrorCode::InvalidEncoding when `text` is not valid UTF-8; and
        /// ErrorCode::RenderingFailed when the face found cannot be read or is
        /// not an outline font, when it has no glyph for a character of `text`,
        /// or when this library was built without font support.
        [[nodiscard]] Result<Vector2d> measureText(const std::string& text, const std::vector<std::filesystem::path>& fontPaths = {},
                                                   bool useSystemFonts = true) const;

        friend bool operator==(const Font&, const Font&) = default;
    };

    enum class HorizontalJustification {
        Center,
        Left,
        Right
    };
    enum class VerticalJustification {
        Center,
        Top,
        Bottom
    };

    /// `(justify ...)`: an omitted axis is centered.
    struct Justification {
        HorizontalJustification horizontal = HorizontalJustification::Center;
        VerticalJustification vertical = VerticalJustification::Center;
        bool mirror = false;

        friend bool operator==(const Justification&, const Justification&) = default;
    };

    /// Text drawn at a placement: the text with its font, justification,
    /// visibility and link.  The owner says which of these its format can hold,
    /// what an absent one means, and how the placement is measured.
    ///
    /// In boards, footprints, schematics and symbol libraries the font,
    /// justification, visibility and link are the members of `(effects (font
    /// ...) [(justify ...)] [(hide yes|no)] [(href URL)] ...)`.  Owners keep the
    /// other members of `effects` in their `effectsExtra`, and write `effects`
    /// when any of them, or anything in it, is set.  `hide` and `href` are
    /// typed effects members in schematics and symbol libraries; on boards
    /// `hidden` is the text's sibling `hide` where it has one, and a link is
    /// not typed (an `href` stays in `effectsExtra`).
    struct Text {
        std::string text;
        geometry::RigidTransform placement;
        Font font;
        std::optional<Justification> justification;
        std::optional<bool> hidden;
        std::optional<std::string> hyperlink;

        /// The smallest axis-aligned box containing `text` as placed, in the
        /// coordinates of `placement`.
        ///
        /// The text's size is measured with Font::measureText (which see for
        /// `fontPaths`, `useSystemFonts` and the errors), and a box of that
        /// size is set against the placement's position by the justification
        /// (centred on each axis when absent): left-justified text starts at
        /// the position and right-justified text ends there, top-justified text
        /// hangs below it and bottom-justified text sits above it, since y grows
        /// downward.  A mirrored justification reflects the box across the
        /// text's local y axis (through the position, before turning), then
        /// the box is turned about the position by the placement's angle (see
        /// geometry::RigidTransform).  For an angle that is not a quarter turn,
        /// the result is the box around the turned one, as
        /// geometry::Box::transform() gives.
        [[nodiscard]] Result<geometry::Box2d> measure(const std::vector<std::filesystem::path>& fontPaths = {},
                                                      bool useSystemFonts = true) const;

        /// The outlines of `text`'s glyphs as placed, in the coordinates of
        /// `placement`: one polygon per contour, in no particular order.
        ///
        /// The face is found and the text laid out as Font::measureText
        /// describes (which see for `fontPaths`, `useSystemFonts` and the
        /// errors; a glyph that has no outline also fails with
        /// ErrorCode::RenderingFailed), and set against the placement as
        /// measure() sets its box: the glyphs fill that box's height, and each
        /// line is set within its width by the horizontal justification.
        ///
        /// Curves are replaced by straight segments that stray from them by
        /// at most a thousandth of the font size (the larger of its height and
        /// width), with every vertex on the curve.  Filled contours turn
        /// clockwise as displayed (a positive geometry::Polygon::signedArea())
        /// and holes the other way, whatever the mirroring; a contour may lie
        /// inside a hole, or overlap another glyph's.  Spaces, and empty text,
        /// give no polygons.
        [[nodiscard]] Result<std::vector<geometry::Polygon2d>> polygons(const std::vector<std::filesystem::path>& fontPaths = {},
                                                                        bool useSystemFonts = true) const;

        /// The outlines of `text`'s glyphs as placed, in the coordinates of
        /// `placement`, as one shape: a loop per contour of every glyph, in
        /// no particular order, laid out and placed as polygons() places
        /// them and failing as it fails.
        ///
        /// The curves are kept exactly: a font's quadratic curves become the
        /// cubic Béziers they are, its cubic ones are kept as they are, and
        /// its straight segments become lines.  Filled loops turn clockwise
        /// as displayed (a positive geometry::BRep::Loop::signedArea()) and
        /// holes the other way, whatever the mirroring; a loop may lie inside
        /// a hole, or overlap another glyph's, and loops that overlap are
        /// each counted in the shape's signedArea().  Spaces, and empty
        /// text, give a shape with no loops.
        [[nodiscard]] Result<geometry::BRep2d> brep(const std::vector<std::filesystem::path>& fontPaths = {}, bool useSystemFonts = true) const;

        friend bool operator==(const Text&, const Text&) = default;
    };

    /// `(custom_property NAME VALUE)`: a small metadata pair.
    struct CustomProperty {
        std::string name;
        std::string value;

        friend bool operator==(const CustomProperty&, const CustomProperty&) = default;
    };

    using CustomProperties = std::vector<CustomProperty>;

    /// `(group NAME [locked] (uuid UUID) ... (members UUID ...))`
    struct GroupItem {
        std::string name;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        std::optional<std::string> libraryId;
        UuidList members;  ///< Object UUIDs; unresolved references are allowed.
        Extra extra;       ///< Custom properties and other members.

        friend bool operator==(const GroupItem&, const GroupItem&) = default;
    };

    /// `(paper NAME [portrait])` or `(paper User WIDTH HEIGHT [portrait])`;
    /// `page` is accepted as the legacy name.
    struct PageSetup {
        /// A named size such as "A4", or a custom (`User`) size with the
        /// width in x and the height in y.
        std::variant<std::string, Vector2d> size;
        bool portrait = false;

        friend bool operator==(const PageSetup&, const PageSetup&) = default;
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

    // ---------------------------------------------------------------------------
    // Drawn geometry
    //
    // The shapes of geometry/ with what drawing them needs.  The owner says how
    // their positions are measured, and what an absent line width means.
    // ---------------------------------------------------------------------------

    /// A segment drawn with a line width.
    struct Line {
        geometry::Line2d line;
        std::optional<double> lineWidth;

        friend bool operator==(const Line&, const Line&) = default;
    };

    /// An axis-aligned rectangle drawn with a line width.
    struct Rectangle {
        geometry::Box2d box;
        std::optional<double> lineWidth;

        friend bool operator==(const Rectangle&, const Rectangle&) = default;
    };

    /// Filled contours with an optional outline.  Each contour's points are
    /// relative to the placement's position, rotated about it by its angle.
    struct Polygon {
        std::optional<geometry::RigidTransform> placement;
        /// The outline width.
        std::optional<double> lineWidth;
        std::vector<geometry::Polygon2d> contours;

        friend bool operator==(const Polygon&, const Polygon&) = default;
    };

    /// An embedded image.  `data` holds the encoded image bytes, whichever
    /// encoding they use (a PNG, or a JPEG).
    struct Bitmap {
        std::optional<Vector2d> position;
        std::optional<double> scale;
        std::vector<std::uint8_t> data;

        friend bool operator==(const Bitmap&, const Bitmap&) = default;
    };

}  // namespace kicad
