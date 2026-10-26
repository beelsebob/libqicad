// Data model of the KiCad symbol library file (`*.kicad_sym`).
//
// A library holds symbol definitions: the same `kicad::LibSymbol` a
// schematic caches in `lib_symbols`, read with the symbol-library rules.  The
// conventions of schematic.hpp apply: forms with a specified layout are
// typed, and everything else is kept in place as Unrecognized forms and
// Comments, so a read/write cycle loses nothing.
//
// Libraries are always written in the current format (symbol_library::versions::current)
// and older files are converted while they are read.  Content the current
// format cannot represent faithfully (a legacy arc without a consistent
// circle) is recorded in `SymbolLibrary::upgrade_blockers`, making
// writing fail with ErrorCode::ConversionRefused.
//
// Names are local: a qualified `Lib:Part` is read as `Part`.  Derived symbols
// keep their `extends` relationship: inherited bodies, pins and fields are
// never copied into them, and only their canonical members (`extends`,
// fields, footprint associations, pin maps and embedded resources) are
// typed; anything else in them is kept verbatim in `items`.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/schematic/lib_symbol.hpp"
#include "kicad/symbol_library/entry.hpp"
#include "kicad/symbol_library/legacy_host.hpp"
#include "kicad/symbol_library/versions.hpp"
#include "kicad/unrecognized.hpp"

namespace kicad {

    /// The stroke width of a library-symbol shape that has no `stroke` (6 mil,
    /// with type `default`), in a library or a schematic's cache: supplied when
    /// such a shape is read, and written when a typed shape has none.
    inline constexpr double default_shape_stroke_width = 0.1524;

    /// Whether `name` is a canonical standalone-library symbol name: nonempty,
    /// without `<`, `>`, `"`, `\`, `:`, tab, CR or LF.
    [[nodiscard]] bool is_canonical_symbol_name(std::string_view name) noexcept;

    /// A `.kicad_sym` document.
    struct SymbolLibrary {
        /// The format version the library was read from (informational:
        /// writing always declares symbol_library::versions::current).
        std::int64_t version = symbol_library::versions::current;
        /// Written as `kicad_rw` (with this library's version) when unset.
        std::optional<std::string> generator;
        std::optional<std::string> generator_version;
        /// The historical `host` record, as read.  It is not written: the current
        /// format identifies the producer with `generator`.
        std::optional<symbol_library::LegacyHost> host;
        /// Symbols in file order (a parent precedes every symbol extending it).
        /// Names must be unique.
        std::vector<symbol_library::Entry> symbols;
        /// Conversions an older file needs that cannot be carried out.  While
        /// non-empty the library cannot be written; an application that has
        /// resolved them itself may clear the list.
        std::vector<Error> upgrade_blockers;
        std::vector<Comment> leading_comments;
        std::vector<Comment> trailing_comments;

        /// A new, empty library at the current format version.
        [[nodiscard]] static SymbolLibrary make_new();

        /// The typed symbol with this name, or nullptr.
        [[nodiscard]] const schematic::LibSymbol* find(std::string_view name) const;
        [[nodiscard]] schematic::LibSymbol* find(std::string_view name);

        friend bool operator==(const SymbolLibrary&, const SymbolLibrary&) = default;
    };

}  // namespace kicad
