/// @file
/// Graphic shapes of schematics and library symbols, and their fills and line
/// endings.  The conventions of Schematic.hpp apply.
#pragma once

#include <optional>
#include <variant>

#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Geometry/Arc.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Bezier.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/Circle.hpp"
#include "QiCad/Geometry/Ellipse.hpp"
#include "QiCad/Geometry/EllipseArc.hpp"
#include "QiCad/Geometry/RoundBox.hpp"
#include "QiCad/PositionedItem.hpp"

namespace qicad::schematic {

    /// How a shape is filled.
    enum class FillType {
        None,          ///< `none`.
        Outline,       ///< `outline`: in the outline's colour.
        Background,    ///< `background`: in the colour of symbols' bodies.
        Color,         ///< `color`: in the fill's own colour.
        Hatch,         ///< `hatch`: lines one way.
        ReverseHatch,  ///< `reverse_hatch`: lines the other way.
        CrossHatch     ///< `cross_hatch`: lines both ways.
    };

    /// `(fill [(type TYPE)] [(color R G B A)])`.  A missing type means none.
    struct Fill {
        std::optional<FillType> type;  ///< How it is filled.
        std::optional<Color4f> color;  ///< The colour it is filled with.
        Extra extra;                   ///< What else it holds: comments, and members this library does not type.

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
    using GraphicShape = std::variant<geo::BRep2d, geo::Arc2d, geo::Circle2d, geo::Box2d, geo::RoundBox2d, geo::Bezier2d,
                                      geo::Ellipse2d, geo::EllipseArc2d>;

    /// A graphic shape.  Its coordinates are in its own frame, which a file
    /// read places at the origin.
    struct ShapeItem : qicad::PositionedItem {
    public:
        /// An empty shape at `position`.
        explicit ShapeItem(const geo::RigidTransform& position = {})
        : PositionedItem(position)
        {}

        GraphicShape shape;  ///< What it is: a line, an arc, a polygon and so on, in its own frame.
        /// `(SHAPE private ...)`: library-internal artwork (symbol libraries).
        bool isPrivate = false;
        std::optional<Stroke> stroke;          ///< How its outline is drawn.
        std::optional<Fill> fill;              ///< How it is filled.
        std::optional<LineEnding> startShape;  ///< What its start is drawn with.
        std::optional<LineEnding> endShape;    ///< What its end is drawn with.
        CustomProperties customProperties;     ///< Its `custom_property` records.

        friend bool operator==(const ShapeItem&, const ShapeItem&) = default;

    private:
        /// The smallest axis-aligned box containing the shape, widened on every
        /// side by half the stroke width.  Arcs, curves, ellipses and elliptical
        /// arcs are bounded exactly.
        [[nodiscard]] Result<geo::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

}  // namespace qicad::schematic
