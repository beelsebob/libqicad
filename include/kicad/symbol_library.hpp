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
#include <utility>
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
    class SymbolLibrary {
    public:
        /// A new, empty library at the current format version.
        SymbolLibrary();

        /// The format version the library was read from (informational:
        /// writing always declares symbol_library::versions::current).
        [[nodiscard]] std::int64_t version() const noexcept { return version_; }

        [[nodiscard]] std::int64_t& version() noexcept { return version_; }

        void set_version(std::int64_t value) noexcept { version_ = value; }

        /// Written as `kicad_rw` (with this library's version) when unset.
        [[nodiscard]] const std::optional<std::string>& generator() const noexcept { return generator_; }

        [[nodiscard]] std::optional<std::string>& generator() noexcept { return generator_; }

        void set_generator(std::optional<std::string> value) { generator_ = std::move(value); }

        [[nodiscard]] const std::optional<std::string>& generator_version() const noexcept { return generator_version_; }

        [[nodiscard]] std::optional<std::string>& generator_version() noexcept { return generator_version_; }

        void set_generator_version(std::optional<std::string> value) { generator_version_ = std::move(value); }

        /// The historical `host` record, as read.  It is not written: the current
        /// format identifies the producer with `generator`.
        [[nodiscard]] const std::optional<symbol_library::LegacyHost>& host() const noexcept { return host_; }

        [[nodiscard]] std::optional<symbol_library::LegacyHost>& host() noexcept { return host_; }

        void set_host(std::optional<symbol_library::LegacyHost> value) { host_ = std::move(value); }

        /// Symbols in file order (a parent precedes every symbol extending it).
        /// Names must be unique.
        [[nodiscard]] const std::vector<symbol_library::Entry>& symbols() const noexcept { return symbols_; }

        [[nodiscard]] std::vector<symbol_library::Entry>& symbols() noexcept { return symbols_; }

        void set_symbols(std::vector<symbol_library::Entry> value) { symbols_ = std::move(value); }

        /// Conversions an older file needs that cannot be carried out.  While
        /// non-empty the library cannot be written; an application that has
        /// resolved them itself may clear the list.
        [[nodiscard]] const std::vector<Error>& upgrade_blockers() const noexcept { return upgrade_blockers_; }

        [[nodiscard]] std::vector<Error>& upgrade_blockers() noexcept { return upgrade_blockers_; }

        void set_upgrade_blockers(std::vector<Error> value) { upgrade_blockers_ = std::move(value); }

        [[nodiscard]] const std::vector<Comment>& leading_comments() const noexcept { return leading_comments_; }

        [[nodiscard]] std::vector<Comment>& leading_comments() noexcept { return leading_comments_; }

        void set_leading_comments(std::vector<Comment> value) { leading_comments_ = std::move(value); }

        [[nodiscard]] const std::vector<Comment>& trailing_comments() const noexcept { return trailing_comments_; }

        [[nodiscard]] std::vector<Comment>& trailing_comments() noexcept { return trailing_comments_; }

        void set_trailing_comments(std::vector<Comment> value) { trailing_comments_ = std::move(value); }

        /// The typed symbol with this name, or nullptr.
        [[nodiscard]] const schematic::LibSymbol* find(std::string_view name) const;
        [[nodiscard]] schematic::LibSymbol* find(std::string_view name);

        friend bool operator==(const SymbolLibrary&, const SymbolLibrary&) = default;

    private:
        explicit SymbolLibrary(detail::Blank) {}

        std::int64_t version_ = symbol_library::versions::current;
        std::optional<std::string> generator_;
        std::optional<std::string> generator_version_;
        std::optional<symbol_library::LegacyHost> host_;
        std::vector<symbol_library::Entry> symbols_;
        std::vector<Error> upgrade_blockers_;
        std::vector<Comment> leading_comments_;
        std::vector<Comment> trailing_comments_;

        friend struct detail::DocumentAccess;
    };

}  // namespace kicad
