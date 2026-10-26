// Data model of the KiCad worksheet (drawing sheet) file (`*.kicad_wks`): the
// page border, title-block graphics, text and logos drawn around schematics
// and boards.  It does not define the paper size: the consuming document
// supplies it, and the title-block values its text refers to.
//
// Conventions:
//  * Distances, coordinates, text sizes, margins and widths are millimetres;
//    angles are degrees.  X increases to the right and Y downward.
//  * Items keep their drawing order.  An unknown root child (read leniently)
//    is kept verbatim among the items; an unknown member of a typed item or
//    of the setup is kept in its `extra`.  Kept material is written back
//    as it is by lenient writing and refused by strict writing.
//  * Comments in the source text are not worksheet data: they are dropped
//    when reading and never written.
//  * A member given more than once is compatibility input: the last value
//    wins (font and justification records, and setup records anywhere in the
//    root, are applied in order on top of each other).
//  * Legacy input (the `page_layout` root, read as version 0, and the
//    `drawing_sheet` root) is converted: text older than
//    wks_versions::first_versioned has its paired-tilde overbars and percent
//    substitutions converted, and hexadecimal `pngdata` bitmaps are decoded.
//    Writing always produces the current `kicad_wks` form.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/drawing.hpp"
#include "kicad/sexpr.hpp"

namespace kicad {

    /// Format versions of the worksheet file.
    namespace wks_versions {
        inline constexpr std::int64_t first_versioned = 20210606;  ///< `kicad_wks`; percent substitutions before this
        inline constexpr std::int64_t font_face = 20220228;        ///< Named font faces
        inline constexpr std::int64_t base64_bitmaps = 20230607;   ///< `(data BASE64...)` bitmaps; `pngdata` before this
        inline constexpr std::int64_t current = 20231118;          ///< `generator_version`; the version written
    }  // namespace wks_versions

    /// The root record a worksheet was read from.  Writing always uses KicadWks.
    enum class WorksheetRoot {
        KicadWks,      ///< `kicad_wks`
        DrawingSheet,  ///< `drawing_sheet`: legacy versioned spelling
        PageLayout,    ///< `page_layout`: legacy unversioned worksheet (version 0)
    };

    /// The page-margin corner a coordinate is measured from.
    enum class WorksheetAnchor {
        RightBottom,  ///< `rbcorner`, the default
        RightTop,     ///< `rtcorner`
        LeftBottom,   ///< `lbcorner`
        LeftTop,      ///< `ltcorner`
    };

    [[nodiscard]] std::string_view to_string(WorksheetAnchor anchor) noexcept;

    /// `(start|end|pos X Y [ANCHOR])`: a distance from the anchor corner of the
    /// usable page rectangle toward the opposite corner.  The default anchor is
    /// not written.  A coordinate an item omits is (0 0 rbcorner).
    struct WorksheetCoordinate {
        double x = 0.0;
        double y = 0.0;
        WorksheetAnchor anchor = WorksheetAnchor::RightBottom;

        friend bool operator==(const WorksheetCoordinate&, const WorksheetCoordinate&) = default;
    };

    /// `(option page1only|notonpage1)`.
    enum class WorksheetPages {
        FirstOnly,    ///< `page1only`
        AllButFirst,  ///< `notonpage1`
    };

    [[nodiscard]] std::string_view to_string(WorksheetPages pages) noexcept;

    /// The members shared by every item kind.
    struct WorksheetItemBase {
        /// `(name TEXT)`: editor-only object name.  Always written; empty is valid.
        std::string name;
        /// `(comment TEXT)`: editor-only annotation, never displayed.
        std::optional<std::string> comment;
        /// `(option ...)`: absent means every page.  When a file has several, the
        /// last one is kept.
        std::optional<WorksheetPages> pages;
        /// `(repeat COUNT)`: 1 through 100; absent means 1.  Lenient reading
        /// clamps a value outside that range; strict reading and writing refuse
        /// it.
        std::optional<std::int64_t> repeat;
        /// `(incrx DISTANCE)`, `(incry DISTANCE)`: the offset of each repeated
        /// copy from the one before; absent means 0.
        std::optional<double> increment_x;
        std::optional<double> increment_y;
        /// Members that could not be interpreted (lenient reading only).
        Extra extra;

