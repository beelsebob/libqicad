// The images a drawing places, shared by everything drawn on its pages.
#include "Detail/Drawing.hpp"

#include <utility>

namespace kicad::detail {

    Result<std::size_t> ImageSet::add(std::span<const std::uint8_t> bytes, bool bmp) {
        std::vector<std::uint8_t> key(bytes.begin(), bytes.end());
        if (const auto found = _index.find(key); found != _index.end()) {
            return found->second;
        }
        auto pixels = decodePixels(bytes, bmp);
        if (!pixels || pixels->width == 0 || pixels->height == 0) {
            return std::unexpected(Error{ErrorCode::InvalidValue, "an image cannot be decoded"});
        }
        // A BMP is decoded only when the other decoders can't read it.
        const ImageFormat format = decodeImage(bytes).value_or(bmp ? ImageFormat::Bmp : ImageFormat::Png);
        const long ppi = imagePpi(imageResolution(bytes, bmp)).corrected;
        const std::size_t index = _images.size();
        _images.push_back(DrawnImage{std::move(*pixels), key, format, ppi});
        _index.emplace(std::move(key), index);
        return index;
    }

    std::optional<std::size_t> namedPage(const Drawing& drawing, std::string_view name) {
        if (name.empty()) {
            return std::nullopt;
        }
        for (std::size_t i = 0; i < drawing.pages.size(); ++i) {
            if (drawing.pages[i].name == name) {
                return i;
            }
        }
        return std::nullopt;
    }

    DrawnPage::Image placedImage(const ImageSet& images, std::size_t index, const Vector2d& center, double scale) {
        const DrawnImage& image = images.images()[index];
        const double perPixel = 25.4 / static_cast<double>(image.pixelsPerInch) * scale;
        const Vector2d size(image.pixels.width * perPixel, image.pixels.height * perPixel);
        return {index, geo::translationMatrix(center - size / 2.0) * geo::scaleMatrix(size)};
    }

}  // namespace kicad::detail
