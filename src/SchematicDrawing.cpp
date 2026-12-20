/// @file
/// A schematic drawn as pages of painting operations.
#include "Detail/SchematicDrawing.hpp"

#include <string>

#include "Detail/ImageResolution.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Symbol.hpp"

namespace qicad::detail {

    namespace {

        /// The version from which `~` is an ordinary pin name or number.
        constexpr std::int64_t literalTildeVersion = 20250318;

        /// The unit `symbol` shows on the sheet use `sheetPath`.
        std::int64_t selectedUnit(const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath) {
            for (const auto& project : symbol.instances) {
                for (const auto& instance : project.paths) {
                    if (instance.path == sheetPath && instance.unit) {
                        return *instance.unit;
                    }
                }
            }
            return symbol.unit.value_or(1);
        }

        std::string pinText(const std::optional<schematic::PinText>& text, std::int64_t version) {
            if (!text || (version < literalTildeVersion && text->text.text == "~")) {
                return {};
            }
            return text->text.text;
        }

    }  // namespace

    Result<ResolvedSymbol> resolveSymbol(const Schematic& schematic, const schematic::SymbolInstanceItem& symbol, std::string_view sheetPath) {
        ResolvedSymbol resolved;
        resolved.definition = schematic.librarySymbol(symbol);
        if (resolved.definition == nullptr) {
            return std::unexpected(Error{ErrorCode::InvalidValue, "the schematic caches no definition of symbol " + symbol.libraryId});
        }
        // Cached definitions are flattened: a cached `extends` is metadata,
        // not a link to follow.
        resolved.artwork = resolved.definition;
        if (resolved.definition->pinNames()) {
            resolved.pinNames = &*resolved.definition->pinNames();
        }
        if (resolved.definition->pinNumbers()) {
            resolved.pinNumbers = &*resolved.definition->pinNumbers();
        }

        // An explicit unit or body style of 0 selects the artwork of every
        // unit or style; an absent body style is 1.
        resolved.unit = selectedUnit(symbol, sheetPath);
        resolved.version = schematic.version();
        resolved.bodyStyle = symbol.bodyStyle.value_or(1);
        const auto selected = [](std::int64_t stored, std::int64_t wanted) { return stored == 0 || wanted == 0 || stored == wanted; };
        for (const auto& child : resolved.artwork->items()) {
            const auto* body = qicad::getIf<schematic::SymbolBody>(&child);
            const auto unitAndStyle = body != nullptr ? schematic::bodyUnitAndStyle(*resolved.artwork, *body) : std::nullopt;
            if (!unitAndStyle || !selected(unitAndStyle->first, resolved.unit) || !selected(unitAndStyle->second, resolved.bodyStyle)) {
                continue;
            }
            for (const auto& item : body->items) {
                const auto* pin = qicad::getIf<schematic::LibraryPin>(&item);
                if (pin == nullptr) {
                    resolved.items.push_back(&item);
                    continue;
                }
                ResolvedPin placed;
                placed.library = pin;
                placed.number = pinText(pin->number, schematic.version());
                placed.name = pinText(pin->name, schematic.version());
                placed.type = pin->type;
                placed.style = pin->style;
                const std::string number = pin->number ? pin->number->text.text : std::string();
                for (const auto& instancePin : symbol.pins) {
                    if (instancePin.number == number) {
                        placed.placed = &instancePin;
                        break;
                    }
                }
                if (placed.placed != nullptr && placed.placed->alternate) {
                    for (const auto& alternate : pin->alternates) {
                        if (alternate.name == *placed.placed->alternate) {
                            placed.alternate = &alternate;
                            placed.name = alternate.name;
                            placed.type = alternate.type;
                            placed.style = alternate.style;
                            break;
                        }
                    }
                }
                resolved.pins.push_back(std::move(placed));
            }
        }

        // Library y is up and schematic y down.  The rotation comes first,
        // then the mirror in page axes about the anchor (`mirror x` negates
        // page y, `mirror y` page x), then the move to `at`.
        const schematic::Mirror mirror = symbol.mirror.value_or(schematic::Mirror{});
        const Vector2d factors(mirror.y ? -1.0 : 1.0, mirror.x ? -1.0 : 1.0);
        resolved.matrix = geo::aboutPoint(geo::scaleMatrix(factors), symbol.position().position) * symbol.position().matrix() *
                          geo::scaleMatrix(Vector2d(1.0, -1.0));
        return resolved;
    }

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
        placed.opacity = image.opacity;
        return placed;
    }

}  // namespace qicad::detail
