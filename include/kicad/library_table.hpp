// Data model of KiCad library tables: `fp-lib-table` (footprint libraries)
// and `sym-lib-table` (symbol libraries).
//
// A library table is configuration, not library content: each row maps a
// nickname to a backend type and a location (URI), with a backend option
// string, a description and two flags.  Both kinds share one grammar and
// differ only in their root record and in how backend types are matched
// (case-insensitively for footprint tables, exactly for symbol tables).
//
// A project table lives in the project directory and a global one in the
// user's configuration; an application combines the two at run time, and a
// row of type `Table` includes another table of the same kind.
// resolve_library_tables (io.hpp) performs that combination.
#pragma once

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "kicad/library_table/kind.hpp"
#include "kicad/library_table/options.hpp"
#include "kicad/library_table/resolution.hpp"
#include "kicad/library_table/row.hpp"
#include "kicad/library_table/variables.hpp"
#include "kicad/library_table/versions.hpp"

namespace kicad {

    /// A library table document.
    struct LibraryTable {
        library_table::Kind kind = library_table::Kind::Footprint;
        /// The declared version, or nothing when it is missing or not an integer
        /// (accepted for compatibility).  The writer always declares
        /// library_table::versions::current.
        std::optional<std::int64_t> version;
        /// Rows in file order, which the writer keeps.
        std::vector<library_table::Row> rows;

        /// An empty table of `kind` at the current version.
        [[nodiscard]] static LibraryTable make_new(library_table::Kind kind);

        /// The row with exactly this nickname, or nullptr.  When a (non-canonical)
        /// table defines it more than once, the last definition is the one used.
        [[nodiscard]] const library_table::Row* find(std::string_view nickname) const;
        [[nodiscard]] library_table::Row* find(std::string_view nickname);

        friend bool operator==(const LibraryTable&, const LibraryTable&) = default;
    };

}  // namespace kicad
