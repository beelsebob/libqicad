// Graphic primitives of boards (`gr_*`) and footprints (`fp_*`).  The
// conventions of board.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "kicad/board/nets.hpp"
#include "kicad/common.hpp"
#include "kicad/drawing.hpp"

namespace kicad::board {

    enum class FillType {
        Yes,  ///< Solid (also the compatibility boolean `yes`).
        No,   ///< None.
        Hatch,
        ReverseHatch,
        CrossHatch,
    };

    /// `(fill TYPE ...)`.  Newer fill settings are kept in `extra`.
    struct Fill {
        std::optional<FillType> type;
        Extra extra;

        friend bool operator==(const Fill&, const Fill&) = default;
    };

    enum class GraphicShape {
        Line,
        Rect,
        Circle,
        Arc,
        Poly,
        Curve,
        Ellipse,
        EllipseArc
    };

    /// A graphic primitive.  Required members by shape:
    ///   Line: start, end            Rect: start, end (radius optional)
    ///   Circle: center, end         Arc: start, mid, end
    ///   Poly: pts                   Curve: pts with exactly four xy points
    ///   Ellipse: center, major_radius, minor_radius, rotation_angle
    ///   EllipseArc: as Ellipse plus start_angle and end_angle
    struct Graphic {
        GraphicShape shape = GraphicShape::Line;
        std::optional<Point> start;
        std::optional<Point> mid;
        std::optional<Point> end;
        std::optional<Point> center;
        std::optional<double> radius;
        std::optional<std::vector<PathElement>> pts;
        std::optional<double> major_radius;
        std::optional<double> minor_radius;
        std::optional<double> rotation_angle;
        std::optional<double> start_angle;
        std::optional<double> end_angle;
        std::optional<std::string> layer;
        std::optional<Stroke> stroke;
        std::optional<Fill> fill;
        /// `start_shape`, `end_shape`: line endings, from board::versions::line_endings
        /// (refused by the written format).
        std::optional<LineEnding> start_shape;
        std::optional<LineEnding> end_shape;
        std::optional<NetRef> net;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        Extra extra;

        friend bool operator==(const Graphic&, const Graphic&) = default;
    };

}  // namespace kicad::board
