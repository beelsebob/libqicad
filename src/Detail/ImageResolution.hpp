/// @file
/// Internal: the resolution an image decoder (libpng, libjpeg) reports for an
/// embedded image, used to upgrade old schematic image scales, and its size
/// in pixels.
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace qicad::detail {

    /// The unit an image's resolution is in.
    enum class ResolutionUnit {
        PixelsPerInch,       ///< Pixels per inch.
        PixelsPerCentimetre  ///< Pixels per centimetre.
    };

    /// What the decoder reports about an image's resolution.
    struct ImageResolution {
        /// Horizontal resolution, when the image records one with a physical unit.
        std::optional<double> horizontal;
        ResolutionUnit unit = ResolutionUnit::PixelsPerInch;
        /// The image's size in pixels, from its header.
        std::uint32_t width = 0;
        std::uint32_t height = 0;
    };

    /// Decode base64 text; std::nullopt if it is not valid base64.
    [[nodiscard]] std::optional<std::vector<unsigned char>> decodeBase64(std::string_view text);

    /// Encode bytes as padded base64 text.
    [[nodiscard]] std::string encodeBase64(std::span<const unsigned char> bytes);

    /// The format of an image's data.
    enum class ImageFormat {
        Png,   ///< PNG.
        Jpeg,  ///< JPEG.
        /// Decoded only where BMP is allowed: decodePixels() with `bmp`.
        Bmp
    };

    /// The format of a PNG (libpng) or JPEG (libjpeg, when built with it) image
    /// whose every pixel decodes without error or warning, or std::nullopt.
    [[nodiscard]] std::optional<ImageFormat> decodeImage(std::span<const unsigned char> bytes);

    /// An image's pixels: `width` by `height`, row by row from the top, each
    /// pixel red, green, blue and alpha (straight, not premultiplied).
    struct DecodedImage {
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::vector<unsigned char> rgba;
    };

    /// The pixels of a PNG (libpng) or JPEG (libjpeg, when built with it)
    /// image, and with `bmp` of a BMP image, or std::nullopt when no available
    /// decoder can decode it.
    [[nodiscard]] std::optional<DecodedImage> decodePixels(std::span<const unsigned char> bytes, bool bmp = false);

    /// `image` as an 8-bit RGBA PNG, or std::nullopt when libpng cannot
    /// write it.
    [[nodiscard]] std::optional<std::vector<unsigned char>> encodePng(const DecodedImage& image);

    /// The resolution of a PNG (libpng) or JPEG (libjpeg, when built with it)
    /// image, and with `bmp` of a BMP image (its header), or std::nullopt when no
    /// available decoder can read the image.  A PNG `pHYs` resolution is reported
    /// in pixels per centimetre, as is a BMP's (stored per metre).
    [[nodiscard]] std::optional<ImageResolution> imageResolution(std::span<const unsigned char> bytes, bool bmp = false);

    /// An image's resolution as KiCad computes it, in pixels per inch.
    struct ImagePpi {
        long corrected = 300;  ///< Rounded from the decoder's value.
        long legacy = 300;     ///< Truncated to an integer before converting and rounding.
    };

    /// The PPI pair for a decoder's report; 300 for both without a usable
    /// horizontal resolution.
    [[nodiscard]] ImagePpi imagePpi(const std::optional<ImageResolution>& resolution);

}  // namespace qicad::detail
