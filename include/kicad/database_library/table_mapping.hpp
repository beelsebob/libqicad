// The mappings of database tables to sub-libraries in a database library
// descriptor.  The conventions of database_library.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kicad/common.hpp"

namespace kicad {

    /// A table's `properties`: each present member names the column that
    /// populates an intrinsic symbol property.  The values are column names,
    /// never literal property values.
    struct DatabaseProperties {
        std::optional<std::string> description;
        std::optional<std::string> footprint_filters;  ///< Additional footprint filters.
        std::optional<std::string> keywords;
        std::optional<std::string> exclude_from_sim;    ///< Column of boolean-like values.
        std::optional<std::string> exclude_from_bom;    ///< Column of boolean-like values.
        std::optional<std::string> exclude_from_board;  ///< Column of boolean-like values.
        Json extra = Json::object();

        friend bool operator==(const DatabaseProperties&, const DatabaseProperties&) = default;
    };

    /// One `fields[]` record: a database column shown as a KiCad symbol field.
    /// The version-0 `ki_description` and `ki_fp_filters` records remain ordinary
    /// field mappings after their columns are transferred to the properties.
    struct DatabaseFieldMapping {
        std::string column;                      ///< Source column; written even when empty.
        std::string name;                        ///< Destination field name; written even when empty.
        std::optional<bool> visible_on_add;      ///< Default false.
        std::optional<bool> visible_in_chooser;  ///< Default false.
        std::optional<bool> show_name;           ///< Default false.
        /// Keep the cached symbol field's presentation instead of applying the
        /// three flags above.  Default false.
        std::optional<bool> inherit_properties;
        Json extra = Json::object();

        friend bool operator==(const DatabaseFieldMapping&, const DatabaseFieldMapping&) = default;
    };

    /// One `libraries[]` record: a database table exposed as a sub-library.
    struct DatabaseTableMapping {
        /// Sub-library name; strict writing refuses a `/`.  A nonempty name must be
        /// unique among the tables: strict reading refuses a repeated one.
        std::string name;
        std::string table;       ///< Database table.
        std::string key;         ///< Column of the row's unique key.
        std::string symbols;     ///< Column of symbol-library identifiers (see split_database_list).
        std::string footprints;  ///< Column of footprint identifiers (see split_database_list).
        /// Column of pin-to-pad mapping JSON text; absent or empty means none.
        std::optional<std::string> pins;
        DatabaseProperties properties;
        std::vector<DatabaseFieldMapping> fields;  ///< Applied, and ordered, as listed.
        Json extra = Json::object();

        /// Whether `field` is applied as a symbol field: every mapping is, except
        /// a `Footprint` mapping of the `footprints` column (which the table
        /// mapping already processes).
        [[nodiscard]] bool applies(const DatabaseFieldMapping& field) const noexcept;

        friend bool operator==(const DatabaseTableMapping&, const DatabaseTableMapping&) = default;
    };

    /// The items of a database `symbols` or `footprints` column value, which are
    /// separated by semicolons, tabs, carriage returns or line feeds.  Empty items
    /// are dropped; nothing is trimmed.
    [[nodiscard]] std::vector<std::string> split_database_list(std::string_view value);

    /// A database key with each `<`, `>`, `"`, backslash, colon, tab, line feed
    /// and carriage return replaced by one underscore; everything else (spaces
    /// and `/` included) is unchanged.
    [[nodiscard]] std::string sanitize_database_key(std::string_view key);

}  // namespace kicad
