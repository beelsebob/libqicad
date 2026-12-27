/// @file
/// Value types shared by KiCad's S-expression formats (boards and
/// schematics): points, outlines, placement, colours, strokes, fonts,
/// paper and title blocks, groups, text-box margins, table frames, line
/// endings, variant fields, text, and simple geometry (lines, rectangles,
/// polygons and bitmaps).
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "QiCad/Board/LengthMatching.hpp"
#include "QiCad/Board/ViaArray.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/Line.hpp"
#include "QiCad/Geometry/OrientedBox.hpp"
#include "QiCad/Geometry/Polygon.hpp"
#include "QiCad/Geometry/RigidTransform.hpp"
#include "QiCad/Geometry/Vector.hpp"
#include "QiCad/Unrecognized.hpp"

namespace qicad {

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
    // Placements (`(at X Y [ANGLE])`) are geo::RigidTransform (see
    // Geometry/RigidTransform.hpp).
    // ---------------------------------------------------------------------------

    /// `(arc (start X Y) (mid X Y) (end X Y))`: a circular arc in an outline.
    struct PathArc {
        Point2d start;  ///< Where it starts.
        Point2d mid;    ///< A point on it between its ends.
        Point2d end;    ///< Where it ends.

        friend bool operator==(const PathArc&, const PathArc&) = default;
    };

    /// An element of a `pts` list: an `xy` point, an `arc` record, or another
    /// record (or a comment) kept as it is.
    using PathElement = std::variant<Point2d, PathArc, Comment, Unrecognized>;

    /// The pattern a line is drawn in.
    enum class StrokeType {
        Solid,       ///< `solid`.
        Dash,        ///< `dash`.
        Dot,         ///< `dot`.
        DashDot,     ///< `dash_dot`.
        DashDotDot,  ///< `dash_dot_dot`.
        Default      ///< `default`: as its net class, or else the program drawing it, says.
    };

