/// @file
/// A positioned item on one layer of a board.
#pragma once

#include <string>

#include "QiCad/PositionedItem.hpp"

namespace qicad {

    /// A positioned item that lies on a single named layer.
    class PlacedItem : public PositionedItem {
    public:
        /// The layer it is on, to change.
        [[nodiscard]] std::string& layer() { return _layer; }

        /// The layer it is on.
        [[nodiscard]] const std::string& layer() const { return _layer; }

        friend bool operator==(const PlacedItem&, const PlacedItem&) = default;

    protected:
        /// An item at `position`, on `layer`.
        explicit PlacedItem(const geo::RigidTransform& position = {}, const std::string& layer = {})
        : PositionedItem(position)
        , _layer(layer)
        {}

        std::string _layer;  ///< The layer it is on.
    };

}  // namespace qicad
