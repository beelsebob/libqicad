/// @file
/// Internal: the mean colour or value of an image file, for formats that can
/// hold only one colour where a material gives a texture; and image files read
/// and written whole, for formats that hold the texture itself.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "QiCad/Common.hpp"

namespace qicad::detail {

    /// How an image's channels are read.
    enum class ImageChannels {
        /// Colours in the colour space the file declares (sRGB when it
        /// declares none, as for every JPEG), made linear.
        Colour,
        /// Values as stored, taken as linear.
        Linear,
    };

    /// The mean of each of red, green, blue and alpha over the PNG or JPEG
    /// image `file`, linear, from 0 to 1: a grey image's grey in all three,
    /// colours weighted by alpha.  Fails with ErrorCode::IoError when the
    /// file cannot be read, and ErrorCode::InvalidValue when it is no image
    /// these read (a JPEG when the library is built without libjpeg).
    [[nodiscard]] Result<std::array<double, 4>> imageMean(const std::filesystem::path& file, ImageChannels channels);

    /// An image of 8-bit red, green, blue and alpha, row by row from the top.
    struct Rgba8 {
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::vector<std::uint8_t> pixels;

        /// Channel `c` of the pixel at column `x`, row `y`, each wrapping round.
        [[nodiscard]] std::uint8_t at(std::int64_t x, std::int64_t y, std::size_t c) const;
    };

    /// An image file's bytes, and what they are.
    struct ImageFile {
        std::string bytes;
        bool jpeg = false;
    };

    /// The PNG or JPEG image `file`: its bytes, failing as imageMean() does.
    [[nodiscard]] Result<ImageFile> imageFile(const std::filesystem::path& file);

    /// The image `file` decoded: a PNG's colours in sRGB from the colour space
    /// it declares, as imageMean() reads colours and values (a JPEG's as
    /// stored), alpha 255 where it has none.  Fails as imageMean() does.
    [[nodiscard]] Result<Rgba8> decodedImage(const std::filesystem::path& file);

    /// `image` as a PNG file's bytes, declared sRGB; ErrorCode::InvalidValue
    /// for an empty image.
    [[nodiscard]] Result<std::string> pngOf(const Rgba8& image);

    /// A linear channel from 0 to 1 as sRGB encodes it, and back.
    [[nodiscard]] double linearToSrgb(double value);
    [[nodiscard]] double srgbToLinear(double value);

}  // namespace qicad::detail
