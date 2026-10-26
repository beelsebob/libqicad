// Internal: paths as they appear in names and messages.
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

#include "kicad/common.hpp"

namespace kicad::detail {

    /// A path as messages show it: `'PATH'`.
    inline std::string quoted(const std::filesystem::path& path) {
        return "'" + path.string() + "'";
    }

    /// A name as messages show it: `"NAME"`.
    inline std::string quoted_name(std::string_view name) {
        return "\"" + std::string(name) + "\"";
    }

    /// A path as UTF-8 text.  Item names are UTF-8; on POSIX hosts these are the
    /// file-name bytes.
    inline std::string to_utf8(const std::filesystem::path& path) {
        const auto text = path.u8string();
        return {text.begin(), text.end()};
    }

    /// As to_utf8, with `/` separators on every host.
    inline std::string to_generic_utf8(const std::filesystem::path& path) {
        const auto text = path.generic_u8string();
        return {text.begin(), text.end()};
    }

    inline std::filesystem::path from_utf8(std::string_view text) {
        return std::filesystem::path(std::u8string(text.begin(), text.end()));
    }

    /// ErrorCode::IoError naming `directory` unless it is a directory (or a link
    /// to one).
    inline std::optional<Error> check_directory(const std::filesystem::path& directory) {
        std::error_code ec;
        if (!std::filesystem::is_directory(directory, ec)) {
            return Error{ErrorCode::IoError, quoted(directory) + ": not a readable directory" + (ec ? " (" + ec.message() + ")" : std::string())};
        }
        return std::nullopt;
    }

}  // namespace kicad::detail
