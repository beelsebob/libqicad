// Symbol and sheet instance data.  The conventions of schematic.hpp apply.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "kicad/drawing.hpp"

namespace kicad::schematic {

    /// `(path UUID-PATH (reference R) (unit N) [(variant ...)]...)` under a
    /// symbol's `instances`.  Variant lists are kept verbatim in `extra` (with
    /// `in_bom` inverted for files before 20260306, whose bit had the opposite
    /// meaning).
    struct SymbolInstance {
        std::string path;
        std::optional<std::string> reference;
        std::optional<std::int64_t> unit;
        Extra extra;

        friend bool operator==(const SymbolInstance&, const SymbolInstance&) = default;
    };

    /// `(path UUID-PATH (page PAGE) [(variant ...)]...)`, used by sheet
    /// `instances` and the root `sheet_instances`.
    struct SheetInstance {
        std::string path;
        std::optional<std::string> page;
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
    struct LegacySymbolInstance {
        std::string path;
        std::optional<std::string> reference;
        std::optional<std::int64_t> unit;
        std::optional<std::string> value;
        std::optional<std::string> footprint;
        Extra extra;

        friend bool operator==(const LegacySymbolInstance&, const LegacySymbolInstance&) = default;
    };

}  // namespace kicad::schematic
