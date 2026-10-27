// Geometric constraints on boards and in footprints.  The conventions of
// Board.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"

namespace kicad::board {

    enum class ConstraintType {
        Undefined,         ///< `undefined`, a compatibility token: not for new constraints
        Coincident,        ///< `coincident`
        Horizontal,        ///< `horizontal`
        Vertical,          ///< `vertical`
        Parallel,          ///< `parallel`
        Perpendicular,     ///< `perpendicular`
        Collinear,         ///< `collinear`
        Symmetric,         ///< `symmetric`
        EqualLength,       ///< `equal_length`
        EqualRadius,       ///< `equal_radius`
        PointOnLine,       ///< `point_on_line`
        Midpoint,          ///< `midpoint`
        FixedPosition,     ///< `fixed_position`
        FixedLength,       ///< `fixed_length`
        Concentric,        ///< `concentric`
        FixedRadius,       ///< `fixed_radius`
        AngularDimension,  ///< `angular_dimension`
        Tangent,           ///< `tangent`
        ArcAngle,          ///< `arc_angle`
    };

    /// The feature of a member item a constraint binds.
    enum class ConstraintAnchor {
        Whole,   ///< `whole`
        Start,   ///< `start`
        End,     ///< `end`
        Mid,     ///< `mid`
        Center,  ///< `center`
        Radius,  ///< `radius`
        Vertex,  ///< `vertex`, with an optional zero-based index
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
    struct ConstraintItem {
        ConstraintType type = ConstraintType::Undefined;
        std::optional<Uuid> uuid;
        std::vector<ConstraintMember> members;
        /// Millimetres for fixed lengths and radii, degrees for angles.
        std::optional<double> value;
        /// Absent means driving.
        std::optional<bool> driving;
        CustomProperties customProperties;
        Extra extra;

        friend bool operator==(const ConstraintItem&, const ConstraintItem&) = default;
    };

}  // namespace kicad::board
