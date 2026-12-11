// The footprint associations and pin-to-pad maps of library symbols.  The
// conventions of Schematic.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "QiCad/Drawing.hpp"

namespace qicad::schematic {

    /// `(footprint FOOTPRINT-LIBRARY-ID [(map MAP-NAME)])` in `associated_footprints`.
    struct AssociatedFootprint {
        std::string footprint;
        std::optional<std::string> map;  ///< Names one of the symbol's pin maps.
        Extra extra;

        friend bool operator==(const AssociatedFootprint&, const AssociatedFootprint&) = default;
    };

    /// `(associated_footprints (footprint ...) ...)`
    struct AssociatedFootprints {
        std::vector<AssociatedFootprint> footprints;
        Extra extra;  ///< Other children, kept verbatim.

        friend bool operator==(const AssociatedFootprints&, const AssociatedFootprints&) = default;
    };

    /// `(entry PIN-NUMBER PAD-NUMBER)`: both are strings, not necessarily numeric.
    struct SymbolPinMapEntry {
        std::string pin;
        std::string pad;

        friend bool operator==(const SymbolPinMapEntry&, const SymbolPinMapEntry&) = default;
    };

    /// `(pin_map MAP-NAME (entry ...) ...)`: a named pin-to-pad relation.
    struct SymbolPinMap {
        std::string name;
        std::vector<SymbolPinMapEntry> entries;
        Extra extra;

        friend bool operator==(const SymbolPinMap&, const SymbolPinMap&) = default;
    };

    /// `(pin_maps (pin_map ...) ...)`
    struct SymbolPinMaps {
        std::vector<SymbolPinMap> maps;
        Extra extra;  ///< Other children, kept verbatim.

        friend bool operator==(const SymbolPinMaps&, const SymbolPinMaps&) = default;
    };

}  // namespace qicad::schematic
