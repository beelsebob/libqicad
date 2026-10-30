// A positioned item on one layer of a board.
#pragma once

#include <string>

#include "KiCad/PositionedItem.hpp"

namespace kicad {

    /// A positioned item that lies on a single named layer.
    class PlacedItem : public PositionedItem {
    public:
        [[nodiscard]] std::string& layer() { return _layer; }

        [[nodiscard]] const std::string& layer() const { return _layer; }

        friend bool operator==(const PlacedItem&, const PlacedItem&) = default;

    protected:
        explicit PlacedItem(const geometry::RigidTransform& position = {}, const std::string& layer = {})
        : PositionedItem(position)
        , _layer(layer)
        {}

        std::string _layer;
    };

}  // namespace kicad
