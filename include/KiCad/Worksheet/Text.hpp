// Worksheet text and its font.  The conventions of Worksheet.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "KiCad/Drawing.hpp"
#include "KiCad/Worksheet/Coordinate.hpp"
#include "KiCad/Worksheet/ItemBase.hpp"

namespace kicad::worksheet {

    /// `(font ...)` of a text item.  Absent members fall back to the setup.
    struct Font {
        std::optional<std::string> face;  ///< `(face TEXT)`
        std::optional<Vector2d> size;     ///< `(size WIDTH HEIGHT)`; else setup text size
        std::optional<double> lineWidth;  ///< `(linewidth W)`; else setup text line width
        bool bold = false;                ///< bare `bold` flag
        bool italic = false;              ///< bare `italic` flag
        std::optional<Color4f> color;     ///< `(color R G B A)`: 0..255 and opacity 0..1
        Extra extra;

        /// True when nothing is set (no `font` list is written).
        [[nodiscard]] bool empty() const noexcept { return !face && !size && !lineWidth && !bold && !italic && !color && extra.empty(); }

        friend bool operator==(const Font&, const Font&) = default;
    };

    /// `(tbtext TEXT ...)`.  Text holds `${VARIABLE}` references (ISSUE_DATE,
    /// REVISION, TITLE, COMMENT1..COMMENT9, #, ##, ...) which the consuming
    /// document expands; they are kept as written.
    struct Text : ItemBase {
        std::string text;
        /// Strict writing requires it; reading accepts it omitted.
        std::optional<Coordinate> position;
        Font font;
        /// `(justify ...)`, resolved: the default is left and vertically centred,
        /// and only the members differing from it are written.
        HorizontalJustification horizontal = HorizontalJustification::Left;
        VerticalJustification vertical = VerticalJustification::Center;
        /// `(rotate ANGLE)`: clockwise on the displayed page.
        std::optional<double> rotation;
        /// `(maxlen D)`, `(maxheight D)`: nonzero limits the text is shrunk to fit.
        std::optional<double> maxLength;
        std::optional<double> maxHeight;
        /// `(incrlabel N)`: added to the final number or letter of each repeat;
        /// absent means 1.
        std::optional<std::int64_t> incrementLabel;

        friend bool operator==(const Text&, const Text&) = default;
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
    [[nodiscard]] std::string convertLegacyText(std::string_view text);

}  // namespace kicad::worksheet
