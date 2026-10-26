// Reference images on boards and in footprints.  The conventions of board.hpp
// apply.
#pragma once

#include <optional>
#include <string>

#include "kicad/common.hpp"
#include "kicad/drawing.hpp"

namespace kicad::board {

    /// `(image (at X Y) (layer L) [(scale S)] [(locked B)] (data CHUNK...)
    /// (uuid U))`.  The scale is held with the written format's meaning: for a
    /// file from board::versions::image_scale on it is converted on read to
    /// keep the displayed size (see the specification's PPI correction).
    struct Image {
        std::optional<Point> at;
        std::optional<std::string> layer;
        std::optional<double> scale;  ///< Absent means 1.
        std::optional<bool> locked;
        /// Base64 chunks of the encoded image; concatenate before decoding.
        std::optional<StringList> data;
        /// The chunks are delimited by `|` atoms, `(data | CHUNK... |)`, as in
        /// embedded files.
        bool data_delimited = false;
        std::optional<Uuid> uuid;
        CustomProperties custom_properties;
        Extra extra;

        friend bool operator==(const Image&, const Image&) = default;
    };

}  // namespace kicad::board
