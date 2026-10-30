// Schematic images.  The conventions of Schematic.hpp apply.
#pragma once

#include <optional>

#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/PositionedItem.hpp"

namespace kicad::schematic {

    /// `(image (at X Y) [(scale S)] (uuid U) (data BASE64-CHUNK ...) ...)`.
    /// For files before 20260623 the scale is converted on read to keep the
    /// displayed size, from the horizontal resolution libpng or libjpeg reports;
    /// an image neither can read keeps its stored scale.
    struct ImageItem : public kicad::PositionedItem {
    public:
        explicit ImageItem(const geometry::RigidTransform& position = {})
        : PositionedItem(position)
        {}

        std::optional<double> scale;
        StringList data;  ///< Base64 chunks; concatenate before decoding.
        CustomProperties customProperties;

        friend bool operator==(const ImageItem&, const ImageItem&) = default;

    private:
        /// The box the image fills, centred on its position.  Its size is its pixel size, from the decoded image
        /// header, at the horizontal resolution the decoder reports (300 pixels
        /// per inch when there is none), times the scale.
        /// Fails with ErrorCode::InvalidValue when the data is not base64 or no
        /// available decoder (PNG, BMP, and JPEG when built with libjpeg) can
        /// read its header.
        [[nodiscard]] Result<geometry::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

}  // namespace kicad::schematic
