// Internal: the file primitives every reader and writer uses.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "kicad/common.hpp"

namespace kicad::detail {

    /// The bytes of a regular file (ErrorCode::IoError naming it otherwise).
    Result<std::string> read_file(const std::filesystem::path& path);

    /// Replace `path` with `text` atomically, as every writer does.
    Result<void> write_file_atomically(const std::filesystem::path& path, const std::string& text);

    /// The version an existing file declares, or nothing when it declares none
    /// or cannot be read.
    using VersionProbe = std::function<std::optional<std::int64_t>(const std::filesystem::path&)>;

    /// The overwrite policy every writer applies: an existing file at `path`
    /// that declares a version newer than `supported` is not replaced unless the
    /// downgrade is allowed.  A missing file, or one that cannot be read or
    /// declares no version, is not protected: it cannot be preserved anyway.
    /// `what` names the document ("board") and `kind` its version ("format",
    /// "schema") in the message.
    std::optional<Error> existing_version_problem(const std::filesystem::path& path, std::string_view what, std::string_view kind, std::int64_t supported,
                                                  bool allow_downgrade, const VersionProbe& probe);

    /// `meta.version` of a JSON document (comments allowed).  A version too
    /// large for std::int64_t reads as its maximum.
    std::optional<std::int64_t> json_meta_version(const std::filesystem::path& path);

    /// `(version N)` directly inside the root list `head` of an S-expression
    /// document.
    std::optional<std::int64_t> sexpr_root_version(const std::filesystem::path& path, std::string_view head);

    /// existing_version_problem for an S-expression document with root list
    /// `head` and a format version (sexpr_root_version).
    std::optional<Error> existing_sexpr_version_problem(const std::filesystem::path& path, std::string_view head, std::int64_t supported, std::string_view what,
                                                        bool allow_downgrade);

}  // namespace kicad::detail
