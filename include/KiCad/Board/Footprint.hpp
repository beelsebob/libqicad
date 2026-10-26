// Footprints, on a board or in a footprint file.  The conventions of Board.hpp
// apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "KiCad/Board/Dimension.hpp"
#include "KiCad/Board/FootprintText.hpp"
#include "KiCad/Board/FootprintVariant.hpp"
#include "KiCad/Board/Graphic.hpp"
#include "KiCad/Board/Image.hpp"
#include "KiCad/Board/Model3D.hpp"
#include "KiCad/Board/Pad.hpp"
#include "KiCad/Board/ReferencePoint.hpp"
#include "KiCad/Board/Table.hpp"
#include "KiCad/Board/Text.hpp"
#include "KiCad/Board/Zone.hpp"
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
    /// layout the specification does not give: barcodes, constraints, ...).
    using FootprintItem = std::variant<FootprintProperty, FootprintText, Graphic, TextBoxItem, Table, Image, Dimension, Pad, Zone, Group, Model3D, ExtrudedBody,
                                       FootprintVariant, ReferencePoint, Comment, Unrecognized>;

}  // namespace kicad::board
