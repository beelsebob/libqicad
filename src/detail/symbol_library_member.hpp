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

#include "detail/files.hpp"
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

/// The text to write to `path` for a member serialized as `canonical`: laid
/// out like the member file already there (see detail/layout.hpp).
std::string symbol_library_member_text(const std::filesystem::path& path, std::string canonical,
                                      const WriteOptions& options);

/// As validate_symbol_library.
std::vector<Error> validate_symbol_library_member(const SymbolLibrary& library);

} // namespace kicad::detail
