// A schematic drawn as pages of painting operations.
#include "Detail/SchematicDrawing.hpp"

#include <string>

#include "Detail/ImageResolution.hpp"

namespace kicad::detail {

    Result<DrawnPage::Image> drawImage(const schematic::ImageItem& image, ImageSet& images) {
        std::string text;
        for (const auto& chunk : image.data) {
            text += chunk;
        }
        const auto bytes = decodeBase64(text);
        if (!bytes) {
            return std::unexpected(Error{ErrorCode::InvalidValue, "the image data is not base64"});
        }
        const auto index = images.add(*bytes, true);
        if (!index) {
            return std::unexpected(index.error());
        }
        DrawnPage::Image placed = placedImage(images, *index, Vector2d(0.0), image.scale.value_or(1.0));
        placed.matrix = image.position().matrix() * placed.matrix;
        return placed;
    }

}  // namespace kicad::detail
