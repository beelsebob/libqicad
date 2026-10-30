// Graphic shapes of schematics and library symbols, and their fills and line
// endings.  The conventions of Schematic.hpp apply.
#pragma once

#include <optional>
#include <variant>

#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/Geometry/Arc.hpp"
#include "KiCad/Geometry/BRep.hpp"
#include "KiCad/Geometry/Bezier.hpp"
#include "KiCad/Geometry/Box.hpp"
#include "KiCad/Geometry/Circle.hpp"
#include "KiCad/Geometry/Ellipse.hpp"
#include "KiCad/Geometry/EllipseArc.hpp"
#include "KiCad/Geometry/RoundBox.hpp"
#include "KiCad/PositionedItem.hpp"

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
        std::optional<Color4f> color;
        Extra extra;

        friend bool operator==(const Fill&, const Fill&) = default;
    };

    /// The geometry of a graphic shape, by its record:
    ///   `polyline`: a BRep2d of one loop, open unless the points close it, of
    ///     lines and the `arc` records of its `pts` (comments in `pts` are dropped)
    ///   `arc`: an Arc2d through its start, mid and end
    ///   `circle`: a Circle2d
    ///   `rectangle`: a Box2d from start to end, or a RoundBox2d when it has a radius
    ///   `bezier`: a Bezier2d
    ///   `ellipse`: an Ellipse2d, its radii the major and minor radius
    ///   `ellipse_arc`: an EllipseArc2d, swept from start_angle to end_angle
    using GraphicShape = std::variant<geometry::BRep2d, geometry::Arc2d, geometry::Circle2d, geometry::Box2d, geometry::RoundBox2d, geometry::Bezier2d,
                                      geometry::Ellipse2d, geometry::EllipseArc2d>;

    /// A graphic shape.  Its coordinates are in its own frame, which a file
    /// read places at the origin.
    struct ShapeItem : kicad::PositionedItem {
    public:
        explicit ShapeItem(const geometry::RigidTransform& position = {})
        : PositionedItem(position)
        {}

        GraphicShape shape;
        /// `(SHAPE private ...)`: library-internal artwork (symbol libraries).
        bool isPrivate = false;
        std::optional<Stroke> stroke;
        std::optional<Fill> fill;
        std::optional<LineEnding> startShape;
        std::optional<LineEnding> endShape;
        CustomProperties customProperties;

        friend bool operator==(const ShapeItem&, const ShapeItem&) = default;

    private:
        /// The smallest axis-aligned box containing the shape, widened on every
        /// side by half the stroke width.  Arcs, curves, ellipses and elliptical
        /// arcs are bounded exactly.
        [[nodiscard]] Result<geometry::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

}  // namespace kicad::schematic
