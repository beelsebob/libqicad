// Schematic images.  The conventions of schematic.hpp apply.
#pragma once

#include <optional>

#include "kicad/common.hpp"
#include "kicad/drawing.hpp"

namespace kicad::schematic {

    /// `(image (at X Y) [(scale S)] (uuid U) (data BASE64-CHUNK ...) ...)`.
    /// For files before 20260623 the scale is converted on read to keep the
    /// displayed size, from the horizontal resolution libpng or libjpeg reports;
    /// an image neither can read keeps its stored scale.
    struct Image {
        Placement at;
        std::optional<double> scale;
        std::optional<Uuid> uuid;
        StringList data;  ///< Base64 chunks; concatenate before decoding.
        std::optional<bool> locked;
        CustomProperties custom_properties;
        Extra extra;

        friend bool operator==(const Image&, const Image&) = default;
    };

}  // namespace kicad::schematic
