// Footprints, on a board or in a footprint file.  The conventions of board.hpp
// apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "kicad/board/dimension.hpp"
#include "kicad/board/footprint_text.hpp"
#include "kicad/board/footprint_variant.hpp"
#include "kicad/board/graphic.hpp"
#include "kicad/board/image.hpp"
#include "kicad/board/model_3d.hpp"
#include "kicad/board/pad.hpp"
#include "kicad/board/reference_point.hpp"
#include "kicad/board/table.hpp"
#include "kicad/board/text.hpp"
#include "kicad/board/zone.hpp"
#include "kicad/common.hpp"
#include "kicad/drawing.hpp"
#include "kicad/embedded_files.hpp"
#include "kicad/unrecognized.hpp"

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
