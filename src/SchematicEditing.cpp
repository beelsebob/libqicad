// Changing a schematic through Mutable<Schematic>.
#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <variant>

#include "KiCad/Common.hpp"
#include "KiCad/Geometry/RigidTransform.hpp"
#include "KiCad/Indirect.hpp"
#include "KiCad/Schematic.hpp"
#include "KiCad/Schematic/LibraryPin.hpp"
#include "KiCad/Schematic/Property.hpp"
#include "KiCad/Schematic/Symbol.hpp"
#include "KiCad/Schematic/SymbolInstanceItem.hpp"
#include "KiCad/Symbol.hpp"

namespace kicad {

    const schematic::SymbolInstanceItem& Mutable<Schematic>::placeSymbol(const Symbol& symbol, geometry::RigidTransform position, std::string reference,
                                                                         std::uint32_t unit) {
        const bool cached = std::ranges::any_of(document().librarySymbols(), [&](const schematic::LibraryEntry& entry) {
            const auto* definition = kicad::getIf<Symbol>(&entry);
            return definition != nullptr && definition->libraryId() == symbol.libraryId();
        });
        if (!cached) {
            addLibrarySymbol(Symbol{symbol});
        }

        const std::int64_t placedUnit = unit == 0 ? 1 : unit;
        schematic::SymbolInstanceItem placed;
        placed.libraryId = symbol.libraryId();
        placed.at = position;
        placed.unit = placedUnit;
        placed.bodyStyle = 1;
        placed.excludeFromSimulation = symbol.excludeFromSimulation().value_or(false);
        placed.inBom = symbol.inBom().value_or(true);
        placed.onBoard = symbol.onBoard().value_or(true);
        placed.inPositionFiles = symbol.inPositionFiles().value_or(true);
        placed.dnp = false;
        placed.uuid = newUuid();

        // Bodies are named after the symbol without its library prefix.
        Symbol bodyNaming;
        const auto colon = symbol.libraryId().find(':');
        bodyNaming.setLibraryId(colon == std::string::npos ? symbol.libraryId() : symbol.libraryId().substr(colon + 1));

        // Library coordinates have Y up and the sheet Y down: flip, then place.
        const Matrix3x3d toSheet = position.matrix();
        for (const auto& item : symbol.items()) {
            if (const auto* property = kicad::getIf<schematic::Property>(&item)) {
                schematic::Property p = *property;
                const Point2d& at = p.text.placement.position;
                p.text.placement.position = transformPoint(toSheet, Point2d{at.x(), -at.y()});
                if (p.name == "Reference") {
                    p.text.text = reference;
                }
                placed.properties.push_back(std::move(p));
            } else if (const auto* body = kicad::getIf<schematic::SymbolBody>(&item)) {
                const auto unitAndStyle = schematic::bodyUnitAndStyle(bodyNaming, *body);
                if (!unitAndStyle || (unitAndStyle->first != 0 && unitAndStyle->first != placedUnit) || unitAndStyle->second != 1) {
                    continue;
                }
                for (const auto& bodyItem : body->items) {
                    const auto* pin = kicad::getIf<schematic::LibraryPin>(&bodyItem);
                    if (pin != nullptr && pin->number && !pin->number->text.text.empty()) {
                        placed.pins.push_back(schematic::SymbolInstancePin{pin->number->text.text, newUuid(), std::nullopt});
                    }
                }
            }
        }

        return kicad::get<schematic::SymbolInstanceItem>(element(&schematic::Content::items, addItem(std::move(placed))));
    }

}  // namespace kicad
