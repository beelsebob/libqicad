/// @file
/// Internal: stroke centre lines held in a font's OpenType SVG table, as
/// Tools/GenerateDefaultFont.py writes them.
#pragma once

#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "QiCad/Geometry/BRep.hpp"

namespace qicad::detail::svg {

    /// SVG path data (the `d` attribute) as runs of edges, in its own
    /// coordinates: one run per subpath, closed ones ending where they start.
    /// A subpath that draws nothing but returns to its start (`M x y Z`, or a
    /// line of no length) is a single line of no length, a dot when stroked;
    /// a lone moveto is dropped.  Elliptical arcs and malformed data give
    /// nothing.
    [[nodiscard]] std::optional<std::vector<geo::BRep2d::Loop>> parsePath(std::string_view d);

    /// A glyph drawn as strokes: its centre lines, in font units with y up
    /// and the glyph's origin at the origin, and the width they are drawn
    /// with in the table.
    struct CentreLines {
        std::vector<geo::BRep2d::Loop> paths;
        double width = 0.0;
    };

    /// The centre lines of glyph `glyph` in the SVG table `table` (the bytes
    /// of an OpenType `SVG ` table): the paths of the element with id
    /// `glyphN` and its descendants, when every one of them is drawn with no
    /// fill, a stroke and one stroke width, and none is transformed.  Nothing
    /// when the glyph has no document, its document is compressed or cannot
    /// be read, or it is drawn some other way (filled, as in colour fonts).
    [[nodiscard]] std::optional<CentreLines> centreLines(std::span<const unsigned char> table, unsigned glyph);

}  // namespace qicad::detail::svg
