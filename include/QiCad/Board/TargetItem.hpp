/// @file
/// Alignment targets.  The conventions of Board.hpp apply.
#pragma once

#include <optional>
#include <string>

#include "QiCad/Board/ParentedItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/PlacedItem.hpp"

namespace qicad::board {

    /// The shape an alignment target is drawn in.
    enum class TargetShape {
        Plus,  ///< `plus`: an upright cross.
        X,     ///< `x`: a diagonal cross.
    };

    /// `(target plus|x (at X Y) (size S) (width W) (layer L) (uuid U))`: a
    /// layer-alignment target, a construction aid that is not copper.
    struct TargetItem : PlacedItem, ParentedItem {
    public:
        /// A target centred on `position`, on `layer`.
        explicit TargetItem(const geo::RigidTransform& position = {}, const std::string& layer = {})
        : PlacedItem(position, layer)
        {}

        TargetShape shape = TargetShape::Plus;  ///< The shape it is drawn in.
        std::optional<double> size;             ///< How large it is.
        std::optional<double> width;            ///< The width of its lines.

        /// A copy in board coordinates with no parent(): itself, as it is
        /// only ever a top-level item.
        [[nodiscard]] TargetItem toBoardSpace() const { return *this; }

        friend bool operator==(const TargetItem&, const TargetItem&) = default;
    private:
        /// The square of side `size` centred on the position, widened on every
        /// side by half the line width.
        [[nodiscard]] Result<geo::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

}  // namespace qicad::board
