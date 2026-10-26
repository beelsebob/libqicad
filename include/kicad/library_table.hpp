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
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kicad/common.hpp"

namespace kicad {

    /// The version written by this library.  The version is metadata: reading
    /// does not depend on it.
    namespace lib_table_versions {
        inline constexpr std::int64_t current = 7;
    }  // namespace lib_table_versions

    enum class LibraryTableKind {
        Footprint,  ///< `fp-lib-table`, root record `fp_lib_table`
        Symbol,     ///< `sym-lib-table`, root record `sym_lib_table`
    };

    /// The root record: "fp_lib_table" or "sym_lib_table".
    [[nodiscard]] std::string_view root_record(LibraryTableKind kind) noexcept;
    /// The conventional file name: "fp-lib-table" or "sym-lib-table".
    [[nodiscard]] std::string_view library_table_file_name(LibraryTableKind kind) noexcept;
    /// The kind whose conventional file name `path` has, if any.
    [[nodiscard]] std::optional<LibraryTableKind> library_table_kind_of(const std::filesystem::path& path);

    /// The backends this library distinguishes.
    enum class LibraryBackend {
        KiCad,  ///< the native local backend (a .pretty directory; a .kicad_sym file or .kicad_symdir directory)
        Table,  ///< not a backend: the row includes another library table
        Other,  ///< any other backend (Legacy, HTTP, Database, ...), kept but not implemented here
    };

    /// The backend a row's type selects: exact matching for symbol tables,
    /// ASCII case-insensitive matching for footprint tables.
    [[nodiscard]] LibraryBackend library_backend(LibraryTableKind kind, std::string_view type) noexcept;

    /// The spelling a writer emits for `type`: in a footprint table `KiCad` and
    /// `Table` in any case become those canonical spellings; every other type is
    /// returned unchanged.
    [[nodiscard]] std::string canonical_library_type(LibraryTableKind kind, std::string_view type);

    /// Whether `nickname` is canonical: nonempty and without a colon, which
    /// separates the nickname from the item name in a library reference.
    [[nodiscard]] bool is_canonical_library_nickname(std::string_view nickname) noexcept;

    /// One `(lib ...)` row.  The required properties are optional here so that a
    /// row missing one can be read leniently and written back as it was.
    struct LibraryTableRow {
        std::optional<std::string> name;  ///< the nickname: exact, case-sensitive
        std::optional<std::string> type;  ///< the backend type, as spelled in the file
        std::optional<std::string> uri;   ///< backend-specific location, variables unexpanded
        /// The backend option string, as written (see parse_library_options).
        /// Absent and empty are equivalent; the writer always writes it.
        std::string options;
        /// Display-only description; absent and empty are equivalent.
        std::string description;
        /// Hidden from ordinary library-selection UI (still usable).
        bool hidden = false;
        /// Never validated, opened or enumerated.
        bool disabled = false;

        friend bool operator==(const LibraryTableRow&, const LibraryTableRow&) = default;
    };

    /// A library table document.
    struct LibraryTable {
        LibraryTableKind kind = LibraryTableKind::Footprint;
        /// The declared version, or nothing when it is missing or not an integer
        /// (accepted for compatibility).  The writer always declares
        /// lib_table_versions::current.
        std::optional<std::int64_t> version;
        /// Rows in file order, which the writer keeps.
        std::vector<LibraryTableRow> rows;

        /// An empty table of `kind` at the current version.
        [[nodiscard]] static LibraryTable make_new(LibraryTableKind kind);

        /// The row with exactly this nickname, or nullptr.  When a (non-canonical)
        /// table defines it more than once, the last definition is the one used.
        [[nodiscard]] const LibraryTableRow* find(std::string_view nickname) const;
        [[nodiscard]] LibraryTableRow* find(std::string_view nickname);

        friend bool operator==(const LibraryTable&, const LibraryTable&) = default;
    };

    // --- options strings -----------------------------------------------------------

    /// Decode an options string into a map.  Segments are separated by `|`
    /// (`\|` is a literal `|`; any other backslash is literal).  For each
    /// segment, leading ASCII whitespace is ignored and the text is split at the
    /// first `=` into name and value; a segment without `=` is an option with an
    /// empty value; a segment that is empty after the leading whitespace is
    /// skipped.  A later option with the same name replaces an earlier one.
    [[nodiscard]] std::map<std::string, std::string> parse_library_options(std::string_view text);

    /// The canonical options string: names in byte order, entries separated by
    /// `|`, `=` omitted for an empty value, and `|` in a name or value written
    /// as `\|`.  Fails (ErrorCode::InvalidValue) for a map that cannot be
    /// written so as to read back identically: an empty name, or one that
    /// starts with ASCII whitespace or contains `=`, or an entry other than the
    /// last whose name or value ends in a backslash.
    [[nodiscard]] Result<std::string> format_library_options(const std::map<std::string, std::string>& options);

    // --- variables --------------------------------------------------------------------

    /// A URI with its variables expanded.
    struct ExpandedLibraryUri {
        std::string text;
        /// Names of the variables that could not be resolved; they are left in
        /// `text` as written.  A row with any is unusable.
        std::vector<std::string> unresolved;

        friend bool operator==(const ExpandedLibraryUri&, const ExpandedLibraryUri&) = default;
    };

    /// Expand every `${NAME}` and `$(NAME)` in `uri` once (the substituted text
    /// is not expanded again), from `variables` and then, when
    /// `use_environment` is set, from the process environment.  Names are
    /// case-sensitive.  An unterminated reference is literal text.
    [[nodiscard]] ExpandedLibraryUri expand_library_uri(std::string_view uri, const std::map<std::string, std::string>& variables,
                                                        bool use_environment = false);

    // --- resolution of global and project tables ------------------------------------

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
