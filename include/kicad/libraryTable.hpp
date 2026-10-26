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
// resolveLibraryTables (io.hpp) performs that combination.
#pragma once

#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/libraryTable/kind.hpp"
#include "kicad/libraryTable/options.hpp"
#include "kicad/libraryTable/resolution.hpp"
#include "kicad/libraryTable/row.hpp"
#include "kicad/libraryTable/variables.hpp"
#include "kicad/libraryTable/versions.hpp"

namespace kicad {

    /// A library table document.
    class LibraryTable {
    public:
        /// An empty table of `kind` at the current version.
        explicit LibraryTable(libraryTable::Kind kind);

        [[nodiscard]] libraryTable::Kind kind() const noexcept { return _kind; }

        [[nodiscard]] libraryTable::Kind& kind() noexcept { return _kind; }

        void setKind(libraryTable::Kind value) noexcept { _kind = value; }

        /// The declared version, or nothing when it is missing or not an integer
        /// (accepted for compatibility).  The writer always declares
        /// libraryTable::versions::current.
        [[nodiscard]] const std::optional<std::int64_t>& version() const noexcept { return _version; }

        [[nodiscard]] std::optional<std::int64_t>& version() noexcept { return _version; }

        void setVersion(std::optional<std::int64_t> value) { _version = std::move(value); }

        /// Rows in file order, which the writer keeps.
        [[nodiscard]] const std::vector<libraryTable::Row>& rows() const noexcept { return _rows; }

        [[nodiscard]] std::vector<libraryTable::Row>& rows() noexcept { return _rows; }

        void setRows(std::vector<libraryTable::Row> value) { _rows = std::move(value); }

        /// The row with exactly this nickname, or nullptr.  When a (non-canonical)
        /// table defines it more than once, the last definition is the one used.
        [[nodiscard]] const libraryTable::Row* find(std::string_view nickname) const;
        [[nodiscard]] libraryTable::Row* find(std::string_view nickname);

        friend bool operator==(const LibraryTable&, const LibraryTable&) = default;

    private:
        explicit LibraryTable(detail::Blank) {}

        libraryTable::Kind _kind = libraryTable::Kind::Footprint;
        std::optional<std::int64_t> _version;
        std::vector<libraryTable::Row> _rows;

        friend struct detail::DocumentAccess;
    };

}  // namespace kicad
