/// @file
/// The mappings of database tables to sub-libraries in a database library
/// descriptor.  The conventions of DatabaseLibrary.hpp apply.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "QiCad/Common.hpp"
#include "QiCad/Json.hpp"

namespace qicad::databaseLibrary {

    /// A table's `properties`: each present member names the column that
    /// populates an intrinsic symbol property.  The values are column names,
    /// never literal property values.
    struct Properties {
        std::optional<std::string> description;            ///< The column holding a symbol's description.
        std::optional<std::string> footprintFilters;       ///< Additional footprint filters.
        std::optional<std::string> keywords;               ///< The column holding a symbol's keywords.
        std::optional<std::string> excludeFromSimulation;  ///< Column of boolean-like values.
        std::optional<std::string> excludeFromBom;         ///< Column of boolean-like values.
        std::optional<std::string> excludeFromBoard;       ///< Column of boolean-like values.
        Json extra = Json::object();                       ///< Members this library does not type, kept as read.

        friend bool operator==(const Properties&, const Properties&) = default;
    };

    /// One `fields[]` record: a database column shown as a KiCad symbol field.
    /// The version-0 `ki_description` and `ki_fp_filters` records remain ordinary
    /// field mappings after their columns are transferred to the properties.
    struct FieldMapping {
        std::string column;                    ///< Source column; written even when empty.
        std::string name;                      ///< Destination field name; written even when empty.
        std::optional<bool> visibleOnAdd;      ///< Default false.
        std::optional<bool> visibleInChooser;  ///< Default false.
        std::optional<bool> showName;          ///< Default false.
        /// Keep the cached symbol field's presentation instead of applying the
        /// three flags above.  Default false.
        std::optional<bool> inheritProperties;
        Json extra = Json::object();  ///< Members this library does not type, kept as read.

        friend bool operator==(const FieldMapping&, const FieldMapping&) = default;
    };

    /// One `libraries[]` record: a database table exposed as a sub-library.
    struct TableMapping {
        /// Sub-library name; strict writing refuses a `/`.  A nonempty name must be
        /// unique among the tables: strict reading refuses a repeated one.
        std::string name;
        std::string table;       ///< Database table.
        std::string key;         ///< Column of the row's unique key.
        std::string symbols;     ///< Column of symbol-library identifiers (see splitList).
        std::string footprints;  ///< Column of footprint identifiers (see splitList).
        /// Column of pin-to-pad mapping JSON text; absent or empty means none.
        std::optional<std::string> pins;
        Properties properties;             ///< The columns holding what a symbol has of its own.
        std::vector<FieldMapping> fields;  ///< Applied, and ordered, as listed.
        Json extra = Json::object();       ///< Members this library does not type, kept as read.

        /// Whether `field` is applied as a symbol field: every mapping is, except
        /// a `Footprint` mapping of the `footprints` column (which the table
        /// mapping already processes).
        [[nodiscard]] bool applies(const FieldMapping& field) const noexcept;

        friend bool operator==(const TableMapping&, const TableMapping&) = default;
    };

    /// The items of a database `symbols` or `footprints` column value, which are
    /// separated by semicolons, tabs, carriage returns or line feeds.  Empty items
    /// are dropped; nothing is trimmed.
    [[nodiscard]] std::vector<std::string> splitList(std::string_view value);

    /// A database key with each `<`, `>`, `"`, backslash, colon, tab, line feed
    /// and carriage return replaced by one underscore; everything else (spaces
    /// and `/` included) is unchanged.
    [[nodiscard]] std::string sanitizeKey(std::string_view key);

}  // namespace qicad::databaseLibrary