    /// `(stroke (width W) (type STYLE) [(color R G B A)])`
    struct Stroke {
        std::optional<double> width;     ///< How wide the line is.
        std::optional<StrokeType> type;  ///< The pattern it is drawn in.
        std::optional<Color4f> color;    ///< Its colour.
        Extra extra;                     ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const Stroke&, const Stroke&) = default;
    };

    /// How text is set: `(font ...)`.
    struct Font {
        std::optional<double> height;       ///< `size` first value
        std::optional<double> width;        ///< `size` second value
        std::optional<std::string> face;    ///< The name of an outline font; none for the stroke font.
        std::optional<double> lineSpacing;  ///< The distance between lines, as a multiple of the font's own.
        std::optional<double> thickness;    ///< How thick the strokes are.
        std::optional<bool> bold;           ///< Whether it is bold.
        std::optional<bool> italic;         ///< Whether it is italic.
        std::optional<Color4f> color;       ///< Its colour.
        Extra extra;                        ///< What else it holds: comments, and members this library does not type.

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
        /// KiCad's stroke fonts are set in outline faces instead.  No face (or
        /// an empty one), `Default Font` and `FontR4` are the library's
        /// default font, FontR4, compiled into it: a face of even strokes
        /// whose characters have the advances of KiCad's stroke font, though
        /// not its glyphs.  `Inductance` is the other face compiled in, a
        /// fixed-width one whose advances differ from KiCad's.  `KiCad Font`
        /// is the face named `KiCadFont`, looked for as above, and the default
        /// font when none is found.  Where such a face's OpenType SVG table draws a glyph as
        /// centre lines (paths with no fill and a stroke), Text::polygons()
        /// and Text::brep() stroke them, with round ends and joins, at
        /// `thickness` (or the table's own width when it is absent); other
        /// glyphs, and every glyph of other faces, are their outlines.
        /// Measurements are of the glyphs' advances and the face's metrics,
        /// so the stroke does not change them.
        ///
        /// An outline face's em square is 1.4 times `height` tall and 1.4 times
        /// `width` wide (either stands in for the other when absent).  A face
        /// standing in for a stroke font (FontR4, Inductance or KiCadFont,
        /// named as above) is scaled instead so that its cap height, as its
        /// OS/2 table gives it, is `height` tall, and its em as wide in
        /// proportion to `width`, as the stroke font draws its capitals; one
        /// that gives no cap height has its em the size.  Lines, separated by `\n`, are laid out
        /// with HarfBuzz (so kerning applies) and are the face's line height
        /// times `lineSpacing` (by default 1) apart.  The width is the advance of
        /// the widest line, and the height runs from the face's ascender above
        /// the first line's baseline to its descender below the last line's.
        ///
        /// Characters the face has no glyph for are taken from the faces
        /// compiled in, FontR4 then Inductance, else (when `useSystemFonts`) from the installed face
        /// Fontconfig picks for them, scaled to the face's em (in a stroke
        /// font's stand-in, to its cap height, where both give one); those none of
        /// these has are drawn as the face's missing-glyph glyph.
        ///
        /// Fails with ErrorCode::FontNotFound when no face of that name is
        /// found; ErrorCode::InvalidArgument for a font with no positive size;
        /// ErrorCode::InvalidEncoding when `text` is not valid UTF-8; and
        /// ErrorCode::RenderingFailed when the face found cannot be read or is
        /// not an outline font, or when this library was built without font support.
        [[nodiscard]] Result<Vector2d> measureText(const std::string& text, const std::vector<std::filesystem::path>& fontPaths = {},
                                                   bool useSystemFonts = true) const;

        /// Readies `characters` in this font, so that text set in it later
        /// is drawn sooner: finds its face as measureText() does, and lays the
        /// characters out, which opens the face, and traces each glyph's
        /// outline, on the calling thread.  Faces and outlines are kept per
        /// thread, so only later text on this thread draws on them; finding
        /// the face, and Fontconfig's start-up with it, is done once for every
        /// thread.  Where the face draws glyphs as strokes, each is stroked at
        /// this font's size, width and thickness (unmirrored) into the strokes
        /// kept for every thread, which text of that size and pen then draws.
        ///
        /// Fails as measureText() fails, for the characters as text.
        [[nodiscard]] Result<void> prepareGlyphs(std::string_view characters, const std::vector<std::filesystem::path>& fontPaths = {},
                                                 bool useSystemFonts = true) const;

        friend bool operator==(const Font&, const Font&) = default;
    };

    /// Where text is, across, from its position.
    enum class HorizontalJustification {
        Center,  ///< Centred on its position.
        Left,    ///< From its position, rightward.
        Right    ///< Up to its position.
    };
    /// Where text is, up and down, from its position.
    enum class VerticalJustification {
        Center,  ///< Centred on its position.
        Top,     ///< Below its position.
        Bottom   ///< Above its position.
    };

    /// `(justify ...)`: an omitted axis is centered.
    struct Justification {
        HorizontalJustification horizontal = HorizontalJustification::Center;  ///< Where it is, across.
        VerticalJustification vertical = VerticalJustification::Center;        ///< Where it is, up and down.
        bool mirror = false;                                                   ///< Whether it is mirrored.

        friend bool operator==(const Justification&, const Justification&) = default;
    };

    /// Text with its font, justification, visibility and link, in its own
    /// frame: its position at the origin, unturned.  The owner holds the
    /// placement that sets the frame on the document, and says which of these
    /// its format can hold and what an absent one means.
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
        std::string text;                            ///< The text itself, its text variables and markup as written.
        Font font;                                   ///< How it is set.
        std::optional<Justification> justification;  ///< Where it is from its position, and whether it is mirrored.
        std::optional<bool> hidden;                  ///< Whether it is hidden.
        std::optional<std::string> hyperlink;        ///< What it links to.
        /// Whether `text` is drawn as KiCad's text markup shows it: `~{...}` overbarred, `^{...}`
        /// superscript, `_{...}` subscript.  Not read from or written to any file: what holds the text
        /// says whether its format makes it markup-bearing, as boards, footprints, symbols and
        /// schematics do, and a drawing sheet does not.
        bool markup = true;

        /// The box `text` fills in its own frame; place it with
        /// OrientedBox::transformed() and the owner's placement matrix.
        ///
        /// The text's size is measured with Font::measureText (which see for
        /// `fontPaths`, `useSystemFonts` and the errors), and a box of that
        /// size is set against the origin by the justification
        /// (centred on each axis when absent): left-justified text starts at
        /// the origin and right-justified text ends there, top-justified text
        /// hangs below it and bottom-justified text sits above it, since y grows
        /// downward.  A mirrored justification reflects the box across the
        /// text's local y axis.
        [[nodiscard]] Result<geo::OrientedBox2d> measure(const std::vector<std::filesystem::path>& fontPaths = {}, bool useSystemFonts = true) const;

        /// The outlines of `text`'s glyphs in its own frame: one polygon per
        /// contour, in no particular order.
        ///
        /// The face is found and the text laid out as Font::measureText
        /// describes (which see for `fontPaths`, `useSystemFonts` and the
        /// errors; a glyph that has no outline also fails with
        /// ErrorCode::RenderingFailed), and set against the origin as
        /// measure() sets its box: the glyphs fill that box's height, and each
        /// line is set within its width by the horizontal justification.
        ///
        /// Curves are replaced by straight segments that stray from them by
        /// at most a thousandth of the font size (the larger of its height and
        /// width), with every vertex on the curve.  Filled contours turn
        /// clockwise as displayed (a positive geo::Polygon::signedArea())
        /// and holes the other way, whatever the mirroring; a contour may lie
        /// inside a hole, or overlap another glyph's.  Spaces, and empty text,
        /// give no polygons.
        [[nodiscard]] Result<std::vector<geo::Polygon2d>> polygons(const std::vector<std::filesystem::path>& fontPaths = {},
                                                                        bool useSystemFonts = true) const;

        /// The outlines of `text`'s glyphs in its own frame, as one shape: a
        /// loop per contour of every glyph, in no particular order, laid out
        /// as polygons() lays them out and failing as it fails.
        ///
        /// The curves are kept exactly: a font's quadratic curves become the
        /// cubic Béziers they are, its cubic ones are kept as they are, and
        /// its straight segments become lines.  Filled loops turn clockwise
        /// as displayed (a positive geo::BRep::Loop::signedArea()) and
        /// holes the other way, whatever the mirroring; a loop may lie inside
        /// a hole, or overlap another glyph's, and loops that overlap are
        /// each counted in the shape's signedArea().  Spaces, and empty
        /// text, give a shape with no loops.
        [[nodiscard]] Result<geo::BRep2d> brep(const std::vector<std::filesystem::path>& fontPaths = {}, bool useSystemFonts = true) const;

        friend bool operator==(const Text&, const Text&) = default;
    };

    /// `(custom_property NAME VALUE)`: a small metadata pair.
    struct CustomProperty {
        std::string name;   ///< The property's name.
        std::string value;  ///< The property's value.

        friend bool operator==(const CustomProperty&, const CustomProperty&) = default;
    };

    /// Any number of custom properties, in order.
    using CustomProperties = std::vector<CustomProperty>;

    /// `(group NAME [locked] (uuid UUID) ... (members UUID ...))`
    struct GroupItem {
        std::string name;                      ///< The group's name.
        std::optional<Uuid> uuid;              ///< Its UUID, if it has one.
        std::optional<bool> locked;            ///< Whether it is locked.
        std::optional<std::string> libraryId;  ///< Its `lib_id`, if it has one.
        UuidList members;                      ///< Object UUIDs; unresolved references are allowed.
        Extra extra;                           ///< Custom properties and other members.
        /// For one whose members are the vias of an array, what lays them out:
        /// not in KiCad's format, so held in a board's embedded metadata.
        std::optional<board::ViaArray> viaArray = std::nullopt;
        /// For one whose members are tracks, or groups of those, how nearly as
        /// long as each other their traces are to be, and how far apart: held
        /// likewise.  See board::traceGroups().
        std::optional<board::LengthMatching> matching = std::nullopt;

        friend bool operator==(const GroupItem&, const GroupItem&) = default;
    };

    /// `(paper NAME [portrait])` or `(paper User WIDTH HEIGHT [portrait])`;
    /// `page` is accepted as the legacy name.
    struct PageSetup {
        /// A named size such as "A4", or a custom (`User`) size with the
        /// width in x and the height in y.
        std::variant<std::string, Vector2d> size;
        bool portrait = false;  ///< Whether the sheet is turned to be taller than it is wide.

        friend bool operator==(const PageSetup&, const PageSetup&) = default;
    };

    /// `(title_block ...)`: what is written in a sheet's title block.
    struct TitleBlock {
        std::optional<std::string> title;              ///< The title.
        std::optional<std::string> date;               ///< The date, as text.
        std::optional<std::string> revision;           ///< The revision.
        std::optional<std::string> company;            ///< The company.
        std::map<std::int64_t, std::string> comments;  ///< Index 1..9 -> text.
        Extra extra;                                   ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const TitleBlock&, const TitleBlock&) = default;
    };

    /// `(margins LEFT TOP RIGHT BOTTOM)`
    struct Margins {
        double left = 0.0;    ///< The left margin.
        double top = 0.0;     ///< The top margin.
        double right = 0.0;   ///< The right margin.
        double bottom = 0.0;  ///< The bottom margin.

        friend bool operator==(const Margins&, const Margins&) = default;
    };

    /// `(span COLUMNS ROWS)`
    struct CellSpan {
        std::int64_t columns = 1;  ///< How many columns it spans.
        std::int64_t rows = 1;     ///< How many rows it spans.

        friend bool operator==(const CellSpan&, const CellSpan&) = default;
    };

    /// `(border (external yes|no) (header yes|no) [(stroke ...)])`
    struct TableBorder {
        std::optional<bool> external;  ///< Whether the line around the table is drawn.
        std::optional<bool> header;    ///< Whether the line below its first row is drawn.
        std::optional<Stroke> stroke;  ///< How they are drawn.
        Extra extra;                   ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const TableBorder&, const TableBorder&) = default;
    };

    /// `(separators (rows yes|no) (cols yes|no) [(stroke ...)])`
    struct TableSeparators {
        std::optional<bool> rows;      ///< Whether lines between rows are drawn.
        std::optional<bool> cols;      ///< Whether lines between columns are drawn.
        std::optional<Stroke> stroke;  ///< How they are drawn.
        Extra extra;                   ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const TableSeparators&, const TableSeparators&) = default;
    };

    /// What an end of a line is drawn with.
    enum class LineEndingStyle {
        Arrow,      ///< `arrow`: an arrowhead.
        Circle,     ///< `circle`.
        Square,     ///< `square`.
        ArrowOpen,  ///< `arrow_open`: an arrowhead of two strokes.
        None        ///< `none`.
    };

    /// `(start_shape|end_shape STYLE [(length L)] [(width W)] [(stroke ...)])`
    struct LineEnding {
        LineEndingStyle style = LineEndingStyle::None;  ///< What it is drawn with.
        std::optional<double> length;                   ///< How long it is.
        std::optional<double> width;                    ///< How wide it is.
        std::optional<Stroke> stroke;                   ///< How its outline is drawn.
        Extra extra;                                    ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const LineEnding&, const LineEnding&) = default;
    };

    /// `(field (name STRING) (value STRING))` inside a variant (of a footprint, or
    /// of a schematic symbol or sheet instance).
    struct VariantField {
        std::string name;   ///< The field's name.
        std::string value;  ///< The value it has in the variant.
        Extra extra;        ///< What else it holds: comments, and members this library does not type.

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
        geo::Line2d line;                 ///< The segment's ends.
        std::optional<double> lineWidth;  ///< How wide it is drawn.

        friend bool operator==(const Line&, const Line&) = default;
    };

    /// An axis-aligned rectangle drawn with a line width.
    struct Rectangle {
        geo::Box2d box;                   ///< Its corners.
        std::optional<double> lineWidth;  ///< How wide its outline is drawn.

        friend bool operator==(const Rectangle&, const Rectangle&) = default;
    };

    /// Filled contours with an optional outline.  Each contour's points are
    /// relative to the placement's position, rotated about it by its angle.
    struct Polygon {
        std::optional<geo::RigidTransform> placement;  ///< Where its contours are placed.
        /// The outline width.
        std::optional<double> lineWidth;
        std::vector<geo::Polygon2d> contours;  ///< Its contours, each closed.

        friend bool operator==(const Polygon&, const Polygon&) = default;
    };

    /// An embedded image.  `data` holds the encoded image bytes, whichever
    /// encoding they use (a PNG, or a JPEG).
    struct Bitmap {
        std::optional<Vector2d> position;  ///< Where its centre is.
        std::optional<double> scale;       ///< How much it is scaled.
        std::vector<std::uint8_t> data;    ///< The image file's bytes.

        friend bool operator==(const Bitmap&, const Bitmap&) = default;
    };

}  // namespace qicad
