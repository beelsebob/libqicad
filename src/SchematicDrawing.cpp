// A schematic drawn as pages of painting operations.
#include "Detail/SchematicDrawing.hpp"

#include <set>
#include <string>

#include "Detail/ImageResolution.hpp"
#include "KiCad/Geometry/Transform.hpp"
#include "KiCad/Indirect.hpp"
#include "KiCad/Schematic.hpp"
#include "KiCad/Symbol.hpp"

namespace kicad::detail {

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

        /// `definition`'s parent in `schematic`'s cache (see resolveSymbol()).
        const Symbol* parentOf(const Schematic& schematic, const Symbol& definition) {
            const std::string& name = *definition.extends();
            if (const auto* parent = schematic.librarySymbol(name)) {
                return parent;
            }
            const auto colon = definition.libraryId().find(':');
            if (colon == std::string::npos || name.find(':') != std::string::npos) {
                return nullptr;
            }
            return schematic.librarySymbol(definition.libraryId().substr(0, colon + 1) + name);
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
        std::set<const Symbol*> seen;
        for (const Symbol* definition = resolved.definition;; definition = parentOf(schematic, *definition)) {
            if (definition == nullptr) {
                return std::unexpected(Error{ErrorCode::InvalidValue, "the schematic caches no parent of symbol " + resolved.artwork->libraryId()});
            }
            if (!seen.insert(definition).second) {
                return std::unexpected(Error{ErrorCode::InvalidValue, "symbol " + definition->libraryId() + " extends itself"});
            }
            resolved.artwork = definition;
            if (resolved.pinNames == nullptr && definition->pinNames()) {
                resolved.pinNames = &*definition->pinNames();
            }
            if (resolved.pinNumbers == nullptr && definition->pinNumbers()) {
                resolved.pinNumbers = &*definition->pinNumbers();
            }
            if (!definition->extends()) {
                break;
            }
        }

        resolved.unit = selectedUnit(symbol, sheetPath);
        resolved.bodyStyle = symbol.bodyStyle && *symbol.bodyStyle >= 1 ? *symbol.bodyStyle : 1;
        for (const auto& child : resolved.artwork->items()) {
            const auto* body = kicad::getIf<schematic::SymbolBody>(&child);
            const auto unitAndStyle = body != nullptr ? schematic::bodyUnitAndStyle(*resolved.artwork, *body) : std::nullopt;
            if (!unitAndStyle || (unitAndStyle->first != 0 && unitAndStyle->first != resolved.unit) ||
                (unitAndStyle->second != 0 && unitAndStyle->second != resolved.bodyStyle)) {
                continue;
            }
            for (const auto& item : body->items) {
                const auto* pin = kicad::getIf<schematic::LibraryPin>(&item);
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

        // Library y is up and schematic y down.  The mirror is applied after
        // the rotation, about the anchor in page axes: `mirror x` negates page
        // y and `mirror y` page x.  The format document says the mirror comes
        // first, in local axes; for a symbol turned 90 or 270 degrees that
        // draws the mirror image of what KiCad shows (seen on a placed
        // `(at X Y 270) (mirror x)` push button), so this order is ours,
        // taken from that observation, pending the document's correction.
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
        return placed;
    }

}  // namespace kicad::detail
