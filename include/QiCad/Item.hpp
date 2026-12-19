/// @file
/// The interface shared by drawable items of every document.
#pragma once

#include <optional>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/OrientedBox.hpp"
#include "QiCad/Geometry/Polygon.hpp"
#include "QiCad/Geometry/Vector.hpp"

namespace qicad {

    /// Where resources are looked up (see Environment.hpp, which includes
    /// items through its stylesheet).
    struct Environment;

    /// An item that occupies space in a document.
    class Item {
    public:
        virtual ~Item() = default;

        /// The identifier of the item in the document list that holds it (see
        /// ItemId), kept in step by the document; a copy keeps it.  Zero for an
        /// item in no document's list.  It is not compared.
        ItemId id;

        /// Members this library does not interpret (and comments), kept in
        /// their original relative order.
        Extra extra;

        /// The smallest axis-aligned box containing the item, with resources
        /// looked up in `environment`.
        [[nodiscard]] virtual Result<geo::Box2d> boundingBox(const Environment& environment) const = 0;

        /// A box containing the item, turned with it: for a positioned item,
        /// its local box placed by its position.
        [[nodiscard]] virtual Result<geo::OrientedBox2d> orientedBoundingBox(const Environment& environment) const = 0;

        /// Whether `point` lies on the item, with resources looked up in
        /// `environment`.  `point` is in homogeneous coordinates (x, y, w), so
        /// that a 3x3 transform applies to it directly: a plain point is
        /// (x, y, 1).  A point with w = 0 is at infinity and hits nothing.
        [[nodiscard]] virtual bool hitTest(const Environment& environment, const Point3d& point) const = 0;

        /// The identifier is not content, so derived items compare by their own
        /// members.  `extra` is compared by each derived item's defaulted
        /// comparison, through this base.
        friend bool operator==(const Item& a, const Item& b) noexcept { return a.extra == b.extra; }

    protected:
        Item() = default;
        Item(const Item&) = default;
        Item(Item&&) = default;
        Item& operator=(const Item&) = default;
        Item& operator=(Item&&) = default;
    };

}  // namespace qicad
