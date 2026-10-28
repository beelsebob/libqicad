// Footprints, on a board or in a footprint file.  The conventions of Board.hpp
// apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "KiCad/Board/FootprintText.hpp"
#include "KiCad/Board/FootprintVariant.hpp"
#include "KiCad/Board/ItemPtrs.hpp"
#include "KiCad/Board/Model3D.hpp"
#include "KiCad/Board/Pad.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/EmbeddedFiles.hpp"
#include "KiCad/Unrecognized.hpp"

namespace kicad::board {

    /// `(transform (translate X Y) (rotate DEGREES) (scale SX SY))`.  Child
    /// geometry is in the footprint's own coordinate system.
    struct FootprintTransform {
        Point2d translate;
        Angled rotate;  ///< Held in degrees when read.
        Point2d scale{1.0, 1.0};

        friend bool operator==(const FootprintTransform&, const FootprintTransform&) = default;
    };

    /// `(unit (name STRING) (pins PAD-NUMBER ...))`: gate-swap metadata.
    struct FootprintUnit {
        std::string name;
        StringList pins;
        Extra extra;

        friend bool operator==(const FootprintUnit&, const FootprintUnit&) = default;
    };

    /// A child of a footprint: typed, or kept as it is (comments, and forms whose
    /// layout the specification does not give).
    /// Items are held by pointer, as in board::Item.
    using FootprintItem =
        std::variant<FootprintProperty, FootprintText, GraphicItemPtr, TextBoxItemPtr, TableItemPtr, ImageItemPtr, DimensionItemPtr, Pad, ZoneItemPtr,
                     GroupItemPtr, Model3D, ExtrudedBody, FootprintVariant, ReferencePointItemPtr, BarcodeItemPtr, ConstraintItemPtr, Comment, Unrecognized>;

}  // namespace kicad::board
