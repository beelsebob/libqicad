// Resolution of global and project library tables into the libraries an
// application sees.  The conventions of library_table.hpp apply.
#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/library_table/row.hpp"
#include "kicad/library_table/variables.hpp"

namespace kicad {

    enum class LibraryTableScope {
        Global,
        Project,
    };

    enum class LibraryAvailability {
        Available,           ///< a KiCad row whose URI is fully expanded (not checked to exist)
        Disabled,            ///< the row is disabled
        UnsupportedType,     ///< a backend this library does not implement; the row is kept as is
        UnresolvedVariable,  ///< the URI names a variable without a value
    };

    struct LibraryTableResolveOptions {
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
        bool use_environment = false;
    };

    /// One library after resolution.
    struct ResolvedLibrary {
        /// The row as written in its table (its `name` is the nickname).
        LibraryTableRow row;
        /// The row's URI with variables expanded (relative paths are not made
        /// absolute: their meaning depends on the opening process).
        ExpandedLibraryUri uri;
        LibraryTableScope scope = LibraryTableScope::Global;
        /// The table file that holds the row.
        std::filesystem::path table;
        /// The row is hidden, or was reached through a hidden nested table.
        bool hidden = false;
        LibraryAvailability availability = LibraryAvailability::Available;

        [[nodiscard]] const std::string& nickname() const { return *row.name; }

        friend bool operator==(const ResolvedLibrary&, const ResolvedLibrary&) = default;
    };

    /// The libraries an application sees: one per nickname, in UI order (the
    /// position where a nickname first appeared, global rows first).
    struct ResolvedLibraries {
        std::vector<ResolvedLibrary> libraries;

        /// The library with exactly this nickname, or nullptr.  Lookup never
        /// falls back from a project library to a global one it masks.
        [[nodiscard]] const ResolvedLibrary* find(std::string_view nickname) const;

        friend bool operator==(const ResolvedLibraries&, const ResolvedLibraries&) = default;
    };

}  // namespace kicad
