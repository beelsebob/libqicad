/// @file
/// The footprint libraries an application sees, and the footprints they hold, as
/// `docs/Library Table File Format.md` describes them: a global and a project
/// `fp-lib-table` combined (LibraryTable::resolve), each footprint read when it
/// is first wanted.
///
/// See LibraryPaths.hpp for the variables a table's URIs are expanded with.
#pragma once

#include <expected>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

#include "QiCad/Common.hpp"
#include "QiCad/Footprint.hpp"
#include "QiCad/LibraryTable.hpp"

namespace qicad {

    namespace footprintLibraries {

        /// Why a footprint cannot be had: footprint_link_issues' reasons.
        enum class Problem {
            NoLibrary,           ///< No library has the nickname.
            LibraryDisabled,     ///< Its library's row is disabled.
            LibraryUnavailable,  ///< Its library cannot be opened: a backend this library does not
                                 ///< read, a variable with no value, or no directory at its location.
            NoFootprint,         ///< The library has no file for a footprint of that name.
            Unreadable,          ///< Its file exists but cannot be read.  Not a footprint_link_issues
                                 ///< finding: KiCad's check only asks whether the file exists.
        };

        /// `no_library`, `library_disabled`, `library_unavailable`, `no_footprint` or `unreadable`.
        [[nodiscard]] std::string_view to_string(Problem problem) noexcept;

        /// Why a footprint cannot be had, and what was found wanting.
        struct Missing {
            Problem problem = Problem::NoLibrary;  ///< Which part of the way to it is wanting.
            /// What was found wanting, in our own words.
            std::string message;
            /// For LibraryUnavailable: the library's URI, its variables
            /// expanded (those without a value left as written).
            std::string uri{};

            friend bool operator==(const Missing&, const Missing&) = default;
        };

        /// A footprint, or why there is none.
        using Lookup = std::expected<std::shared_ptr<const Footprint>, Missing>;

    }  // namespace footprintLibraries

    /// The footprint libraries of a global and a project table.  Each footprint
    /// is read (leniently) the first time it is wanted, and kept.  Safe to use
    /// from several threads at once.
    class FootprintLibraries {
    public:
        /// The libraries `libraries` resolves to.
        explicit FootprintLibraries(libraryTable::ResolvedLibraries libraries);

        FootprintLibraries(const FootprintLibraries&) = delete;
        FootprintLibraries& operator=(const FootprintLibraries&) = delete;
        ~FootprintLibraries();

        /// The libraries of `globalTable` and `projectTable` (either may be
        /// absent), as LibraryTable::resolve combines them under `options`.
        /// A global table that does not exist counts as absent.
        [[nodiscard]] static Result<ReadResult<std::shared_ptr<const FootprintLibraries>>> open(const std::optional<std::filesystem::path>& globalTable,
                                                                                                const std::optional<std::filesystem::path>& projectTable,
                                                                                                const libraryTable::ResolveOptions& options = {});

        /// The libraries looked in, as the library tables give them.
        [[nodiscard]] const libraryTable::ResolvedLibraries& libraries() const noexcept { return _libraries; }

        /// The footprint `libraryId` (`NICKNAME:ITEM`, split at its first colon;
        /// all of it the item, with an empty nickname, when it has none) names,
        /// or why there is none.  A library is a `.pretty` directory (any
        /// directory) holding `ITEM.kicad_mod`; a relative path is taken from
        /// the current directory.  Only the `KiCad` backend is read.
        [[nodiscard]] footprintLibraries::Lookup find(std::string_view libraryId) const;

    private:
        libraryTable::ResolvedLibraries _libraries;
        mutable std::mutex _mutex;
        mutable std::map<std::string, footprintLibraries::Lookup, std::less<>> _found;
    };

}  // namespace qicad
