// Library-table kinds, backend types and nicknames.  The conventions of
// library_table.hpp apply.
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace kicad::library_table {

    enum class Kind {
        Footprint,  ///< `fp-lib-table`, root record `fp_lib_table`
        Symbol,     ///< `sym-lib-table`, root record `sym_lib_table`
    };

    /// The root record: "fp_lib_table" or "sym_lib_table".
    [[nodiscard]] std::string_view root_record(Kind kind) noexcept;
    /// The conventional file name: "fp-lib-table" or "sym-lib-table".
    [[nodiscard]] std::string_view file_name(Kind kind) noexcept;
    /// The kind whose conventional file name `path` has, if any.
    [[nodiscard]] std::optional<Kind> kind_of(const std::filesystem::path& path);

    /// The backends this library distinguishes.
    enum class Backend {
        KiCad,  ///< the native local backend (a .pretty directory; a .kicad_sym file or .kicad_symdir directory)
        Table,  ///< not a backend: the row includes another library table
        Other,  ///< any other backend (Legacy, HTTP, Database, ...), kept but not implemented here
    };

    /// The backend a row's type selects: exact matching for symbol tables,
    /// ASCII case-insensitive matching for footprint tables.
    [[nodiscard]] Backend backend(Kind kind, std::string_view type) noexcept;

    /// The spelling a writer emits for `type`: in a footprint table `KiCad` and
    /// `Table` in any case become those canonical spellings; every other type is
    /// returned unchanged.
    [[nodiscard]] std::string canonical_type(Kind kind, std::string_view type);

    /// Whether `nickname` is canonical: nonempty and without a colon, which
    /// separates the nickname from the item name in a library reference.
    [[nodiscard]] bool is_canonical_nickname(std::string_view nickname) noexcept;

}  // namespace kicad::library_table
