// Data model of the KiCad symbol library file (`*.kicad_sym`).
//
// A library holds symbol definitions: the same `kicad::Symbol` a
// schematic caches in `lib_symbols`, read with the symbol-library rules.  The
// conventions of schematic.hpp apply: forms with a specified layout are
// typed, and everything else is kept in place as Unrecognized forms and
// Comments, so a read/write cycle loses nothing.
//
// Libraries are always written in the current format (symbolLibrary::versions::current)
// and older files are converted while they are read.  Content the current
// format cannot represent faithfully (a legacy arc without a consistent
// circle) is recorded in `SymbolLibrary::upgradeBlockers`, making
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
#include "kicad/symbol.hpp"
#include "kicad/symbolLibrary/entry.hpp"
#include "kicad/symbolLibrary/legacyHost.hpp"
#include "kicad/symbolLibrary/versions.hpp"
#include "kicad/unrecognized.hpp"

namespace kicad {

    /// The stroke width of a library-symbol shape that has no `stroke` (6 mil,
    /// with type `default`), in a library or a schematic's cache: supplied when
    /// such a shape is read, and written when a typed shape has none.
    inline constexpr double defaultShapeStrokeWidth = 0.1524;

    /// Whether `name` is a canonical standalone-library symbol name: nonempty,
    /// without `<`, `>`, `"`, `\`, `:`, tab, CR or LF.
    [[nodiscard]] bool isCanonicalSymbolName(std::string_view name) noexcept;

    /// A `.kicad_sym` document.
    class SymbolLibrary {
    public:
        /// A new, empty library at the current format version.
        SymbolLibrary();

        /// The format version the library was read from (informational:
        /// writing always declares symbolLibrary::versions::current).
        [[nodiscard]] std::int64_t version() const noexcept { return _version; }

        [[nodiscard]] std::int64_t& version() noexcept { return _version; }

        void setVersion(std::int64_t value) noexcept { _version = value; }

        /// Written as `kicad_rw` (with this library's version) when unset.
        [[nodiscard]] const std::optional<std::string>& generator() const noexcept { return _generator; }

        [[nodiscard]] std::optional<std::string>& generator() noexcept { return _generator; }

        void setGenerator(std::optional<std::string> value) { _generator = std::move(value); }

        [[nodiscard]] const std::optional<std::string>& generatorVersion() const noexcept { return _generatorVersion; }

        [[nodiscard]] std::optional<std::string>& generatorVersion() noexcept { return _generatorVersion; }

        void setGeneratorVersion(std::optional<std::string> value) { _generatorVersion = std::move(value); }

        /// The historical `host` record, as read.  It is not written: the current
        /// format identifies the producer with `generator`.
        [[nodiscard]] const std::optional<symbolLibrary::LegacyHost>& host() const noexcept { return _host; }

        [[nodiscard]] std::optional<symbolLibrary::LegacyHost>& host() noexcept { return _host; }

        void setHost(std::optional<symbolLibrary::LegacyHost> value) { _host = std::move(value); }

        /// Symbols in file order (a parent precedes every symbol extending it).
        /// Names must be unique.
        [[nodiscard]] const std::vector<symbolLibrary::Entry>& symbols() const noexcept { return _symbols; }

        [[nodiscard]] std::vector<symbolLibrary::Entry>& symbols() noexcept { return _symbols; }

        void setSymbols(std::vector<symbolLibrary::Entry> value) { _symbols = std::move(value); }

        /// Conversions an older file needs that cannot be carried out.  While
        /// non-empty the library cannot be written; an application that has
        /// resolved them itself may clear the list.
        [[nodiscard]] const std::vector<Error>& upgradeBlockers() const noexcept { return _upgradeBlockers; }

        [[nodiscard]] std::vector<Error>& upgradeBlockers() noexcept { return _upgradeBlockers; }

        void setUpgradeBlockers(std::vector<Error> value) { _upgradeBlockers = std::move(value); }

        [[nodiscard]] const std::vector<Comment>& leadingComments() const noexcept { return _leadingComments; }

        [[nodiscard]] std::vector<Comment>& leadingComments() noexcept { return _leadingComments; }

        void setLeadingComments(std::vector<Comment> value) { _leadingComments = std::move(value); }

        [[nodiscard]] const std::vector<Comment>& trailingComments() const noexcept { return _trailingComments; }

        [[nodiscard]] std::vector<Comment>& trailingComments() noexcept { return _trailingComments; }

        void setTrailingComments(std::vector<Comment> value) { _trailingComments = std::move(value); }

        /// The typed symbol with this name, or nullptr.
        [[nodiscard]] const Symbol* find(std::string_view name) const;
        [[nodiscard]] Symbol* find(std::string_view name);

        friend bool operator==(const SymbolLibrary&, const SymbolLibrary&) = default;

    private:
        explicit SymbolLibrary(detail::Blank) {}

        std::int64_t _version = symbolLibrary::versions::current;
        std::optional<std::string> _generator;
        std::optional<std::string> _generatorVersion;
        std::optional<symbolLibrary::LegacyHost> _host;
        std::vector<symbolLibrary::Entry> _symbols;
        std::vector<Error> _upgradeBlockers;
        std::vector<Comment> _leadingComments;
        std::vector<Comment> _trailingComments;

        friend struct detail::DocumentAccess;
    };

}  // namespace kicad
