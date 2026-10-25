// Internal: the file primitives every reader and writer uses.
#pragma once

#include <filesystem>
#include <string>

#include "kicad/common.hpp"

namespace kicad::detail {

/// The bytes of a regular file (ErrorCode::IoError naming it otherwise).
Result<std::string> read_file(const std::filesystem::path& path);

/// Replace `path` with `text` atomically, as every writer does.
Result<void> write_file_atomically(const std::filesystem::path& path, const std::string& text);

} // namespace kicad::detail
