/// @file
/// Parts of symbol definitions (qicad::Symbol).  The conventions of Schematic.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/EmbeddedFiles.hpp"
#include "QiCad/Schematic/FootprintAssociation.hpp"
#include "QiCad/Schematic/ItemPtrs.hpp"
#include "QiCad/Schematic/LibraryPin.hpp"
#include "QiCad/Schematic/Property.hpp"
#include "QiCad/Unrecognized.hpp"

namespace qicad::schematic {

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
        std::string name;  ///< The body's name, which gives its unit and body style.
        /// `(unit_name NAME)`: the unit's display name (typed in symbol
        /// libraries; kept in `items` in a schematic's cache).
        std::optional<std::string> unitName;
        std::vector<SymbolBodyItem> items;  ///< Its artwork and pins, in file order.

        friend bool operator==(const SymbolBody&, const SymbolBody&) = default;
    };

    /// How far the net a power symbol names reaches.
    enum class PowerKind {
        Global,  ///< To the whole design.
        Local    ///< No further than the sheet it is on.
    };

    /// `(pin_names [(offset LENGTH)] [(hide yes|no)])`
    struct PinNames {
        std::optional<double> offset;  ///< How far a pin's name is from the pin.
        std::optional<bool> hide;      ///< Whether it is hidden.
        Extra extra;                   ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const PinNames&, const PinNames&) = default;
    };

    /// `(pin_numbers [(hide yes|no)])`
    struct PinNumbers {
        std::optional<bool> hide;  ///< Whether it is hidden.
        Extra extra;               ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const PinNumbers&, const PinNumbers&) = default;
    };

    /// `(body_styles [demorgan] [STYLE-NAME ...])`
    struct BodyStyles {
        bool demorgan = false;  ///< Whether its second style is the De Morgan alternative.
        StringList names;       ///< The names of the styles.

        friend bool operator==(const BodyStyles&, const BodyStyles&) = default;
    };

    /// A child of a library symbol: a property, a body, or kept verbatim
    /// (comments and unknown members).  Drawing items and pins outside any body (compatible input for unit 1, style 1) are moved
    /// into the `NAME_1_1` body when read.
    using SymbolItem = std::variant<Property, SymbolBody, Comment, Unrecognized>;

}  // namespace qicad::schematic
