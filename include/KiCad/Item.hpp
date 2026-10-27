// The interface shared by drawable items of every document.
#pragma once

#include <optional>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/Geometry/Box.hpp"
#include "KiCad/Geometry/Polygon.hpp"
#include "KiCad/Geometry/Vector.hpp"

namespace kicad {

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

        /// The smallest box containing the item, with resources looked up in
        /// `environment`.
        [[nodiscard]] virtual Result<geometry::Box2d> boundingBox(const Environment& environment) const = 0;

        /// Whether `point` lies on the item, with resources looked up in
        /// `environment`.
        [[nodiscard]] virtual bool hitTest(const Environment& environment, const Point2d& point) const = 0;

        /// The item's outline as polygons, when it has one.
        [[nodiscard]] virtual std::optional<std::vector<geometry::Polygon2d>> toPolygons() const { return std::nullopt; }

        /// The identifier is not content, so derived items compare by their own
        /// members.
        friend bool operator==(const Item&, const Item&) noexcept { return true; }

    protected:
        Item() = default;
        Item(const Item&) = default;
        Item(Item&&) = default;
        Item& operator=(const Item&) = default;
        Item& operator=(Item&&) = default;
    };

}  // namespace kicad
