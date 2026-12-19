/// @file
/// Resolution of global and project library tables into the libraries an
/// application sees.  The conventions of LibraryTable.hpp apply.
#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/LibraryTable/Row.hpp"
#include "QiCad/LibraryTable/Variables.hpp"

namespace qicad::libraryTable {

    /// Whose table a library is in.
    enum class Scope {
        Global,   ///< The user's own table, for every project.
        Project,  ///< The project's table.
    };

    /// Whether a library can be used.
    enum class Availability {
        Available,           ///< a KiCad row whose URI is fully expanded (not checked to exist)
        Disabled,            ///< the row is disabled
        UnsupportedType,     ///< a backend this library does not implement; the row is kept as is
        UnresolvedVariable,  ///< the URI names a variable without a value
    };

    /// How library tables are resolved.
    struct ResolveOptions {
        /// Strict: a nested table that cannot be read, a nested-table cycle, an
        /// unresolved variable in a nested-table URI and a nickname defined twice
        /// in one scope fail the resolution.  Lenient: each is a diagnostic; the
        /// nested table contributes nothing and a later duplicate replaces the
        /// earlier definition (keeping its position).
        Validation validation = Validation::Strict;
        /// Environment and project variables.  When a project table is given and
        /// KIPRJMOD is not set here, it is the project table's directory.
        std::map<std::string, std::string> variables{};
        /// Also look variables up in the process environment.  Off by default:
        /// the format never consults it implicitly.
        bool useEnvironment = false;
        /// The name a variable without a value falls back on (expandUri()):
        /// libraryPaths::historicalAlias for KiCad's own.  None by default.
        FallbackName fallbackName{};
    };

    /// One library after resolution.
    struct ResolvedLibrary {
        /// The row as written in its table (its `name` is the nickname).
        Row row;
        /// The row's URI with variables expanded (relative paths are not made
        /// absolute: their meaning depends on the opening process).
        ExpandedUri uri;
        Scope scope = Scope::Global;  ///< Whose table it is in.
        /// The table file that holds the row.
        std::filesystem::path table;
        /// The row is hidden, or was reached through a hidden nested table.
        bool hidden = false;
        Availability availability = Availability::Available;  ///< Whether it can be used.

        /// The name library IDs use for it.
        [[nodiscard]] const std::string& nickname() const { return *row.name; }

        friend bool operator==(const ResolvedLibrary&, const ResolvedLibrary&) = default;
    };

    /// The libraries an application sees: one per nickname, in UI order (the
    /// position where a nickname first appeared, global rows first).
    struct ResolvedLibraries {
        std::vector<ResolvedLibrary> libraries;  ///< The libraries, in the order of the tables.

        /// The library with exactly this nickname, or nullptr.  Lookup never
        /// falls back from a project library to a global one it masks.
        [[nodiscard]] const ResolvedLibrary* find(std::string_view nickname) const;

        friend bool operator==(const ResolvedLibraries&, const ResolvedLibraries&) = default;
    };

}  // namespace qicad::libraryTable
