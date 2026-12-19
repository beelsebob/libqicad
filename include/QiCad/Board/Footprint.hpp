/// @file
/// Footprints, on a board or in a footprint file.  The conventions of Board.hpp
/// apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "QiCad/Board/FootprintText.hpp"
#include "QiCad/Board/FootprintVariant.hpp"
#include "QiCad/Board/ItemPtrs.hpp"
#include "QiCad/Board/Model3D.hpp"
#include "QiCad/Board/PadItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/EmbeddedFiles.hpp"
#include "QiCad/Unrecognized.hpp"

namespace qicad::board {

    /// `(unit (name STRING) (pins PAD-NUMBER ...))`: gate-swap metadata.
    struct FootprintUnit {
        std::string name;  ///< The unit's name.
        StringList pins;   ///< The numbers of the pads in it.
        Extra extra;       ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const FootprintUnit&, const FootprintUnit&) = default;
    };

    /// A child of a footprint: typed, or kept as it is (comments, and forms whose
    /// layout the specification does not give).
    /// Items are held by pointer, as in board::Item.
    using FootprintItem =
        std::variant<FootprintProperty, FootprintText, ShapeItemPtr, TextBoxItemPtr, TableItemPtr, ImageItemPtr, DimensionItemPtr, PadItem, ZoneItemPtr,
                     GroupItemPtr, Model3D, ExtrudedBody, FootprintVariant, ReferencePointItemPtr, BarcodeItemPtr, ConstraintItemPtr, Comment, Unrecognized>;

}  // namespace qicad::board
