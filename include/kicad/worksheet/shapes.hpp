// Worksheet lines, rectangles, polygons and bitmaps.  The conventions of
// worksheet.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "kicad/drawing.hpp"
#include "kicad/worksheet/coordinate.hpp"
#include "kicad/worksheet/item_base.hpp"

namespace kicad {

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

}  // namespace kicad
