/// @file
/// Graphic primitives of boards (`gr_*`) and footprints (`fp_*`).  The
/// conventions of Board.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <variant>

#include "QiCad/Board/ParentedItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Geometry/Arc.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Bezier.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/Circle.hpp"
#include "QiCad/Geometry/Ellipse.hpp"
#include "QiCad/Geometry/EllipseArc.hpp"
#include "QiCad/Geometry/Line.hpp"
#include "QiCad/Geometry/RoundBox.hpp"
#include "QiCad/PlacedItem.hpp"
#include "QiCad/Nets.hpp"

namespace qicad::board {

    /// How a shape is filled.
    enum class FillType {
        Solid,         ///< `yes`.
        None,          ///< `no`.
        Hatch,         ///< `hatch`: lines one way.
        ReverseHatch,  ///< `reverse_hatch`: lines the other way.
        CrossHatch,    ///< `cross_hatch`: lines both ways.
    };

    /// `(fill TYPE ...)`.  Newer fill settings are kept in `extra`.
    struct Fill {
        std::optional<FillType> type;  ///< How it is filled.
        Extra extra;                   ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const Fill&, const Fill&) = default;
    };

    /// The geometry of a graphic primitive, by its record (`gr_*` or `fp_*`):
    ///   `line`: a Line2d from start to end
    ///   `rect`: a Box2d from start to end, or a RoundBox2d when it has a radius
    ///   `circle`: a Circle2d about the local origin, its radius the distance
    ///     from center to end; the item is placed at the centre and turned
    ///     toward the end, so the end lies on the local x axis
    ///   `arc`: an Arc2d through its start, mid and end
    ///   `poly`: a BRep2d of one closed loop, of lines and the `arc` records of
    ///     its `pts` (comments in `pts` are dropped).  In memory it may have curves of
    ///     any kind: they are written, and a board's own polygons' Béziers kept,
    ///     as ZonePolygon has it
    ///   `curve`: a Bezier2d
    ///   `ellipse`: an Ellipse2d, its radii the major and minor radius
    ///   `ellipse_arc`: an EllipseArc2d, swept from start_angle to end_angle
    using GraphicShape = std::variant<geo::Line2d, geo::Box2d, geo::RoundBox2d, geo::Circle2d, geo::Arc2d, geo::BRep2d,
                                      geo::Bezier2d, geo::Ellipse2d, geo::EllipseArc2d>;

    /// A graphic primitive.
    struct ShapeItem : PlacedItem, ParentedItem {
    public:
        /// An empty shape at `position`, on `layer`.
        explicit ShapeItem(const geo::RigidTransform& position = {}, const std::string& layer = {})
        : PlacedItem(position, layer)
        {}

        GraphicShape shape;            ///< What it is: a line, an arc, a polygon and so on, in its own frame.
        std::optional<Stroke> stroke;  ///< How its outline is drawn.
        std::optional<Fill> fill;      ///< How it is filled.
        /// `start_shape`, `end_shape`: line endings, from board::versions::lineEndings
        /// (refused by the written format).
        std::optional<LineEnding> startShape;
        std::optional<LineEnding> endShape;  ///< What its end is drawn with, as `startShape`.
        std::optional<NetName> net;          ///< Its net, if any.
        /// `(layers COPPER MASK)` in place of `(layer COPPER)`: the matching side's mask layer, which
        /// this outer copper shows through.  None for the usual one layer.
        std::optional<std::string> maskLayer;
        /// `(solder_mask_margin LENGTH)`: how far its opening in the mask grows beyond its copper.
        std::optional<double> solderMaskMargin;

        /// A copy in board coordinates with no parent(), its stroke
        /// width times its footprint's mean scale, to the nanometre.  Scaled
        /// unevenly a circle becomes an ellipse, an arc an elliptical arc, and
        /// a rectangle or rounded rectangle stays one only if it stays
        /// square-cornered or circular-cornered, and else becomes a polygon.
        /// (A dashed circle's dashes then start from the ellipse's own start.)
        [[nodiscard]] ShapeItem toBoardSpace() const;

        friend bool operator==(const ShapeItem&, const ShapeItem&) = default;

        /// The placed local box, bounded on the axes; a circle's exactly,
        /// however its frame is turned.
        [[nodiscard]] Result<geo::Box2d> boundingBox(const Environment& environment) const override;
        
    private:
        /// The smallest axis-aligned box containing the shape, widened on every
        /// side by half the stroke width.  Arcs, curves, ellipses and elliptical
        /// arcs are bounded exactly.
        [[nodiscard]] Result<geo::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

}  // namespace qicad::board
