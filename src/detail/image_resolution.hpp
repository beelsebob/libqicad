// Internal: the resolution an image decoder (libpng, libjpeg) reports for an
// embedded image, used to upgrade old schematic image scales.
#pragma once

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kicad::detail {

    enum class ResolutionUnit {
        PixelsPerInch,
        PixelsPerCentimetre
    };

    /// What the decoder reports about an image's resolution.
    struct ImageResolution {
        /// Horizontal resolution, when the image records one with a physical unit.
        std::optional<double> horizontal;
        ResolutionUnit unit = ResolutionUnit::PixelsPerInch;
    };

    /// Decode base64 text; std::nullopt if it is not valid base64.
    [[nodiscard]] std::optional<std::vector<unsigned char>> decode_base64(std::string_view text);

    /// Encode bytes as padded base64 text.
    [[nodiscard]] std::string encode_base64(std::span<const unsigned char> bytes);

    enum class ImageFormat {
        Png,
        Jpeg
    };

    /// The format of a PNG (libpng) or JPEG (libjpeg, when built with it) image
    /// whose every pixel decodes without error or warning, or std::nullopt.
    [[nodiscard]] std::optional<ImageFormat> decode_image(std::span<const unsigned char> bytes);

    /// The resolution of a PNG (libpng) or JPEG (libjpeg, when built with it)
    /// image, and with `bmp` of a BMP image (its header), or std::nullopt when no
    /// available decoder can read the image.  A PNG `pHYs` resolution is reported
    /// in pixels per centimetre, as is a BMP's (stored per metre).
    [[nodiscard]] std::optional<ImageResolution> image_resolution(std::span<const unsigned char> bytes, bool bmp = false);

    /// An image's resolution as KiCad computes it, in pixels per inch.
    struct ImagePpi {
        long corrected = 300;  ///< Rounded from the decoder's value.
        long legacy = 300;     ///< Truncated to an integer before converting and rounding.
    };

    /// The PPI pair for a decoder's report; 300 for both without a usable
    /// horizontal resolution.
    [[nodiscard]] ImagePpi image_ppi(const std::optional<ImageResolution>& resolution);

}  // namespace kicad::detail
