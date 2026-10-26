// Data model of KiCad database library descriptors (`*.kicad_dbl`).
//
// A descriptor is JSON configuration for a database-backed symbol library: an
// ODBC connection and, for each database table exposed as a sub-library, the
// columns that supply the row key, symbol and footprint identifiers, intrinsic
// symbol properties and ordinary fields.  It holds neither the database nor
// any symbols, and nothing here connects to a database.
//
// As in the project model, a scalar member with a documented default is a
// std::optional: absent means the default and is not written.  `meta.version`
// is required.  The other members canonical output requires (a table's name,
// table, key, symbols and footprints columns, a field's column and name) are
// always written; when absent on reading they are empty.  Unknown members of every object are kept
// in its `extra`.  An `extra` member that lenient reading rejected (a known
// member of the wrong JSON type) is written back in place of a typed member
// still holding its empty or absent value.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/database_library/connection.hpp"
#include "kicad/database_library/table_mapping.hpp"
#include "kicad/database_library/versions.hpp"

namespace kicad {

    /// A `.kicad_dbl` document.
    struct DatabaseLibrary {
        /// `meta.version` as read (required: strict reading refuses a descriptor
        /// without one); the writer always emits the current version.
        std::int64_t version = database_library::versions::current;
        /// `meta.filename`: advisory only, kept as read and never updated.
        std::optional<std::string> filename;
        Json meta_extra = Json::object();        ///< Unknown members of `meta`.
        std::optional<std::string> name;         ///< Display name; default "".  Not the library-table nickname.
        std::optional<std::string> description;  ///< Default "".
        database_library::Source source;
        std::vector<database_library::TableMapping> libraries;
        database_library::Cache cache;
        /// Whether a row key alone identifies a symbol across every mapping, so
        /// that keys are not prefixed by the sub-library name.  Default false.
        std::optional<bool> globally_unique_keys;
        Json extra = Json::object();

        /// A new, empty descriptor at the current schema version.
        [[nodiscard]] static DatabaseLibrary make_new() { return DatabaseLibrary{}; }

        /// Whether the descriptor declares a schema newer than this library
        /// understands.  Its material is kept, but it is not rewritten as the
        /// current version unless that is allowed and provably lossless.
        [[nodiscard]] bool is_newer_version() const noexcept { return version > database_library::versions::current; }

        /// The first table mapping with this sub-library name, or nullptr.
        [[nodiscard]] const database_library::TableMapping* find_table(std::string_view name) const noexcept;

        friend bool operator==(const DatabaseLibrary&, const DatabaseLibrary&) = default;
    };

    /// The name, within the descriptor's library-table nickname, of the symbol
    /// for the row with `key` in `table`: the sub-library name, `/` and the
    /// sanitized key, or the sanitized key alone when keys are globally unique.
    [[nodiscard]] std::string database_symbol_name(const DatabaseLibrary& library, const database_library::TableMapping& table, std::string_view key);

    /// What must hold before a database is connected or symbols produced, beyond
    /// what reading and writing check: every table has a nonempty name, table,
    /// key, symbols and footprints column, no two tables share a nonempty name,
    /// and every field has a nonempty column and name.  These are mapping errors, distinct from descriptor
    /// parsing, and do not stop the descriptor being read or written.  (That the
    /// named columns exist, and that identifiers and pin maps in the database are
    /// valid, can only be checked against the database.)
    [[nodiscard]] std::vector<Error> database_mapping_problems(const DatabaseLibrary& library);

}  // namespace kicad
