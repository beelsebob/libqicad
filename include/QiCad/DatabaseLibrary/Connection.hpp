/// @file
/// The database connection and cache policy of a database library descriptor.
/// The conventions of DatabaseLibrary.hpp apply.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

#include "QiCad/Common.hpp"
#include "QiCad/Json.hpp"

namespace qicad::databaseLibrary {

    /// How a source reaches its database.
    enum class SourceType {
        Odbc,    ///< `odbc`: an ODBC data source, or a connection string.
        Sqlite,  ///< `sqlite`: the SQLite file at `path`.
        Access,  ///< `access`: the Access file at `path`, where the system has a provider for it (Windows).
    };

    /// `source`: the database connection.  An ODBC one uses `connection_string`
    /// when that is nonempty, otherwise the DSN data (`dsn`, `username`,
    /// `password`); both may be stored, and neither is ever derived from the
    /// other.  The others use the file at `path`, and no login.
    struct Source {
        std::optional<std::string> type;      ///< Default "odbc"; any string is kept, but see knownType().
        std::optional<std::string> path;      ///< The database file of a `sqlite` or `access` source, which may name `${CWD}`; default "".
        std::optional<std::string> dsn;       ///< ODBC data-source name; default "".
        std::optional<std::string> username;  ///< Default "".
        /// Sensitive.  Kept as read and written back unless
        /// WriteOptions::omitDatabasePassword.  This library never consults a
        /// credential store; a caller that obtains a password from one must not
        /// store it here unless the user asked for it to be saved in the file.
        std::optional<std::string> password;
        std::optional<std::string> connectionString;  ///< Driver-specific; default "".
        std::optional<std::int64_t> timeoutSeconds;   ///< Default 2.
        Json extra = Json::object();                  ///< Members this library does not type, kept as read.

        /// Its `type`, or `odbc` when it gives none.
        [[nodiscard]] std::string typeOrDefault() const { return type.value_or("odbc"); }

        /// The mechanism its type names; none for a type this library does not
        /// know, whose source is kept but is not to be connected to.
        [[nodiscard]] std::optional<SourceType> knownType() const noexcept;

        /// Whether it is a file, reached by `path` rather than a login.
        [[nodiscard]] bool isFile() const noexcept {
            const auto known = knownType();
            return known == SourceType::Sqlite || known == SourceType::Access;
        }

        /// Its `timeout_seconds`, or 2 when it gives none.
        [[nodiscard]] std::int64_t timeoutOrDefault() const noexcept { return timeoutSeconds.value_or(2); }

        /// Whether the connection string (rather than the DSN data or a file) is used.
        [[nodiscard]] bool usesConnectionString() const noexcept { return knownType() == SourceType::Odbc && connectionString && !connectionString->empty(); }

        /// The connection string with every exact `${CWD}` replaced by the
        /// lexically normalized directory containing the descriptor, with no
        /// trailing separator.  `descriptorPath` must be absolute (the caller
        /// resolves a relative one); otherwise ErrorCode::InvalidArgument.
        [[nodiscard]] Result<std::string> resolvedConnectionString(const std::filesystem::path& descriptorPath) const;

        /// The database file: `path` with `${CWD}` replaced as
        /// resolvedConnectionString() does.  ErrorCode::InvalidArgument for a
        /// source that is not a file or gives no path, or a relative `descriptorPath`.
        [[nodiscard]] Result<std::filesystem::path> resolvedPath(const std::filesystem::path& descriptorPath) const;

        friend bool operator==(const Source&, const Source&) = default;
    };

    /// `cache`: the in-memory table-cache policy (performance only).  Zero is an
    /// ordinary value; strict writing refuses negative values.
    struct Cache {
        std::optional<std::int64_t> maxSize;  ///< Cached table result sets; default 256.
        std::optional<std::int64_t> maxAge;   ///< Seconds; default 60.
        Json extra = Json::object();          ///< Members this library does not type, kept as read.

        /// Its `max_size`, or 256 when it gives none.
        [[nodiscard]] std::int64_t maxSizeOrDefault() const noexcept { return maxSize.value_or(256); }

        /// Its `max_age`, or 60 when it gives none.
        [[nodiscard]] std::int64_t maxAgeOrDefault() const noexcept { return maxAge.value_or(60); }

        friend bool operator==(const Cache&, const Cache&) = default;
    };

}  // namespace qicad::databaseLibrary
