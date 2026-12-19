/// @file
/// Symbol and sheet instance data.  The conventions of Schematic.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "QiCad/Drawing.hpp"

namespace qicad::schematic {

    /// How a placed symbol's pins find their footprint pads.
    enum class PinMapMode {
        LibraryDefault,  ///< `library_default`: the association matching the assigned footprint.
        NamedMap,        ///< `named_map`: the library pin map named by `map`.
        Identity,        ///< `identity`: each pin's own number; maps and edits are ignored.
        Delegate,        ///< `delegate`: unit 1's override for the same reference.
    };

    /// `(edit PIN-NUMBER PAD-NUMBER)`: one sparse pin-to-pad replacement.
    struct PinMapEdit {
        std::string pin;  ///< The pin's number.
        std::string pad;  ///< The pad's number.

        friend bool operator==(const PinMapEdit&, const PinMapEdit&) = default;
    };

    /// `(pin_map_override (mode MODE) [(map NAME)] [(edit PIN PAD)]...)` on a
    /// placed symbol or one of its instance variants.  A repeated mode or map
    /// keeps the last value; edits keep their order and the first one for a
    /// pin is used.  Written only when it is not library default with no edits.
    struct PinMapOverride {
        PinMapMode mode = PinMapMode::LibraryDefault;  ///< How pads are found.
        std::string map;                               ///< The map's name, for PinMapMode::NamedMap.
        std::vector<PinMapEdit> edits;                 ///< The pins joined to other pads.
        Extra extra;                                   ///< What else it holds: comments, and members this library does not type.

        /// Library default with no edits: what an absent override means.
        [[nodiscard]] bool isDefault() const { return mode == PinMapMode::LibraryDefault && edits.empty(); }

        friend bool operator==(const PinMapOverride&, const PinMapOverride&) = default;
    };

    /// `(variant (name STRING) [FLAG...] (field (name STRING) (value STRING))...
    /// [(symbol_override LIBRARY-ID)] [(pin_map_override ...)])` in a symbol or sheet instance: how the
    /// instance differs in a design variant.  For files before 20260306 the
    /// stored `in_bom` bit had the opposite meaning; it is inverted on read.
    struct Variant {
        std::string name;                           ///< The variant's name.
        std::optional<bool> dnp;                    ///< Whether it is left unpopulated.
        std::optional<bool> excludeFromSimulation;  ///< Whether it is left out of simulation.
        std::optional<bool> inBom;                  ///< Whether it is in the bill of materials.
        std::optional<bool> onBoard;                ///< Whether it is on the board.
        std::optional<bool> inPositionFiles;        ///< Whether it is in position files.
        std::vector<VariantField> fields;           ///< The fields given other values.
        std::optional<std::string> symbolOverride;  ///< Symbols only.
        /// Symbols only: an explicit `pin_map_override`.  When absent the
        /// variant inherits the placed symbol's base override.
        std::optional<PinMapOverride> pinMapOverride;
        Extra extra;  ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const Variant&, const Variant&) = default;
    };

    /// `(path UUID-PATH (reference R) (unit N) [(variant ...)]...)` under a
    /// placed symbol's `instances`: the symbol in one use of its sheet.  A
    /// sheet used several times in the hierarchy places each of its symbols
    /// once per use, each copy with its own reference; `path` (the sheet
    /// UUIDs from the root) says which.
    struct SymbolSheetInstance {
        std::string path;                      ///< The UUIDs of the sheets from the root, each after a slash.
        std::optional<std::string> reference;  ///< The symbol's reference there.
        std::optional<std::int64_t> unit;      ///< The unit it is there.
        std::vector<Variant> variants;         ///< How it differs in each variant.
        Extra extra;                           ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const SymbolSheetInstance&, const SymbolSheetInstance&) = default;
    };

    /// `(path UUID-PATH (page PAGE) [(variant ...)]...)`, used by sheet
    /// `instances` and the root `sheet_instances`.
    struct SheetInstance {
        std::string path;                 ///< The UUIDs of the sheets from the root, each after a slash.
        std::optional<std::string> page;  ///< The sheet's page number there.
        std::vector<Variant> variants;    ///< How it differs in each variant.
        Extra extra;                      ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const SheetInstance&, const SheetInstance&) = default;
    };

    /// `(project NAME (path ...) ...)` inside `instances`.
    template <class Path>
    struct InstanceProject {
        std::string name;         ///< The project's name.
        std::vector<Path> paths;  ///< The uses recorded for it.
        Extra extra;              ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const InstanceProject&, const InstanceProject&) = default;
    };

    /// Legacy root-level `(symbol_instances (path ...) ...)` entry.  The path is
    /// the full instance path, ending in the placed symbol's UUID.
    struct LegacySymbolSheetInstance {
        std::string path;                      ///< The UUIDs of the sheets from the root, then the symbol's.
        std::optional<std::string> reference;  ///< The symbol's reference there.
        std::optional<std::int64_t> unit;      ///< The unit it is there.
        std::optional<std::string> value;      ///< The symbol's value there.
        std::optional<std::string> footprint;  ///< The symbol's footprint there.
        Extra extra;                           ///< What else it holds: comments, and members this library does not type.

        friend bool operator==(const LegacySymbolSheetInstance&, const LegacySymbolSheetInstance&) = default;
    };

}  // namespace qicad::schematic
