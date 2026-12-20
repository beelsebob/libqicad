/// @file
/// Schematic images.  The conventions of Schematic.hpp apply.
#pragma once

#include <optional>

#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/PositionedItem.hpp"

namespace qicad::schematic {

    /// `(image (at X Y) [(rotate DEGREES)] [(scale S)] [(opacity N)] (uuid U)
    /// (data BASE64-CHUNK ...) ...)`.  It is centred on its position, whose
    /// angle is `rotate`, anticlockwise.
    /// For files before 20260623 the scale is converted on read to keep the
    /// displayed size, from the horizontal resolution libpng or libjpeg reports;
    /// an image neither can read keeps its stored scale.
    struct ImageItem : public qicad::PositionedItem {
    public:
        /// An empty image centred on `position`.
        explicit ImageItem(const geo::RigidTransform& position = {})
        : PositionedItem(position)
        {}

        std::optional<double> scale;        ///< How much it is scaled.
        std::optional<double> opacity;      ///< From 0, transparent, to 1, which is what absent means.
        StringList data;                    ///< Base64 chunks; concatenate before decoding.
        CustomProperties customProperties;  ///< Its `custom_property` records.

        friend bool operator==(const ImageItem&, const ImageItem&) = default;

    private:
        /// The box the image fills, centred on its position.  Its size is its pixel size, from the decoded image
        /// header, at the horizontal resolution the decoder reports (300 pixels
        /// per inch when there is none), times the scale.
        /// Fails with ErrorCode::InvalidValue when the data is not base64 or no
        /// available decoder (PNG, BMP, and JPEG when built with libjpeg) can
        /// read its header.
        [[nodiscard]] Result<geo::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

}  // namespace qicad::schematic
