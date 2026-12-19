/// @file
/// Reference images on boards and in footprints.  The conventions of Board.hpp
/// apply.
#pragma once

#include <optional>
#include <string>

#include "QiCad/Board/ParentedItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/PlacedItem.hpp"

namespace qicad::board {

    /// `(image (at X Y) (layer L) [(rotate DEGREES)] [(scale S)] [(opacity N)]
    /// [(locked B)] (data CHUNK...) (uuid U))`.  It is centred on its position, whose
    /// angle is `rotate`, anticlockwise, from board::versions::imageRotation.  In a
    /// footprint the position is in the footprint's frame, as every item's is; the
    /// file has it, and the angle, in the board's.
    ///
    /// The written format has neither angle nor `opacity`.  An image turned on the
    /// board by a quarter, a half or three quarters is written with its pixels turned,
    /// as a PNG; any other angle, and an opacity below 1, are refused.  But in a
    /// footprint, where neither it nor the board is from board::versions::imageRotation
    /// on, the angle is taken to be what the footprint was turned by since it was read,
    /// and the picture turns as KiCad 10 turns it, by the nearest number of quarters:
    /// up to 45° leaves it as it is.  Board::modifyItems() applies that to each change.
    ///
    /// The scale is held with the written format's meaning: for a
    /// file from board::versions::imageScale on it is converted on read to
    /// keep the displayed size (see the specification's PPI correction).
    struct ImageItem : PlacedItem, ParentedItem {
    public:
        /// An empty image centred on `position`, on `layer`.
        explicit ImageItem(const geo::RigidTransform& position = {}, const std::string& layer = {})
        : PlacedItem(position, layer)
        {}

        std::optional<double> scale;  ///< Absent means 1.
        /// From 0, transparent, to 1, which is what absent means.
        std::optional<double> opacity;
        /// Base64 chunks of the encoded image; concatenate before decoding.
        StringList data;
        /// The chunks are delimited by `|` atoms, `(data | CHUNK... |)`, as in
        /// embedded files.
        bool dataDelimited = false;
        CustomProperties customProperties;  ///< Its `custom_property` records.

        /// A copy in board coordinates with no parent().  A scaled footprint moves
        /// its images' centres, but leaves their size alone.
        [[nodiscard]] ImageItem toBoardSpace() const;

        friend bool operator==(const ImageItem&, const ImageItem&) = default;
    private:
        /// The smallest axis-aligned box containing the image, which is centred
        /// on its position.  Its size is its pixel size, from the decoded image
        /// header, at the horizontal resolution the decoder reports (300 pixels
        /// per inch when there is none), times the scale.
        /// Fails with ErrorCode::InvalidValue when the data is not base64 or no
        /// available decoder (PNG, BMP, and JPEG when built with libjpeg) can
        /// read its header.
        [[nodiscard]] Result<geo::Box2d> _localBoundingBox(const Environment& environment) const override;
        [[nodiscard]] bool _localHitTest(const Environment& environment, const Point3d& point) const override;
    };

}  // namespace qicad::board
