/// @file
/// Internal: rearranging the pixels of reference images.
#pragma once

#include <cstdint>
#include <optional>

#include "QiCad/Board/ImageItem.hpp"
#include "QiCad/Geometry/Angle.hpp"

namespace qicad::detail {

    /// The turns are anticlockwise.
    enum class PixelChange {
        ReverseRows,
        ReverseColumns,
        QuarterTurn,
        HalfTurn,
        ThreeQuarterTurn
    };

    /// Rearranges `image`'s picture, which becomes a PNG of 8 bits a channel shown at
    /// the same size.  False, with nothing changed, for one that cannot be decoded.
    ///
    /// *The scale is kept, but for a picture whose resolution is per inch (a JPEG's):
    /// a PNG's is per metre, and KiCad rounds it, so the scale takes it up instead.
    [[nodiscard]] bool changePixels(board::ImageItem& image, PixelChange change);

    /// How many quarter turns anticlockwise, from 0 to 3, KiCad 10 gives the picture in
    /// a footprint turned by `change` in one edit: the nearest, or halfway between two
    /// the smaller, with `change` taken from 0 up to a full turn.
    [[nodiscard]] int pictureTurn(const Angled& change);

    /// Whether the pictures of a footprint turn with it as KiCad 10's do: those of a
    /// board and a footprint from before images had angles.
    [[nodiscard]] bool turnsByQuarters(std::int64_t boardVersion, const std::optional<std::int64_t>& footprintVersion);

}  // namespace qicad::detail
