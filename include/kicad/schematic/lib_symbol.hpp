// Library symbol definitions, as held in symbol libraries and cached in
// schematics.  The conventions of schematic.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/drawing.hpp"
#include "kicad/embedded_files.hpp"
#include "kicad/schematic/footprint_association.hpp"
#include "kicad/schematic/graphic.hpp"
#include "kicad/schematic/lib_pin.hpp"
#include "kicad/schematic/property.hpp"
#include "kicad/schematic/text.hpp"
#include "kicad/unrecognized.hpp"

namespace kicad::schematic {

    /// A child of a library symbol body.
    using LibBodyItem = std::variant<Graphic, Text, TextBox, LibPin, Comment, Unrecognized>;

    /// A nested `(symbol BODY-NAME ...)` body.  The name encodes the unit and
    /// body style as `LIBRARY-ID_UNIT_STYLE`, where LIBRARY-ID is the complete
    /// cached ID (library prefix included); see body_unit_and_style().  Unit 0 is
    /// common to all units; style 1 is normal, style 2 the De Morgan alternate
    /// when `body_styles` declares it, and later styles the declared names.
    struct LibSymbolBody {
        std::string name;
        /// `(unit_name NAME)`: the unit's display name (typed in symbol
        /// libraries; kept in `items` in a schematic's cache).
        std::optional<std::string> unit_name;
        std::vector<LibBodyItem> items;

        friend bool operator==(const LibSymbolBody&, const LibSymbolBody&) = default;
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
    using LibSymbolItem = std::variant<Property, LibSymbolBody, Comment, Unrecognized>;

    /// A library symbol definition: `(symbol "NAME" ...)` in a symbol library,
    /// or `(symbol "LIB-ID" ...)` cached in a schematic's `lib_symbols`.
    ///
    /// The members from `jumper_pin_groups` on have layouts in the symbol-library
    /// specification and are typed in symbol libraries; in a schematic's cache
    /// they are kept verbatim in `items`.  They are written whenever present.
    struct LibSymbol {
        std::string lib_id;
        std::optional<std::string> extends;
        /// `(power)` or `(power global)` -> Global, `(power local)` -> Local.
        std::optional<PowerKind> power;
        std::optional<PinNames> pin_names;
        std::optional<PinNumbers> pin_numbers;
        std::optional<BodyStyles> body_styles;
        std::optional<bool> exclude_from_sim;
        std::optional<bool> in_bom;
        std::optional<bool> on_board;
        std::optional<bool> in_pos_files;
        std::optional<bool> duplicate_pin_numbers_are_jumpers;
        /// Properties, bodies and other children in document order.
        std::vector<LibSymbolItem> items;
        /// `(jumper_pin_groups ("1" "2") ...)`: pins that may share a number as
        /// jumpers, one list of pin numbers per group.
        std::optional<std::vector<StringList>> jumper_pin_groups;
        std::optional<AssociatedFootprints> associated_footprints;
        std::optional<SymbolPinMaps> pin_maps;
        std::optional<bool> embedded_fonts;
        std::optional<std::vector<EmbeddedFileEntry>> embedded_files;

        friend bool operator==(const LibSymbol&, const LibSymbol&) = default;
    };

    /// The (unit, style) a body name encodes as `LIBRARY-ID_UNIT_STYLE`, or
    /// std::nullopt for a name that does not follow the convention.
    [[nodiscard]] std::optional<std::pair<std::int64_t, std::int64_t>> body_unit_and_style(const LibSymbol& symbol, const LibSymbolBody& body);

    /// A child of `lib_symbols`: a definition, or kept verbatim.
    using LibraryEntry = std::variant<LibSymbol, Comment, Unrecognized>;

}  // namespace kicad::schematic
