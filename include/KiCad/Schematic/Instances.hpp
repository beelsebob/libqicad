// Symbol and sheet instance data.  The conventions of Schematic.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "KiCad/Drawing.hpp"

namespace kicad::schematic {

    /// How a placed symbol's pins find their footprint pads.
    enum class PinMapMode {
        LibraryDefault,  ///< `library_default`: the association matching the assigned footprint.
        NamedMap,        ///< `named_map`: the library pin map named by `map`.
        Identity,        ///< `identity`: each pin's own number; maps and edits are ignored.
        Delegate,        ///< `delegate`: unit 1's override for the same reference.
    };

    /// `(edit PIN-NUMBER PAD-NUMBER)`: one sparse pin-to-pad replacement.
    struct PinMapEdit {
        std::string pin;
        std::string pad;

        friend bool operator==(const PinMapEdit&, const PinMapEdit&) = default;
    };

    /// `(pin_map_override (mode MODE) [(map NAME)] [(edit PIN PAD)]...)` on a
    /// placed symbol or one of its instance variants.  A repeated mode or map
    /// keeps the last value; edits keep their order and the first one for a
    /// pin is used.  Written only when it is not library default with no edits.
    struct PinMapOverride {
        PinMapMode mode = PinMapMode::LibraryDefault;
        std::string map;
        std::vector<PinMapEdit> edits;
        Extra extra;

        /// Library default with no edits: what an absent override means.
        [[nodiscard]] bool isDefault() const { return mode == PinMapMode::LibraryDefault && edits.empty(); }

        friend bool operator==(const PinMapOverride&, const PinMapOverride&) = default;
    };

    /// `(variant (name STRING) [FLAG...] (field (name STRING) (value STRING))...
    /// [(symbol_override LIBRARY-ID)] [(pin_map_override ...)])` in a symbol or sheet instance: how the
    /// instance differs in a design variant.  For files before 20260306 the
    /// stored `in_bom` bit had the opposite meaning; it is inverted on read.
    struct Variant {
        std::string name;
        std::optional<bool> dnp;
        std::optional<bool> excludeFromSimulation;
        std::optional<bool> inBom;
        std::optional<bool> onBoard;
        std::optional<bool> inPositionFiles;
        std::vector<VariantField> fields;
        std::optional<std::string> symbolOverride;  ///< Symbols only.
        /// Symbols only: an explicit `pin_map_override`.  When absent the
        /// variant inherits the placed symbol's base override.
        std::optional<PinMapOverride> pinMapOverride;
        Extra extra;

        friend bool operator==(const Variant&, const Variant&) = default;
    };

    /// `(path UUID-PATH (reference R) (unit N) [(variant ...)]...)` under a
    /// placed symbol's `instances`: the symbol in one use of its sheet.  A
    /// sheet used several times in the hierarchy places each of its symbols
    /// once per use, each copy with its own reference; `path` (the sheet
    /// UUIDs from the root) says which.
    struct SymbolSheetInstance {
        std::string path;
        std::optional<std::string> reference;
        std::optional<std::int64_t> unit;
        std::vector<Variant> variants;
        Extra extra;

        friend bool operator==(const SymbolSheetInstance&, const SymbolSheetInstance&) = default;
    };

    /// `(path UUID-PATH (page PAGE) [(variant ...)]...)`, used by sheet
    /// `instances` and the root `sheet_instances`.
    struct SheetInstance {
        std::string path;
        std::optional<std::string> page;
        std::vector<Variant> variants;
        Extra extra;

        friend bool operator==(const SheetInstance&, const SheetInstance&) = default;
    };

    /// `(project NAME (path ...) ...)` inside `instances`.
    template <class Path>
    struct InstanceProject {
        std::string name;
        std::vector<Path> paths;
        Extra extra;

        friend bool operator==(const InstanceProject&, const InstanceProject&) = default;
    };

    /// Legacy root-level `(symbol_instances (path ...) ...)` entry.  The path is
    /// the full instance path, ending in the placed symbol's UUID.
    struct LegacySymbolSheetInstance {
        std::string path;
        std::optional<std::string> reference;
        std::optional<std::int64_t> unit;
        std::optional<std::string> value;
        std::optional<std::string> footprint;
        Extra extra;

        friend bool operator==(const LegacySymbolSheetInstance&, const LegacySymbolSheetInstance&) = default;
    };

}  // namespace kicad::schematic
