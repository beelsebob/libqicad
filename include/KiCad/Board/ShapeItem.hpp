// Graphic primitives of boards (`gr_*`) and footprints (`fp_*`).  The
// conventions of Board.hpp apply.
#pragma once

#include <optional>
#include <string>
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
#include "KiCad/Geometry/Line.hpp"
#include "KiCad/Geometry/RoundBox.hpp"
#include "KiCad/PlacedItem.hpp"
#include "KiCad/Nets.hpp"

namespace kicad::board {

    enum class FillType {
        Solid,
        None,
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

    /// The geometry of a graphic primitive, by its record (`gr_*` or `fp_*`):
    ///   `line`: a Line2d from start to end
    ///   `rect`: a Box2d from start to end, or a RoundBox2d when it has a radius
    ///   `circle`: a Circle2d, its radius the distance from center to end
    ///   `arc`: an Arc2d through its start, mid and end
    ///   `poly`: a BRep2d of one closed loop, of lines and the `arc` records of
    ///     its `pts` (comments in `pts` are dropped)
    ///   `curve`: a Bezier2d
    ///   `ellipse`: an Ellipse2d, its radii the major and minor radius
    ///   `ellipse_arc`: an EllipseArc2d, swept from start_angle to end_angle
    using GraphicShape = std::variant<geometry::Line2d, geometry::Box2d, geometry::RoundBox2d, geometry::Circle2d, geometry::Arc2d, geometry::BRep2d,
                                      geometry::Bezier2d, geometry::Ellipse2d, geometry::EllipseArc2d>;

    /// A graphic primitive.
    struct ShapeItem : PlacedItem {
    public:
        explicit ShapeItem(const geometry::RigidTransform& position = {}, const std::string& layer = {})
        : PlacedItem(position, layer)
        {}

        GraphicShape shape;
        std::optional<Stroke> stroke;
        std::optional<Fill> fill;
        /// `start_shape`, `end_shape`: line endings, from board::versions::lineEndings
        /// (refused by the written format).
        std::optional<LineEnding> startShape;
        std::optional<LineEnding> endShape;
        std::optional<NetName> net;

        friend bool operator==(const ShapeItem&, const ShapeItem&) = default;
        
    private:
        /// The smallest axis-aligned box containing the shape, widened on every
        /// side by half the stroke width.  Arcs, curves, ellipses and elliptical
        /// arcs are bounded exactly.
        [[nodiscard]] Result<geometry::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

}  // namespace kicad::board