        friend bool operator==(const WorksheetItemBase&, const WorksheetItemBase&) = default;
    };

    /// `(line ...)`: one segment from start to end.  Strict writing requires
    /// start and end; reading accepts them omitted (meaning 0 0 rbcorner).
    struct WorksheetLine : WorksheetItemBase {
        std::optional<WorksheetCoordinate> start;
        std::optional<WorksheetCoordinate> end;
        /// `(linewidth W)`: absent means the setup line width.
        std::optional<double> line_width;

        friend bool operator==(const WorksheetLine&, const WorksheetLine&) = default;
    };

    /// `(rect ...)`: the axis-aligned rectangle with opposite corners start and
    /// end.  As WorksheetLine.
    struct WorksheetRect : WorksheetItemBase {
        std::optional<WorksheetCoordinate> start;
        std::optional<WorksheetCoordinate> end;
        std::optional<double> line_width;

        friend bool operator==(const WorksheetRect&, const WorksheetRect&) = default;
    };

    /// `(font ...)` of a text item.  Absent members fall back to the setup.
    struct WorksheetFont {
        std::optional<std::string> face;   ///< `(face TEXT)`
        std::optional<Size> size;          ///< `(size WIDTH HEIGHT)`; else setup text size
        std::optional<double> line_width;  ///< `(linewidth W)`; else setup text line width
        bool bold = false;                 ///< bare `bold` flag
        bool italic = false;               ///< bare `italic` flag
        std::optional<Color> color;        ///< `(color R G B A)`: 0..255 and opacity 0..1
        Extra extra;

        /// True when nothing is set (no `font` list is written).
        [[nodiscard]] bool empty() const noexcept { return !face && !size && !line_width && !bold && !italic && !color && extra.empty(); }

        friend bool operator==(const WorksheetFont&, const WorksheetFont&) = default;
    };

    /// `(tbtext TEXT ...)`.  Text holds `${VARIABLE}` references (ISSUE_DATE,
    /// REVISION, TITLE, COMMENT1..COMMENT9, #, ##, ...) which the consuming
    /// document expands; they are kept as written.
    struct WorksheetText : WorksheetItemBase {
        std::string text;
        /// Strict writing requires it; reading accepts it omitted.
        std::optional<WorksheetCoordinate> pos;
        WorksheetFont font;
        /// `(justify ...)`, resolved: the default is left and vertically centred,
        /// and only the members differing from it are written.
        HorizontalJustify horizontal = HorizontalJustify::Left;
        VerticalJustify vertical = VerticalJustify::Center;
        /// `(rotate ANGLE)`: clockwise on the displayed page.
        std::optional<double> rotation;
        /// `(maxlen D)`, `(maxheight D)`: nonzero limits the text is shrunk to fit.
        std::optional<double> max_length;
        std::optional<double> max_height;
        /// `(incrlabel N)`: added to the final number or letter of each repeat;
        /// absent means 1.
        std::optional<std::int64_t> increment_label;

        friend bool operator==(const WorksheetText&, const WorksheetText&) = default;
    };

    /// `(polygon ...)`: filled contours with an optional outline.  Each contour
    /// is one `pts` record of points relative to `pos`, rotated about it by
    /// `rotation`.  Strict writing requires pos and at least one contour.
    struct WorksheetPolygon : WorksheetItemBase {
        std::optional<WorksheetCoordinate> pos;
        std::optional<double> rotation;
        /// `(linewidth W)`: the outline; absent means 0 (no setup default).
        std::optional<double> line_width;
        std::vector<std::vector<Point>> contours;

        friend bool operator==(const WorksheetPolygon&, const WorksheetPolygon&) = default;
    };

