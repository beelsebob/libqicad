// Schematic images.  The conventions of Schematic.hpp apply.
#pragma once

#include <optional>

#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/Item.hpp"

namespace kicad::schematic {

    /// `(image (at X Y) [(scale S)] (uuid U) (data BASE64-CHUNK ...) ...)`.
    /// For files before 20260623 the scale is converted on read to keep the
    /// displayed size, from the horizontal resolution libpng or libjpeg reports;
    /// an image neither can read keeps its stored scale.
    struct ImageItem : kicad::Item {
        geometry::RigidTransform at;
        std::optional<double> scale;
        std::optional<Uuid> uuid;
        StringList data;  ///< Base64 chunks; concatenate before decoding.
        std::optional<bool> locked;
        CustomProperties customProperties;
        Extra extra;

        /// The smallest axis-aligned box containing the image, which is centred
        /// on its position and turned about it by its angle.  Its size is its pixel size, from the decoded image
        /// header, at the horizontal resolution the decoder reports (300 pixels
        /// per inch when there is none), times the scale.
        /// Fails with ErrorCode::InvalidValue when the data is not base64 or no
        /// available decoder (PNG, BMP, and JPEG when built with libjpeg) can
        /// read its header.
        [[nodiscard]] Result<geometry::Box2d> boundingBox(const Environment& environment) const override;
        [[nodiscard]] bool hitTest(const Environment& environment, const Point2d& point) const override;

        friend bool operator==(const ImageItem&, const ImageItem&) = default;
    };

}  // namespace kicad::schematic
