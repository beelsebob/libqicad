/// @file
/// Changing a schematic through Mutable<Schematic>.
#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <variant>

#include "QiCad/Common.hpp"
#include "QiCad/Geometry/RigidTransform.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/LibraryPin.hpp"
#include "QiCad/Schematic/Property.hpp"
#include "QiCad/Schematic/Symbol.hpp"
#include "QiCad/Schematic/SymbolInstanceItem.hpp"
#include "QiCad/Symbol.hpp"

namespace qicad {

    const schematic::SymbolInstanceItem& Mutable<Schematic>::placeSymbol(const Symbol& symbol, geo::RigidTransform position, std::string reference,
                                                                         std::uint32_t unit) {
        const bool cached = std::ranges::any_of(document().librarySymbols(), [&](const schematic::LibraryEntry& entry) {
            const auto* definition = qicad::getIf<Symbol>(&entry);
            return definition != nullptr && definition->libraryId() == symbol.libraryId();
        });
        if (!cached) {
            addLibrarySymbol(Symbol{symbol});
        }

        const std::int64_t placedUnit = unit == 0 ? 1 : unit;
        schematic::SymbolInstanceItem placed(position);
        placed.libraryId = symbol.libraryId();
        placed.unit = placedUnit;
        placed.bodyStyle = 1;
        placed.excludeFromSimulation = symbol.excludeFromSimulation().value_or(false);
        placed.inBom = symbol.inBom().value_or(true);
        placed.onBoard = symbol.onBoard().value_or(true);
        placed.inPositionFiles = symbol.inPositionFiles().value_or(true);
        placed.doNotPopulate = false;
        placed.uuid() = newUuid();

        // Bodies are named after the symbol without its library prefix.
        Symbol bodyNaming;
        const auto colon = symbol.libraryId().find(':');
        bodyNaming.setLibraryId(colon == std::string::npos ? symbol.libraryId() : symbol.libraryId().substr(colon + 1));

        // Library coordinates have Y up and the sheet Y down: flip, then place.
        const Matrix3x3d toSheet = position.matrix();
        for (const auto& item : symbol.items()) {
            if (const auto* property = qicad::getIf<schematic::Property>(&item)) {
                schematic::Property p = *property;
                const Point2d& at = p.position.position;
                p.position.position = transformPoint(toSheet, Point2d{at.x(), -at.y()});
                if (p.name == "Reference") {
                    p.text.text = reference;
                }
                placed.properties.push_back(std::move(p));
            } else if (const auto* body = qicad::getIf<schematic::SymbolBody>(&item)) {
                const auto unitAndStyle = schematic::bodyUnitAndStyle(bodyNaming, *body);
                if (!unitAndStyle || (unitAndStyle->first != 0 && unitAndStyle->first != placedUnit) || unitAndStyle->second != 1) {
                    continue;
                }
                for (const auto& bodyItem : body->items) {
                    const auto* pin = qicad::getIf<schematic::LibraryPin>(&bodyItem);
                    if (pin != nullptr && pin->number && !pin->number->text.text.empty()) {
                        placed.pins.push_back(schematic::SymbolInstancePin{pin->number->text.text, newUuid(), std::nullopt, {}});
                    }
                }
            }
        }

        return qicad::get<schematic::SymbolInstanceItem>(element(&schematic::Content::items, addItem(std::move(placed))));
    }

}  // namespace qicad
