/// @file
/// The symbol libraries an application sees, and the definitions they hold, as
/// `docs/Library Table File Format.md` and `docs/Symbol File Format.md`
/// describe them: a global and a project `sym-lib-table` combined
/// (LibraryTable::resolve), each library read when a symbol is first wanted from
/// it, and a derived symbol flattened into its effective definition.
///
/// See LibraryPaths.hpp for the variables a table's URIs are expanded with.
#pragma once

#include <expected>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

#include "QiCad/Common.hpp"
#include "QiCad/LibraryTable.hpp"
#include "QiCad/Symbol.hpp"

namespace qicad {

    namespace symbolLibraries {

        /// Why a library symbol cannot be had: lib_symbol_issues' reasons.
        enum class Problem {
            NoLibrary,           ///< No library has the nickname.
            LibraryDisabled,     ///< Its library's row is disabled.
            LibraryUnavailable,  ///< Its library cannot be opened: a backend this library does not
                                 ///< read, a variable with no value, or a file that cannot be read.
            NoSymbol,            ///< The library has no symbol of that name (or not its parent).
        };

        /// `no_library`, `library_disabled`, `library_unavailable` or `no_symbol`.
        [[nodiscard]] std::string_view to_string(Problem problem) noexcept;

        /// Why a symbol cannot be had, and what was found wanting.
        struct Missing {
            Problem problem = Problem::NoLibrary;  ///< Which part of the way to it is wanting.
            /// What was found wanting, in our own words.
            std::string message;
            /// For LibraryUnavailable: the library's URI, its variables
            /// expanded (those without a value left as written).
            std::string uri{};

            friend bool operator==(const Missing&, const Missing&) = default;
        };

        /// A symbol's effective definition, or why there is none.
        using Lookup = std::expected<std::shared_ptr<const Symbol>, Missing>;

        /// A library identifier, `NICKNAME:ITEM`, split at its first colon (all of
        /// it the item when it has none).
        struct LibraryId {
            std::string nickname;  ///< The library's nickname; empty when the identifier has none.
            std::string item;      ///< The symbol's name.

            friend bool operator==(const LibraryId&, const LibraryId&) = default;
        };

        /// `id`, split into its library and its symbol.
        [[nodiscard]] LibraryId splitLibraryId(std::string_view id);

    }  // namespace symbolLibraries

    /// The effective definition of the symbol named `name`, whose library's
    /// symbols `find` gives by name: itself for a root symbol; for a derived
    /// one, its root's bodies, pins, units and options (its exclusion flags
    /// included), with each descendant's overrides applied from the root's
    /// child down.  A descendant's mandatory field (Reference, Value, Footprint,
    /// Datasheet, Description) with text replaces the inherited one whole, and
    /// one without text changes nothing; any other field replaces the
    /// inherited one of its name, or is added.  Keywords (`ki_keywords`) and
    /// footprint filters (`ki_fp_filters`) are replaced only by ones with text;
    /// the unit lock (`ki_locked`) is the root's.  Each definition's fields are
    /// taken as its format defines them: all five mandatory fields, those it
    /// lacks with their defaults, mandatory names in any case, and a legacy
    /// `ki_description` giving the description its text in file order (so a
    /// descendant's with text replaces the inherited description whole).  Pin
    /// maps and footprint associations come together from the nearest
    /// definition, the requested one first, with either nonempty (else the
    /// root's).  The result has `name` as its library ID and no `extends`, its
    /// bodies renamed after it.  Fails with ErrorCode::InvalidArgument when
    /// `find` has no symbol of that name, and ErrorCode::InvalidValue when it
    /// has not a parent, or the parents form a cycle.
    [[nodiscard]] Result<Symbol> flattenedSymbol(std::string_view name, const std::function<const Symbol*(std::string_view)>& find);

    /// The symbol libraries of a global and a project table.  Each library is
    /// read (leniently) the first time a symbol is wanted from it, and kept, as
    /// is each symbol's effective definition.  Safe to use from several
    /// threads at once.
    class SymbolLibraries {
    public:
        /// The libraries `libraries` resolves to.
        explicit SymbolLibraries(libraryTable::ResolvedLibraries libraries);

        SymbolLibraries(const SymbolLibraries&) = delete;
        SymbolLibraries& operator=(const SymbolLibraries&) = delete;
        ~SymbolLibraries();

        /// The libraries of `globalTable` and `projectTable` (either may be
        /// absent), as LibraryTable::resolve combines them under `options`.
        /// A global table that does not exist counts as absent.
        [[nodiscard]] static Result<ReadResult<std::shared_ptr<const SymbolLibraries>>> open(const std::optional<std::filesystem::path>& globalTable,
                                                                                             const std::optional<std::filesystem::path>& projectTable,
                                                                                             const libraryTable::ResolveOptions& options = {});

        /// The libraries looked in, as the library tables give them.
        [[nodiscard]] const libraryTable::ResolvedLibraries& libraries() const noexcept { return _libraries; }

        /// The effective definition `libraryId` (`NICKNAME:ITEM`) names, or why
        /// there is none.  A library that is a `.kicad_symdir` directory (or any
        /// directory) is read as a symbol library directory, anything else as a
        /// `.kicad_sym` file; a relative path is taken from the current
        /// directory.  Only the `KiCad` backend is read.
        [[nodiscard]] symbolLibraries::Lookup find(std::string_view libraryId) const;

    private:
        struct Loaded;

        libraryTable::ResolvedLibraries _libraries;
        mutable std::mutex _mutex;
        mutable std::map<std::string, std::shared_ptr<const Loaded>, std::less<>> _loaded;
        mutable std::map<std::string, symbolLibraries::Lookup, std::less<>> _found;
    };

}  // namespace qicad
