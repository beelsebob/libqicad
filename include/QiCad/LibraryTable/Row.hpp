/// @file
/// Library-table rows.  The conventions of LibraryTable.hpp apply.
#pragma once

#include <optional>
#include <string>

namespace qicad::libraryTable {

    /// One `(lib ...)` row.  The required properties are optional here so that a
    /// row missing one can be read leniently and written back as it was.
    struct Row {
        std::optional<std::string> name;  ///< the nickname: exact, case-sensitive
        std::optional<std::string> type;  ///< the backend type, as spelled in the file
        std::optional<std::string> uri;   ///< backend-specific location, variables unexpanded
        /// The backend option string, as written (see parseOptions).
        /// Absent and empty are equivalent; the writer always writes it.
        std::string options;
        /// Display-only description; absent and empty are equivalent.
        std::string description;
        /// Hidden from ordinary library-selection UI (still usable).
        bool hidden = false;
        /// Never validated, opened or enumerated.
        bool disabled = false;

        friend bool operator==(const Row&, const Row&) = default;
    };

}  // namespace qicad::libraryTable
