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

#include "Detail/Files.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/Schematic/Items.hpp"
#include "KiCad/SymbolLibrary.hpp"

namespace kicad::detail {

    /// As SymbolLibrary::read.
    Result<ReadResult<SymbolLibrary>> readSymbolLibraryMember(const std::filesystem::path& path, const ReadOptions& options);

    /// The refusal SymbolLibrary::write gives for overwriting `path`, if any: an
    /// existing library declaring a newer format version, unless downgrading is
    /// allowed.
    std::optional<Error> checkSymbolLibraryOverwrite(const std::filesystem::path& path, bool allowDowngrade);

    /// The text to write to `path` for a member serialized as `canonical`: laid
    /// out like the member file already there (see Detail/Layout.hpp).
    std::string symbolLibraryMemberText(const std::filesystem::path& path, std::string canonical, const WriteOptions& options);

    /// As SymbolLibrary::validate.
    std::vector<Error> validateSymbolLibraryMember(const SymbolLibrary& library);

}  // namespace kicad::detail
