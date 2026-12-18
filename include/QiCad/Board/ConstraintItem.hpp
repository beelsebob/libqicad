// Geometric constraints on boards and in footprints.  The conventions of
// Board.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "QiCad/Board/ParentedItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Item.hpp"

namespace qicad::board {

    enum class ConstraintType {
        Undefined,
        Coincident,
        Horizontal,
        Vertical,
        Parallel,
        Perpendicular,
        Collinear,
        Symmetric,
        EqualLength,
        EqualRadius,
        PointOnLine,
        Midpoint,
        FixedPosition,
        FixedLength,
        Concentric,
        FixedRadius,
        AngularDimension,
        Tangent,
        ArcAngle,
    };

    /// The feature of a member item a constraint binds.
    enum class ConstraintAnchor {
        Whole,
        Start,
        End,
        Mid,
        Center,
        Radius,
        Vertex,
    };

    /// `(member ITEM-UUID ANCHOR [VERTEX-INDEX])`.  The item may no longer exist
    /// (a dangling reference, kept for repair).
    struct ConstraintMember {
        Uuid item;
        ConstraintAnchor anchor = ConstraintAnchor::Whole;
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
        ConstraintType type = ConstraintType::Undefined;
        std::optional<Uuid> uuid = std::nullopt;
        std::vector<ConstraintMember> members;
        /// Millimetres for fixed lengths and radii, degrees for angles.
        std::optional<double> value;
        /// Absent means driving.
        std::optional<bool> driving;
        CustomProperties customProperties;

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
