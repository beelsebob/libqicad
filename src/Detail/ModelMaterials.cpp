#include "Detail/ModelMaterials.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace kicad::detail {

    namespace {

        /// A colour of the library's (0 to 255 a channel) and what it marks.
        struct Known {
            int red;
            int green;
            int blue;
            EstimatedMaterial material;
        };

        /// `material` shown in `red`, `green` and `blue` (0 to 255) whatever
        /// the model's colour.
        constexpr EstimatedMaterial shownIn(EstimatedMaterial material, int red, int green, int blue) {
            material.colour = step::Rgb{red / 255.0, green / 255.0, blue / 255.0};
            return material;
        }

        /// A metal's subtle grain, and a moulding's fine stipple.
        constexpr Surface grain{Surface::Pattern::Noise, 0.03, 0.0003, 0.04};
        constexpr Surface stipple{Surface::Pattern::Noise, 0.025, 0.0005, 0.05};

        constexpr EstimatedMaterial tin{"tin", 1.0, 0.3, std::nullopt, grain};
        constexpr EstimatedMaterial gold{"gold", 1.0, 0.2, std::nullopt, grain};
        constexpr EstimatedMaterial copper{"copper", 1.0, 0.3, std::nullopt, grain};
        constexpr EstimatedMaterial brass{"brass", 1.0, 0.35, std::nullopt, grain};
        constexpr EstimatedMaterial nickel{"nickel", 1.0, 0.3, std::nullopt, grain};
        constexpr EstimatedMaterial steel{"steel", 1.0, 0.4, std::nullopt, grain};
        constexpr EstimatedMaterial epoxy{"epoxy", 0.0, 0.75, std::nullopt, stipple};
        constexpr EstimatedMaterial ceramic{"ceramic", 0.0, 0.75, std::nullopt, std::nullopt};
        constexpr EstimatedMaterial ink{"ink", 0.0, 0.8, std::nullopt, std::nullopt};
        constexpr EstimatedMaterial plastic{"plastic", 0.0, 0.7, std::nullopt, stipple};
        constexpr EstimatedMaterial clearPlastic{"clear plastic", 0.0, 0.05, std::nullopt, std::nullopt};

        // Where each lies in the library's models, by the models' names.
        constexpr std::array known{
            // Leads, terminations, lids and aluminium cans.
            Known{210, 209, 199, tin},
            // Pin headers' pins, crystals' pads, connectors' contacts.
            Known{219, 188, 126, gold},
            // Windings of inductors and relays, modules' castellations.
            Known{179, 69, 21, copper},
            // Leads of crystals in cans.
            Known{102, 70, 0, copper},
            // Trimmers' adjusting screws.
            Known{182, 109, 46, brass},
            // Lids of ceramic packages, switches' leads, connectors' pins.
            Known{204, 204, 204, nickel},
            // Cans of crystals, shells of BNC connectors, battery holders,
            // modules' shields, coin cells.
            Known{129, 129, 129, steel},
            Known{109, 109, 109, steel},
            Known{95, 95, 95, steel},
            Known{76, 76, 76, steel},
            // Not the library's: a maker's USB-C receptacle (SolidWorks) draws
            // its sheet-steel shell this grey-blue, and its contacts' tails;
            // shown a neutral grey as light, and its contacts' gold faces
            // this orange, shown in the library's gold.
            Known{202, 209, 238, shownIn(steel, 210, 210, 210)},
            Known{255, 207, 128, shownIn(gold, 219, 188, 126)},
            // Not the library's: a maker's ESP32 module (SolidWorks) draws its
            // gold pads this ochre, and its castellations' plating this darker
            // gold; both shown in the library's gold.
            Known{212, 176, 56, shownIn(gold, 219, 188, 126)},
            Known{165, 132, 0, shownIn(gold, 219, 188, 126)},
            // Moulded bodies of packages, resistors' coats.
            Known{38, 37, 37, epoxy},
            Known{37, 36, 36, epoxy},
            Known{41, 41, 41, epoxy},
            Known{21, 22, 24, epoxy},
            // Multilayer ceramic capacitors' bodies.
            Known{97, 69, 55, ceramic},
            // Pin 1 dots and polarity stripes.
            Known{176, 169, 152, ink},
        };

    }  // namespace

    namespace {

        /// The table's entry for `colour`, if it has one.
        const Known* listed(const step::Rgb& colour) {
            const auto near = [](double value, int known) { return std::abs(value * 255.0 - known) <= 2.0; };
            for (const Known& k : known) {
                if (near(colour.red, k.red) && near(colour.green, k.green) && near(colour.blue, k.blue)) {
                    return &k;
                }
            }
            return nullptr;
        }

        constexpr EstimatedMaterial sheet{"sheet metal", 1.0, 0.35, std::nullopt, grain};

    }  // namespace

    EstimatedMaterial estimatedMaterial(const step::Rgb& colour, double transparency) {
        if (transparency > 0.0) {
            return clearPlastic;
        }
        const Known* k = listed(colour);
        return k ? k->material : plastic;
    }

    bool sheetMetal(const step::Rgb& colour, double transparency, const BodyShape& shape) {
        if (transparency > 0.0 || listed(colour)) {
            return false;
        }
        // Channels 0 to 255, allowing for a file's decimals.
        const double least = std::min({colour.red, colour.green, colour.blue}) * 255.0;
        const double most = std::max({colour.red, colour.green, colour.blue}) * 255.0;
        constexpr double slack = 1e-6;
        return least >= 170.0 - slack && most - least <= 45.0 + slack && shape.share >= 0.9 && shape.wall > 0.0 && shape.wall <= 0.4 &&
               shape.least >= 3.15 * shape.wall;
    }

    EstimatedMaterial sheetMetalMaterial() {
        return sheet;
    }

}  // namespace kicad::detail
