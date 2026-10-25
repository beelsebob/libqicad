// Internal: the .kicad_sym entry points for a member of a symbol-library
// directory (`.kicad_symdir`).  A member is a complete symbol-library file,
// read and written with the standalone rules except one: a derived symbol's
// parent need not be defined in the member, since it may be in another one.
// The directory code resolves parents across the whole library instead.
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "kicad/common.hpp"
#include "kicad/symbol_library.hpp"

namespace kicad::detail {

/// As read_symbol_library.
Result<ReadResult<SymbolLibrary>> read_symbol_library_member(const std::filesystem::path& path,
                                                             const ReadOptions& options);

/// The refusal write_symbol_library gives for overwriting `path`, if any: an
/// existing library declaring a newer format version, unless downgrading is
/// allowed.
std::optional<Error> check_symbol_library_overwrite(const std::filesystem::path& path, bool allow_downgrade);

/// Replace `path` with `text` atomically, as every writer does.
Result<void> write_file_atomically(const std::filesystem::path& path, const std::string& text);

/// As validate_symbol_library.
std::vector<Error> validate_symbol_library_member(const SymbolLibrary& library);

} // namespace kicad::detail
