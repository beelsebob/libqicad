/// @file
/// What says where the vias of an array go: this library's own, as KiCad has
/// only the group that holds them (see GroupItem::viaArray).
#pragma once

#include <optional>
#include <string>

#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Vector.hpp"

namespace qicad::board {

    /// Which layers a via is made to join.
    enum class ViaType {
        Through,  ///< No type atom.
        Blind,    ///< `blind`: from an outer layer to an inner one.
        Buried,   ///< `buried`: between inner layers.
        Micro,    ///< `micro`: a microvia, between neighbouring layers.
    };

    /// `(layers START END)`: the copper layers a via runs between.
    struct ViaLayers {
        std::string start;  ///< The layer it starts at.
        std::string end;    ///< The layer it ends at.

        friend bool operator==(const ViaLayers&, const ViaLayers&) = default;
    };

    /// How the vias of an array are laid out.
    enum class ViaArrayPattern {
        Rectangular,  ///< In rows and columns.
        Hexagonal,    ///< In rows, each half a step along from the last, so that all neighbours are as far apart.
    };

    /// An array of vias: one at each place of a pattern that an outline has
    /// room for.  A place may be without its via, where one would break the
    /// board's rules.
    struct ViaArray {
        geo::BRep2d outline;                                       ///< What the vias are kept within, in board coordinates.
        ViaArrayPattern pattern = ViaArrayPattern::Rectangular;  ///< How they are laid out.
        Point2d first;                                             ///< Where the pattern starts from, in or out of the outline.
        /// How far apart they are: across and down for a rectangular one, and
        /// in x alone for a hexagonal one.
        Vector2d offset;
        double rotation = 0.0;            ///< How far the pattern is turned about `first`, in degrees, as an item's angle is.
        ViaType type = ViaType::Through;  ///< What kind of via each is.
        double size = 0.0;                ///< The diameter of each.
        double drill = 0.0;               ///< The diameter of each one's hole.
        std::optional<ViaLayers> layers;  ///< The layers each runs between.
        std::string net;                  ///< The net each is on; empty for none.

        friend bool operator==(const ViaArray&, const ViaArray&) = default;
    };

}  // namespace qicad::board
