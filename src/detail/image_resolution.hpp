// Internal: the resolution an image decoder (libpng, libjpeg) reports for an
// embedded image, used to upgrade old schematic image scales.
#pragma once

#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace kicad::detail {

enum class ResolutionUnit { PixelsPerInch, PixelsPerCentimetre };

/// What the decoder reports about an image's resolution.
struct ImageResolution {
    /// Horizontal resolution, when the image records one with a physical unit.
    std::optional<double> horizontal;
    ResolutionUnit unit = ResolutionUnit::PixelsPerInch;
};

/// Decode base64 text; std::nullopt if it is not valid base64.
[[nodiscard]] std::optional<std::vector<unsigned char>> decode_base64(std::string_view text);

/// The resolution of a PNG (libpng) or JPEG (libjpeg, when built with it)
/// image, or std::nullopt when no available decoder can read the image.  A
/// PNG `pHYs` resolution is reported in pixels per centimetre.
[[nodiscard]] std::optional<ImageResolution> image_resolution(std::span<const unsigned char> bytes);

} // namespace kicad::detail
