// Graphic primitives of boards (`gr_*`) and footprints (`fp_*`).  The
// conventions of Board.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "KiCad/Board/Nets.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/Item.hpp"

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
        Rectangle,
        Circle,
        Arc,
        Polygon,
        Curve,
        Ellipse,
        EllipseArc
    };

    /// A graphic primitive.  Required members by shape:
    ///   Line: start, end            Rectangle: start, end (radius optional)
    ///   Circle: center, end         Arc: start, mid, end
    ///   Polygon: pts                   Curve: pts with exactly four xy points
    ///   Ellipse: center, major_radius, minor_radius, rotation_angle
    ///   EllipseArc: as Ellipse plus start_angle and end_angle
    struct GraphicItem : kicad::Item {
        GraphicShape shape = GraphicShape::Line;
        std::optional<Point2d> start;
        std::optional<Point2d> mid;
        std::optional<Point2d> end;
        std::optional<Point2d> center;
        std::optional<double> radius;
        std::vector<PathElement> points;
        std::optional<double> majorRadius;
        std::optional<double> minorRadius;
        std::optional<Angled> rotationAngle;
        std::optional<Angled> startAngle;
        std::optional<Angled> endAngle;
        std::optional<std::string> layer;
        std::optional<Stroke> stroke;
        std::optional<Fill> fill;
        /// `start_shape`, `end_shape`: line endings, from board::versions::lineEndings
        /// (refused by the written format).
        std::optional<LineEnding> startShape;
        std::optional<LineEnding> endShape;
        std::optional<NetReference> net;
        std::optional<Uuid> uuid;
        std::optional<bool> locked;
        Extra extra;

        /// The smallest axis-aligned box containing the shape, widened on every
        /// side by half the stroke width.  Arcs, curves, ellipses and elliptical
        /// arcs are bounded exactly.  A missing point is taken as the origin.
        [[nodiscard]] Result<geometry::Box2d> boundingBox(const Environment& environment) const override;
        [[nodiscard]] bool hitTest(const Environment& environment, const Point2d& point) const override;

        friend bool operator==(const GraphicItem&, const GraphicItem&) = default;
    };

}  // namespace kicad::board
