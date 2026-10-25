// Internal: the file primitives every reader and writer uses.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "kicad/common.hpp"

namespace kicad::detail {

/// The bytes of a regular file (ErrorCode::IoError naming it otherwise).
Result<std::string> read_file(const std::filesystem::path& path);

/// Replace `path` with `text` atomically, as every writer does.
Result<void> write_file_atomically(const std::filesystem::path& path, const std::string& text);

/// Why the existing S-expression document at `path` (root list `head`, a
/// `what` such as "board") must not be overwritten: it declares a format
/// version newer than `supported`.  Nothing when it may be, when the
/// downgrade is allowed, or when the file is missing or unreadable.
std::optional<Error> existing_sexpr_version_problem(const std::filesystem::path& path, std::string_view head,
                                                    std::int64_t supported, std::string_view what,
                                                    bool allow_downgrade);

} // namespace kicad::detail
