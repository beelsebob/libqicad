/// @file
/// The images a drawing places, shared by everything drawn on its pages.
#include "Detail/Drawing.hpp"

#include <utility>

namespace qicad::detail {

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
        for (std::size_t i = 0; i < drawing.pages.size(); ++i) {
            for (const auto& place : drawing.pages[i].places) {
                if (place.name == name) {
                    return i;
                }
            }
        }
        return std::nullopt;
    }

    ZoomedView zoomedView(const DrawnPage& page, const geo::Box2d& box) {
        const Vector2d a = page.mapping(box.min());
        const Vector2d b = page.mapping(box.max());
        const double width = std::max(std::abs(b.x() - a.x()), 1.0);
        const double height = std::max(std::abs(b.y() - a.y()), 1.0);
        const double zoom = std::max(std::min(page.width / width, page.height / height), 1.0);
        const Vector2d centre = (a + b) / 2.0;
        // Kept on the page where the view fits on it.
        const double left = std::clamp(centre.x() - page.width / zoom / 2.0, 0.0, page.width - page.width / zoom);
        const double top = std::clamp(centre.y() + page.height / zoom / 2.0, page.height / zoom, page.height);
        return {left, top, zoom};
    }

    DrawnPage::Image placedImage(const ImageSet& images, std::size_t index, const Vector2d& center, double scale) {
        const DrawnImage& image = images.images()[index];
        const double perPixel = 25.4 / static_cast<double>(image.pixelsPerInch) * scale;
        const Vector2d size(image.pixels.width * perPixel, image.pixels.height * perPixel);
        return {index, geo::translationMatrix(center - size / 2.0) * geo::scaleMatrix(size), std::nullopt};
    }

}  // namespace qicad::detail
