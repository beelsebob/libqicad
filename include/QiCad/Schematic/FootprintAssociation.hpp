/// @file
/// The footprint associations and pin-to-pad maps of library symbols.  The
/// conventions of Schematic.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "QiCad/Drawing.hpp"

namespace qicad::schematic {

    /// `(footprint FOOTPRINT-LIBRARY-ID [(map MAP-NAME)])` in `associated_footprints`.
    struct AssociatedFootprint {
        std::string footprint;           ///< The footprint's library ID.
        std::optional<std::string> map;  ///< Names one of the symbol's pin maps.
        Extra extra;                     ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const AssociatedFootprint&, const AssociatedFootprint&) = default;
    };

    /// `(associated_footprints (footprint ...) ...)`
    struct AssociatedFootprints {
        std::vector<AssociatedFootprint> footprints;  ///< The footprints, in file order.
        Extra extra;                                  ///< Other children, kept verbatim.

        friend bool operator==(const AssociatedFootprints&, const AssociatedFootprints&) = default;
    };

    /// `(entry PIN-NUMBER PAD-NUMBER)`: both are strings, not necessarily numeric.
    struct SymbolPinMapEntry {
        std::string pin;  ///< The pin's number.
        std::string pad;  ///< The pad's number.

        friend bool operator==(const SymbolPinMapEntry&, const SymbolPinMapEntry&) = default;
    };

    /// `(pin_map MAP-NAME (entry ...) ...)`: a named pin-to-pad relation.
    struct SymbolPinMap {
        std::string name;                        ///< The map's name.
        std::vector<SymbolPinMapEntry> entries;  ///< What each pin is joined to.
        Extra extra;                             ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const SymbolPinMap&, const SymbolPinMap&) = default;
    };

    /// `(pin_maps (pin_map ...) ...)`
    struct SymbolPinMaps {
        std::vector<SymbolPinMap> maps;  ///< The maps, in file order.
        Extra extra;                     ///< Other children, kept verbatim.

        friend bool operator==(const SymbolPinMaps&, const SymbolPinMaps&) = default;
    };

}  // namespace qicad::schematic
