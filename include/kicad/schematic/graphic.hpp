// Graphic shapes of schematics and library symbols, and their fills and line
// endings.  The conventions of schematic.hpp apply.
#pragma once

#include <optional>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/drawing.hpp"

namespace kicad {

    enum class SchFillType {
        None,
        Outline,
        Background,
        Color,
        Hatch,
        ReverseHatch,
        CrossHatch
    };

    /// `(fill [(type TYPE)] [(color R G B A)])`.  A missing type means none.
    struct SchFill {
        std::optional<SchFillType> type;
        std::optional<Color> color;
        Extra extra;

        friend bool operator==(const SchFill&, const SchFill&) = default;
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

    enum class SchShape {
        Polyline,
        Arc,
        Circle,
        Rectangle,
        Bezier,
        Ellipse,
        EllipseArc
    };

    /// A graphic shape.  Required members by shape:
    ///   Polyline: pts (two or more points)   Arc: start, mid, end
    ///   Circle: center, radius               Rectangle: start, end (radius optional)
    ///   Bezier: pts with exactly four points
    ///   Ellipse: center, major_radius, minor_radius, rotation_angle
    ///   EllipseArc: as Ellipse plus start_angle and end_angle
    struct SchGraphic {
        SchShape shape = SchShape::Polyline;
        /// `(SHAPE private ...)`: library-internal artwork (symbol libraries).
        bool is_private = false;
        std::optional<std::vector<PathElement>> pts;
        std::optional<Point> start;
        std::optional<Point> mid;
        std::optional<Point> end;
        std::optional<Point> center;
        std::optional<double> radius;
        std::optional<double> major_radius;
        std::optional<double> minor_radius;
        std::optional<double> rotation_angle;
        std::optional<double> start_angle;
        std::optional<double> end_angle;
        std::optional<Stroke> stroke;
        std::optional<SchFill> fill;
        std::optional<LineEnding> start_shape;
        std::optional<LineEnding> end_shape;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        CustomProperties custom_properties;
        Extra extra;

        friend bool operator==(const SchGraphic&, const SchGraphic&) = default;
    };

}  // namespace kicad
