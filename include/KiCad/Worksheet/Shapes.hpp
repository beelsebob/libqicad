// Worksheet lines, rectangles, polygons and bitmaps.  The conventions of
// Worksheet.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "KiCad/Drawing.hpp"
#include "KiCad/Worksheet/Coordinate.hpp"
#include "KiCad/Worksheet/ItemBase.hpp"

namespace kicad::worksheet {

    /// `(line ...)`: one segment from start to end.  Strict writing requires
    /// start and end; reading accepts them omitted (meaning 0 0 rbcorner).
    struct Line : ItemBase {
        std::optional<Coordinate> start;
        std::optional<Coordinate> end;
        /// `(linewidth W)`: absent means the setup line width.
        std::optional<double> lineWidth;

        friend bool operator==(const Line&, const Line&) = default;
    };

    /// `(rect ...)`: the axis-aligned rectangle with opposite corners start and
    /// end.  As Line.
    struct Rectangle : ItemBase {
        std::optional<Coordinate> start;
        std::optional<Coordinate> end;
        std::optional<double> lineWidth;

        friend bool operator==(const Rectangle&, const Rectangle&) = default;
    };

    /// `(polygon ...)`: filled contours with an optional outline.  Each contour
    /// is one `pts` record of points relative to `pos`, rotated about it by
    /// `rotation`.  Strict writing requires pos and at least one contour.
    struct Polygon : ItemBase {
        std::optional<Coordinate> position;
        std::optional<double> rotation;
        /// `(linewidth W)`: the outline; absent means 0 (no setup default).
        std::optional<double> lineWidth;
        std::vector<std::vector<Point2d>> contours;

        friend bool operator==(const Polygon&, const Polygon&) = default;
    };

    /// `(bitmap ...)`: an embedded image.  `data` holds the encoded image bytes,
    /// whichever encoding the file used: a PNG, or a JPEG (when built with
    /// libjpeg).  They are written unchanged, never transcoded, as quoted base64
    /// `(data ...)` chunks.  Writing refuses, in both modes, a bitmap whose data
    /// is empty or does not decode completely; strict writing also requires pos
    /// and scale.  An omitted scale means 1.  A bitmap `linewidth` is historical input with no effect: it is
    /// accepted and dropped.
    struct Bitmap : ItemBase {
        std::optional<Coordinate> position;
        std::optional<double> scale;
        std::vector<std::uint8_t> data;

        friend bool operator==(const Bitmap&, const Bitmap&) = default;
    };

}  // namespace kicad::worksheet
