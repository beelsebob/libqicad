// Reference images on boards and in footprints.  The conventions of Board.hpp
// apply.
#pragma once

#include <optional>
#include <string>

#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/PlacedItem.hpp"

namespace kicad::board {

    /// `(image (at X Y) (layer L) [(scale S)] [(locked B)] (data CHUNK...)
    /// (uuid U))`.  The scale is held with the written format's meaning: for a
    /// file from board::versions::imageScale on it is converted on read to
    /// keep the displayed size (see the specification's PPI correction).
    struct ImageItem : PlacedItem {
    public:
        explicit ImageItem(const geometry::RigidTransform& position = {}, const std::string& layer = {})
        : PlacedItem(position, layer)
        {}

        std::optional<double> scale;  ///< Absent means 1.
        /// Base64 chunks of the encoded image; concatenate before decoding.
        StringList data;
        /// The chunks are delimited by `|` atoms, `(data | CHUNK... |)`, as in
        /// embedded files.
        bool dataDelimited = false;
        CustomProperties customProperties;

        friend bool operator==(const ImageItem&, const ImageItem&) = default;
    private:
        /// The smallest axis-aligned box containing the image, which is centred
        /// on its position.  Its size is its pixel size, from the decoded image
        /// header, at the horizontal resolution the decoder reports (300 pixels
        /// per inch when there is none), times the scale.
        /// Fails with ErrorCode::InvalidValue when the data is not base64 or no
        /// available decoder (PNG, BMP, and JPEG when built with libjpeg) can
        /// read its header.
        [[nodiscard]] Result<geometry::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

}  // namespace kicad::board
