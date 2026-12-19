/// @file
/// An item with a position of its own: its geometry is held in a local frame
/// that the position places on the document.
#pragma once

#include <optional>

#include "QiCad/Geometry/Matrix.hpp"
#include "QiCad/Geometry/RigidTransform.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "QiCad/Item.hpp"

namespace qicad {

    /// An item whose geometry is in its own frame, placed by `position()`.
    /// Derived items give their box and hit test in that frame; this class
    /// places them.
    class PositionedItem : public Item {
    public:
        /// The local box placed by the position, bounded on the axes.
        [[nodiscard]] Result<geo::Box2d> boundingBox(const Environment& environment) const override {
            return orientedBoundingBox(environment).transform([](const geo::OrientedBox2d& box) { return box.boundingBox(); });
        }

        [[nodiscard]] Result<geo::OrientedBox2d> orientedBoundingBox(const Environment& environment) const override {
            return _localBoundingBox(environment).transform([this](const geo::Box2d& box) { return box.transformed(_transform); });
        }

        /// `point` taken into the local frame by the inverse matrix and tested
        /// there.
        [[nodiscard]] bool hitTest(const Environment& environment, const Point3d& point) const override {
            return _localHitTest(environment, _inverseTransform * point);
        }

        /// Whether it is locked, to change.
        [[nodiscard]] bool& locked() { return _locked; }

        /// Whether it is locked.
        [[nodiscard]] bool locked() const { return _locked; }

        /// Where it is, and how it is turned.
        [[nodiscard]] const geo::RigidTransform& position() const { return _position; }

        /// Move and turn it to `newPosition`.
        void setPosition(const geo::RigidTransform& newPosition) {
            _position = newPosition;
            _transform = _position.matrix();
            _inverseTransform = _position.inverseMatrix();
        }

        /// Its UUID, if it has one, to change.
        [[nodiscard]] std::optional<Uuid>& uuid() { return _uuid; }

        /// Its UUID, if it has one.
        [[nodiscard]] const std::optional<Uuid>& uuid() const { return _uuid; }

        /// The cached matrices follow the position, so are not compared.
        friend bool operator==(const PositionedItem& a, const PositionedItem& b) {
            return static_cast<const Item&>(a) == static_cast<const Item&>(b) && a._locked == b._locked && a._position == b._position &&
                   a._uuid == b._uuid;
        }

    protected:
        /// An item at `position`, unlocked and with no UUID.
        explicit PositionedItem(const geo::RigidTransform& position = {})
        : _position(position)
        , _transform(position.matrix())
        , _inverseTransform(position.inverseMatrix())
        {}

        /// The item's box in its own frame.
        [[nodiscard]] virtual Result<geo::Box2d> _localBoundingBox(const Environment& environment) const = 0;

        /// Whether `point`, homogeneous coordinates in the item's own frame,
        /// lies on the item.
        [[nodiscard]] virtual bool _localHitTest(const Environment& environment, const Point3d& point) const = 0;

        bool _locked = false;                      ///< Whether it is locked.
        geo::RigidTransform _position;             ///< Where it is, and how it is turned.
        geo::Matrix3x3d _transform;                ///< The matrix of `_position`.
        geo::Matrix3x3d _inverseTransform;         ///< The matrix of the inverse of `_position`.
        std::optional<Uuid> _uuid = std::nullopt;  ///< Its UUID, if it has one.
    };

}  // namespace qicad
