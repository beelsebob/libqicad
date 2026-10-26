// Worksheet text and its font.  The conventions of worksheet.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "kicad/drawing.hpp"
#include "kicad/worksheet/coordinate.hpp"
#include "kicad/worksheet/item_base.hpp"

namespace kicad {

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
