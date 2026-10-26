// Footprints, on a board or in a footprint file.  The conventions of Board.hpp
// apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "kicad/Unrecognized.hpp"
#include "kicad/board/Dimension.hpp"
#include "kicad/board/FootprintText.hpp"
#include "kicad/board/FootprintVariant.hpp"
#include "kicad/board/Graphic.hpp"
#include "kicad/board/Image.hpp"
#include "kicad/board/Pad.hpp"
#include "kicad/board/ReferencePoint.hpp"
#include "kicad/board/Table.hpp"
#include "kicad/board/Text.hpp"
#include "kicad/board/Zone.hpp"
#include "kicad/board/model3d.hpp"
#include "kicad/common.hpp"
#include "kicad/drawing.hpp"
#include "kicad/embeddedFiles.hpp"

namespace kicad::board {

    /// `(transform (translate X Y) (rotate DEGREES) (scale SX SY))`.  Child
    /// geometry is in the footprint's own coordinate system.
    struct FootprintTransform {
        Point translate;
        double rotate = 0.0;
        Point scale{1.0, 1.0};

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
    using FootprintItem = std::variant<FootprintProperty, FootprintText, Graphic, TextBox, Table, Image, Dimension, Pad, Zone, Group, Model3D, ExtrudedBody,
                                       FootprintVariant, ReferencePoint, Comment, Unrecognized>;

}  // namespace kicad::board
