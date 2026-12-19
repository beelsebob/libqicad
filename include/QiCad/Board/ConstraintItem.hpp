/// @file
/// Geometric constraints on boards and in footprints.  The conventions of
/// Board.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "QiCad/Board/ParentedItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Item.hpp"

namespace qicad::board {

    /// What a constraint holds its members to.
    enum class ConstraintType {
        Undefined,         ///< `undefined`: none yet.
        Coincident,        ///< `coincident`: two points are one.
        Horizontal,        ///< `horizontal`: a line is horizontal.
        Vertical,          ///< `vertical`: a line is vertical.
        Parallel,          ///< `parallel`: two lines are parallel.
        Perpendicular,     ///< `perpendicular`: two lines are at right angles.
        Collinear,         ///< `collinear`: two lines are on one line.
        Symmetric,         ///< `symmetric`: two points mirror each other.
        EqualLength,       ///< `equal_length`: two lines are of one length.
        EqualRadius,       ///< `equal_radius`: two arcs or circles are of one radius.
        PointOnLine,       ///< `point_on_line`: a point is on a line.
        Midpoint,          ///< `midpoint`: a point is the middle of a line.
        FixedPosition,     ///< `fixed_position`: a point stays where it is.
        FixedLength,       ///< `fixed_length`: a line is of a length given.
        Concentric,        ///< `concentric`: two arcs or circles have one centre.
        FixedRadius,       ///< `fixed_radius`: an arc or circle is of a radius given.
        AngularDimension,  ///< `angular_dimension`: two lines are at an angle given.
        Tangent,           ///< `tangent`: two curves touch without crossing.
        ArcAngle,          ///< `arc_angle`: an arc sweeps an angle given.
    };

    /// The feature of a member item a constraint binds.
    enum class ConstraintAnchor {
        Whole,   ///< The item as a whole.
        Start,   ///< Its start.
        End,     ///< Its end.
        Mid,     ///< Its middle.
        Center,  ///< Its centre.
        Radius,  ///< Its radius.
        Vertex,  ///< One of its vertices.
    };

    /// `(member ITEM-UUID ANCHOR [VERTEX-INDEX])`.  The item may no longer exist
    /// (a dangling reference, kept for repair).
    struct ConstraintMember {
        Uuid item;                                          ///< The UUID of the item.
        ConstraintAnchor anchor = ConstraintAnchor::Whole;  ///< The feature of it that is bound.
        /// Only for ConstraintAnchor::Vertex.
        std::optional<std::int64_t> vertexIndex;

        friend bool operator==(const ConstraintMember&, const ConstraintMember&) = default;
    };

    /// `(constraint (type TYPE) (uuid U) (members (member ...)...) [(value V)]
    /// [(driving B)] [(custom_property ...)]...)`, from
    /// board::versions::constraints: an editing relationship between features
    /// of other items, with no geometry of its own.  In a footprint its members
    /// are that footprint's own children.  Member order is kept.
    struct ConstraintItem : qicad::Item, ParentedItem {
        ConstraintType type = ConstraintType::Undefined;  ///< What it holds its members to.
        std::optional<Uuid> uuid = std::nullopt;          ///< Its UUID, if it has one.
        std::vector<ConstraintMember> members;            ///< The features it binds, in the file's order.
        /// Millimetres for fixed lengths and radii, degrees for angles.
        std::optional<double> value;
        /// Absent means driving.
        std::optional<bool> driving;
        CustomProperties customProperties;  ///< Its `custom_property` records.

        /// The empty box at the origin: a constraint has no geometry.
        [[nodiscard]] Result<geo::Box2d> boundingBox(const Environment& environment) const override;
        [[nodiscard]] Result<geo::OrientedBox2d> orientedBoundingBox(const Environment& environment) const override;
        /// False: a constraint has no geometry.
        [[nodiscard]] bool hitTest(const Environment& environment, const Point3d& point) const override;

        /// A copy in board coordinates with no parent().  It has no
        /// geometry, so nothing else changes, its `value` included.
        [[nodiscard]] ConstraintItem toBoardSpace() const;

        friend bool operator==(const ConstraintItem&, const ConstraintItem&) = default;
    };

}  // namespace qicad::board