    /// `(bitmap ...)`: an embedded image.  `data` holds the encoded image bytes,
    /// whichever encoding the file used: a PNG, or a JPEG (when built with
    /// libjpeg).  They are written unchanged, never transcoded, as quoted base64
    /// `(data ...)` chunks.  Writing refuses, in both modes, a bitmap whose data
    /// is empty or does not decode completely; strict writing also requires pos
    /// and scale.  An omitted scale means 1.  A bitmap `linewidth` is historical input with no effect: it is
    /// accepted and dropped.
    struct WorksheetBitmap : WorksheetItemBase {
        std::optional<WorksheetCoordinate> pos;
        std::optional<double> scale;
        std::vector<std::uint8_t> data;

        friend bool operator==(const WorksheetBitmap&, const WorksheetBitmap&) = default;
    };

    /// A typed item, or (when read leniently) an unknown root child kept as it is.
    using WorksheetItem = std::variant<WorksheetLine, WorksheetRect, WorksheetPolygon, WorksheetBitmap, WorksheetText, sexpr::Node>;

    /// `(setup ...)`: defaults and page margins.  Members missing from a file
    /// take these defaults; all seven are always written, in one setup record.
    struct WorksheetSetup {
        Size text_size{1.5, 1.5};      ///< `(textsize WIDTH HEIGHT)`
        double line_width = 0.0;       ///< `(linewidth W)`: lines and rectangles
        double text_line_width = 0.0;  ///< `(textlinewidth W)`: text strokes
        double left_margin = 10.0;
        double right_margin = 10.0;
        double top_margin = 10.0;
        double bottom_margin = 10.0;
        Extra extra;

        friend bool operator==(const WorksheetSetup&, const WorksheetSetup&) = default;
    };

    /// A whole `.kicad_wks` document.
    struct Worksheet {
        /// The root it was read from (always written as `kicad_wks`).
        WorksheetRoot root = WorksheetRoot::KicadWks;
        /// The declared version (0 for `page_layout`); always written as
        /// wks_versions::current.
        std::int64_t version = wks_versions::current;
        /// The producer recorded in the file read.  A writer must identify
        /// itself, so "kicad_rw" and this library's version are always written.
        std::optional<std::string> generator;
        std::optional<std::string> generator_version;
        WorksheetSetup setup;
        std::vector<WorksheetItem> items;

        /// An empty worksheet with the default setup.
        [[nodiscard]] static Worksheet make_new();

        friend bool operator==(const Worksheet&, const Worksheet&) = default;
    };

    // ---------------------------------------------------------------------------
    // Geometry and text helpers
    // ---------------------------------------------------------------------------

    /// Where a coordinate lies on a page of the given physical size, for the
    /// repeated copy `copy` (0 is the stored position): copy i is first moved by
    /// i times (increment_x, increment_y), then resolved against the usable
    /// rectangle the setup margins leave.
    [[nodiscard]] Point resolve_worksheet_coordinate(const WorksheetCoordinate& coordinate, const WorksheetSetup& setup, const Size& page,
                                                     std::int64_t copy = 0, double increment_x = 0.0, double increment_y = 0.0);

    /// Text from before 20210606 converted to the current notation.  First the
    /// paired-tilde overbars: `~` toggles an overbar and `~~` is a literal tilde;
    /// an open overbar ends before a space, `}` or `)`, or at the end, and is
    /// written `~{TEXT}`.  Text that is exactly `~`, or already contains `~{`, is
    /// left alone.  Then the percent substitutions become `${VARIABLE}`
    /// references: %D ISSUE_DATE, %R REVISION, %K KICAD_VERSION, %Z PAPER, %S #,
    /// %N ##, %F FILENAME, %L LAYER, %P SHEETPATH, %Y COMPANY, %T TITLE,
    /// %C0..%C8 COMMENT1..COMMENT9, and %% a percent sign.  Any other percent
    /// sequence is consumed: `%` with the character after it (`%C` with the
    /// character after that too, so `%C9` and `%Cx` are dropped), or a final lone
    /// `%`.
    [[nodiscard]] std::string convert_legacy_worksheet_text(std::string_view text);

}  // namespace kicad
