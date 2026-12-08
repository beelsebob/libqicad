// Internal: the mean colour or value of an image file, for formats that can
// hold only one colour where a material gives a texture.
#pragma once

#include <array>
#include <filesystem>

#include "KiCad/Common.hpp"

namespace kicad::detail {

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

    /// A linear channel from 0 to 1 as sRGB encodes it, and back.
    [[nodiscard]] double linearToSrgb(double value);
    [[nodiscard]] double srgbToLinear(double value);

}  // namespace kicad::detail
