// Alignment targets.  The conventions of Board.hpp apply.
#pragma once

#include <optional>
#include <string>

#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/PlacedItem.hpp"

namespace kicad::board {

    enum class TargetShape {
        Plus,
        X,
    };

    /// `(target plus|x (at X Y) (size S) (width W) (layer L) (uuid U))`: a
    /// layer-alignment target, a construction aid that is not copper.
    struct TargetItem : PlacedItem {
    public:
        explicit TargetItem(const geometry::RigidTransform& position = {}, const std::string& layer = {})
        : PlacedItem(position, layer)
        {}

        TargetShape shape = TargetShape::Plus;
        std::optional<double> size;
        std::optional<double> width;

        friend bool operator==(const TargetItem&, const TargetItem&) = default;
    private:
        /// The square of side `size` centred on the position, widened on every
        /// side by half the line width.
        [[nodiscard]] Result<geometry::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

}  // namespace kicad::board
