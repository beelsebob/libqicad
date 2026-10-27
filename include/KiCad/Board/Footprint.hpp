// Footprints, on a board or in a footprint file.  The conventions of Board.hpp
// apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "KiCad/Board/BarcodeItem.hpp"
#include "KiCad/Board/ConstraintItem.hpp"
#include "KiCad/Board/DimensionItem.hpp"
#include "KiCad/Board/FootprintText.hpp"
#include "KiCad/Board/FootprintVariant.hpp"
#include "KiCad/Board/GraphicItem.hpp"
#include "KiCad/Board/ImageItem.hpp"
#include "KiCad/Board/Model3D.hpp"
#include "KiCad/Board/Pad.hpp"
#include "KiCad/Board/ReferencePointItem.hpp"
#include "KiCad/Board/TableItem.hpp"
#include "KiCad/Board/TextItem.hpp"
#include "KiCad/Board/ZoneItem.hpp"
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
    using FootprintItem = std::variant<FootprintProperty, FootprintText, GraphicItem, TextBoxItem, TableItem, ImageItem, DimensionItem, Pad, ZoneItem, GroupItem, Model3D, ExtrudedBody,
                                       FootprintVariant, ReferencePointItem, BarcodeItem, ConstraintItem, Comment, Unrecognized>;

}  // namespace kicad::board
