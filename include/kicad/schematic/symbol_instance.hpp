// Placed symbols.  The conventions of schematic.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/drawing.hpp"
#include "kicad/schematic/instances.hpp"
#include "kicad/schematic/property.hpp"

namespace kicad::schematic {

    /// `(mirror x)`, `(mirror y)` or `(mirror x y)`.
    struct Mirror {
        bool x = false;
        bool y = false;

        friend bool operator==(const Mirror&, const Mirror&) = default;
    };

    /// A placed pin: exactly `(pin NUMBER (uuid U) [(alternate NAME)])`.  The
    /// UUID is the placed pin's own identity (library pins have none).
    struct SymbolInstancePin {
        std::string number;
        std::optional<Uuid> uuid;
        std::optional<std::string> alternate;

        friend bool operator==(const SymbolInstancePin&, const SymbolInstancePin&) = default;
    };

    /// A symbol placed on a schematic sheet, referring to its definition
    /// (kicad::Symbol) by `lib_id`.  In current files `unit`, `body_style`, the five
    /// assembly flags and `uuid` are required; the angle must be cardinal.
    struct SymbolInstance {
        std::optional<std::string> lib_name;
        std::string lib_id;
        Placement at;
        /// 0 selects common artwork.
        std::optional<std::int64_t> unit;
        /// 1 is normal, 2 the De Morgan alternative when present.
        std::optional<std::int64_t> body_style;
        std::optional<Mirror> mirror;
        std::optional<bool> exclude_from_sim;
        std::optional<bool> in_bom;
        std::optional<bool> on_board;
        std::optional<bool> in_pos_files;
        std::optional<bool> dnp;
        std::optional<bool> fields_autoplaced;
        std::optional<Uuid> uuid;
        std::vector<Property> properties;
        std::vector<SymbolInstancePin> pins;
        std::optional<std::vector<InstanceProject<SymbolSheetInstance>>> instances;
        CustomProperties custom_properties;
        Extra extra;

        friend bool operator==(const SymbolInstance&, const SymbolInstance&) = default;
    };

}  // namespace kicad::schematic
