// Graphic shapes of schematics and library symbols, and their fills and line
// endings.  The conventions of schematic.hpp apply.
#pragma once

#include <optional>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/drawing.hpp"

namespace kicad::schematic {

    enum class FillType {
        None,
        Outline,
        Background,
        Color,
        Hatch,
        ReverseHatch,
        CrossHatch
    };

    /// `(fill [(type TYPE)] [(color R G B A)])`.  A missing type means none.
    struct Fill {
        std::optional<FillType> type;
        std::optional<Color> color;
        Extra extra;

        friend bool operator==(const Fill&, const Fill&) = default;
    };

    enum class Shape {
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
    struct Graphic {
        Shape shape = Shape::Polyline;
        /// `(SHAPE private ...)`: library-internal artwork (symbol libraries).
        bool isPrivate = false;
        std::optional<std::vector<PathElement>> pts;
        std::optional<Point> start;
        std::optional<Point> mid;
        std::optional<Point> end;
        std::optional<Point> center;
        std::optional<double> radius;
        std::optional<double> majorRadius;
        std::optional<double> minorRadius;
        std::optional<double> rotationAngle;
        std::optional<double> startAngle;
        std::optional<double> endAngle;
        std::optional<Stroke> stroke;
        std::optional<Fill> fill;
        std::optional<LineEnding> startShape;
        std::optional<LineEnding> endShape;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        CustomProperties customProperties;
        Extra extra;

        friend bool operator==(const Graphic&, const Graphic&) = default;
    };

}  // namespace kicad::schematic
