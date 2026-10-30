// An item with a position of its own: its geometry is held in a local frame
// that the position places on the document.
#pragma once

#include <optional>

#include "KiCad/Geometry/Matrix.hpp"
#include "KiCad/Geometry/RigidTransform.hpp"
#include "KiCad/Geometry/Transform.hpp"
#include "KiCad/Item.hpp"

namespace kicad {

    /// An item whose geometry is in its own frame, placed by `position()`.
    /// Derived items give their box and hit test in that frame; this class
    /// places them.
    class PositionedItem : public Item {
    public:
        /// The local box placed by the position, bounded on the axes.
        [[nodiscard]] Result<geometry::Box2d> boundingBox(const Environment& environment) const override {
            return orientedBoundingBox(environment).transform([](const geometry::OrientedBox2d& box) { return box.boundingBox(); });
        }

        [[nodiscard]] Result<geometry::OrientedBox2d> orientedBoundingBox(const Environment& environment) const override {
            return _localBoundingBox(environment).transform([this](const geometry::Box2d& box) { return box.transformed(_transform); });
        }

        /// `point` taken into the local frame by the inverse matrix and tested
        /// there.
        [[nodiscard]] bool hitTest(const Environment& environment, const Point3d& point) const override {
            return _localHitTest(environment, _inverseTransform * point);
        }

        [[nodiscard]] bool& locked() { return _locked; }

        [[nodiscard]] bool locked() const { return _locked; }

        [[nodiscard]] const geometry::RigidTransform& position() const { return _position; }

        void setPosition(const geometry::RigidTransform& newPosition) {
            _position = newPosition;
            _transform = _position.matrix();
            _inverseTransform = _position.inverseMatrix();
        }

        [[nodiscard]] std::optional<Uuid>& uuid() { return _uuid; }

        [[nodiscard]] const std::optional<Uuid>& uuid() const { return _uuid; }

        /// The cached matrices follow the position, so are not compared.
        friend bool operator==(const PositionedItem& a, const PositionedItem& b) {
            return static_cast<const Item&>(a) == static_cast<const Item&>(b) && a._locked == b._locked && a._position == b._position &&
                   a._uuid == b._uuid;
        }

    protected:
        explicit PositionedItem(const geometry::RigidTransform& position = {})
        : _position(position)
        , _transform(position.matrix())
        , _inverseTransform(position.inverseMatrix())
        {}

        /// The item's box in its own frame.
        [[nodiscard]] virtual Result<geometry::Box2d> _localBoundingBox(const Environment& environment) const = 0;

        /// Whether `point`, homogeneous coordinates in the item's own frame,
        /// lies on the item.
        [[nodiscard]] virtual bool _localHitTest(const Environment& environment, const Point3d& point) const = 0;

        bool _locked = false;
        geometry::RigidTransform _position;
        geometry::Matrix3x3d _transform;
        geometry::Matrix3x3d _inverseTransform;
        std::optional<Uuid> _uuid = std::nullopt;
    };

}  // namespace kicad
