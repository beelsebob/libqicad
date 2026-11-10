// A schematic drawn as pages of painting operations: its items, each as the
// format documents describe what it means, in shapes of this library's own.
#pragma once

#include "Detail/Drawing.hpp"
#include "KiCad/Schematic/ImageItem.hpp"

namespace kicad::detail {

    /// `image` added to `images` and placed as the format describes it:
    /// centred on its position, its size its pixel size at its horizontal
    /// resolution (300 pixels per inch when it records none that is usable)
    /// times its scale (1 when it has none).  Its position's angle, which
    /// the format never stores, turns it as it turns its bounding box.
    /// Fails with ErrorCode::InvalidValue when its data is not base64, or no
    /// available decoder (PNG, BMP, and JPEG when built with libjpeg) can
    /// decode it.
    [[nodiscard]] Result<DrawnPage::Image> drawImage(const schematic::ImageItem& image, ImageSet& images);

}  // namespace kicad::detail
