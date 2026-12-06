// Parts of symbol definitions (kicad::Symbol).  The conventions of Schematic.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/EmbeddedFiles.hpp"
#include "KiCad/Schematic/FootprintAssociation.hpp"
#include "KiCad/Schematic/ItemPtrs.hpp"
#include "KiCad/Schematic/LibraryPin.hpp"
#include "KiCad/Schematic/Property.hpp"
#include "KiCad/Unrecognized.hpp"

namespace kicad::schematic {

    /// A child of a library symbol body.  Items are held by pointer, as in
    /// schematic::Item.
    using SymbolBodyItem = std::variant<ShapeItemPtr, TextItemPtr, TextBoxItemPtr, LibraryPin, Comment, Unrecognized>;

    /// A nested `(symbol BODY-NAME ...)` body.  The name encodes the unit and
    /// body style as `ITEM-NAME_UNIT_STYLE`, where ITEM-NAME is the symbol's
    /// ID without its library nickname (`R_1_1` in `Device:R`); a name with
    /// the full ID is kept but names no unit; see bodyUnitAndStyle().  Unit 0 is
    /// common to all units; style 1 is normal, style 2 the De Morgan alternate
    /// when `body_styles` declares it, and later styles the declared names.
    struct SymbolBody {
        std::string name;
        /// `(unit_name NAME)`: the unit's display name (typed in symbol
        /// libraries; kept in `items` in a schematic's cache).
        std::optional<std::string> unitName;
        std::vector<SymbolBodyItem> items;

        friend bool operator==(const SymbolBody&, const SymbolBody&) = default;
    };

    enum class PowerKind {
        Global,
        Local
    };

    /// `(pin_names [(offset LENGTH)] [(hide yes|no)])`
    struct PinNames {
        std::optional<double> offset;
        std::optional<bool> hide;
        Extra extra;

        friend bool operator==(const PinNames&, const PinNames&) = default;
    };

    /// `(pin_numbers [(hide yes|no)])`
    struct PinNumbers {
        std::optional<bool> hide;
        Extra extra;

        friend bool operator==(const PinNumbers&, const PinNumbers&) = default;
    };

    /// `(body_styles [demorgan] [STYLE-NAME ...])`
    struct BodyStyles {
        bool demorgan = false;
        StringList names;

        friend bool operator==(const BodyStyles&, const BodyStyles&) = default;
    };

    /// A child of a library symbol: a property, a body, or kept verbatim
    /// (comments and unknown members).  Drawing items and pins outside any body (compatible input for unit 1, style 1) are moved
    /// into the `NAME_1_1` body when read.
    using SymbolItem = std::variant<Property, SymbolBody, Comment, Unrecognized>;

}  // namespace kicad::schematic
