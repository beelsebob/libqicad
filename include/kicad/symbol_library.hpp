// Data model of the KiCad symbol library file (`*.kicad_sym`).
//
// A library holds symbol definitions: the same `kicad::LibSymbol` a
// schematic caches in `lib_symbols`, read with the symbol-library rules.  The
// conventions of schematic.hpp apply: forms with a specified layout are
// typed, and everything else is kept as `sexpr::Node`s in place, so a
// read/write cycle loses nothing.
//
// Libraries are always written in the current format (sym_versions::current)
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
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/schematic.hpp"
#include "kicad/sexpr.hpp"

namespace kicad {

    /// Format versions that change how a symbol library is read.
    namespace sym_versions {
        /// Newest format this library reads, and the format it writes.
        inline constexpr std::int64_t current = 20261015;
        /// The initial modern (S-expression) symbol-library format.
        inline constexpr std::int64_t oldest = 20200126;
        inline constexpr std::int64_t generator = 20200827;             ///< `generator` replaced `host`
        inline constexpr std::int64_t overbar_text = 20210606;          ///< `~TEXT~` overbars converted before this
        inline constexpr std::int64_t modern_arcs = 20211014;           ///< start/mid/end arcs
        inline constexpr std::int64_t text_box_at_size = 20220328;      ///< Text box start/end -> at/size
        inline constexpr std::int64_t field_ids_dropped = 20220914;     ///< Fields stopped writing numeric ids
        inline constexpr std::int64_t bar_delimits_atoms = 20240529;    ///< `|` delimits atoms; embedded files
        inline constexpr std::int64_t embedded_checksum = 20240819;     ///< Embedded-file checksum algorithm changed (kept verbatim)
        inline constexpr std::int64_t normalized_hide = 20241004;       ///< Bare `hide` before this
        inline constexpr std::int64_t literal_tilde = 20250318;         ///< `~` meant "empty" pin text before this
        inline constexpr std::int64_t explicit_body_styles = 20250827;  ///< Body styles reliably declared
        inline constexpr std::int64_t stacked_pins = 20250901;          ///< Stacked-pin notation `[ITEM,...]`
        inline constexpr std::int64_t stacked_pin_escapes = 20260622;   ///< Escapes in stacked-pin items
        inline constexpr std::int64_t font_base_thickness = 20260826;   ///< Bold stroke-font thickness is the base width
    }  // namespace sym_versions

    /// The stroke width of a library-symbol shape that has no `stroke` (6 mil,
    /// with type `default`), in a library or a schematic's cache: supplied when
    /// such a shape is read, and written when a typed shape has none.
    inline constexpr double default_shape_stroke_width = 0.1524;

    /// `(host eeschema [HOST-VERSION])`: the producer record of files before
    /// 20200827.
    struct LegacyHost {
        std::string name;
        std::optional<std::string> version;

        friend bool operator==(const LegacyHost&, const LegacyHost&) = default;
    };

    /// Whether `name` is a canonical standalone-library symbol name: nonempty,
    /// without `<`, `>`, `"`, `\`, `:`, tab, CR or LF.
    [[nodiscard]] bool is_canonical_symbol_name(std::string_view name) noexcept;

    /// A child of `kicad_symbol_lib`: a symbol, or kept verbatim (comments and
    /// unknown root members).
    using SymbolLibraryEntry = std::variant<LibSymbol, sexpr::Node>;

    /// A `.kicad_sym` document.
    struct SymbolLibrary {
        /// The format version the library was read from (informational:
        /// writing always declares sym_versions::current).
        std::int64_t version = sym_versions::current;
        /// Written as `kicad_rw` (with this library's version) when unset.
        std::optional<std::string> generator;
        std::optional<std::string> generator_version;
        /// The historical `host` record, as read.  It is not written: the current
        /// format identifies the producer with `generator`.
        std::optional<LegacyHost> host;
        /// Symbols in file order (a parent precedes every symbol extending it).
        /// Names must be unique.
        std::vector<SymbolLibraryEntry> symbols;
        /// Conversions an older file needs that cannot be carried out.  While
        /// non-empty the library cannot be written; an application that has
        /// resolved them itself may clear the list.
        std::vector<Error> upgrade_blockers;
        std::vector<sexpr::Comment> leading_comments;
        std::vector<sexpr::Comment> trailing_comments;

        /// A new, empty library at the current format version.
        [[nodiscard]] static SymbolLibrary make_new();

        /// The typed symbol with this name, or nullptr.
        [[nodiscard]] const LibSymbol* find(std::string_view name) const;
        [[nodiscard]] LibSymbol* find(std::string_view name);

        friend bool operator==(const SymbolLibrary&, const SymbolLibrary&) = default;
    };

}  // namespace kicad
