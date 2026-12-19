/// @file
/// Internal: the file primitives every reader and writer uses.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "QiCad/Common.hpp"

namespace qicad::detail {

    /// The bytes of a regular file (ErrorCode::IoError naming it otherwise).
    Result<std::string> readFile(const std::filesystem::path& path);

    /// Replace `path` with `text` atomically, as every writer does.
    Result<void> writeFileAtomically(const std::filesystem::path& path, const std::string& text);

    /// The version an existing file declares, or nothing when it declares none
    /// or cannot be read.
    using VersionProbe = std::function<std::optional<std::int64_t>(const std::filesystem::path&)>;

    /// The overwrite policy every writer applies: an existing file at `path`
    /// that declares a version newer than `supported` is not replaced unless the
    /// downgrade is allowed.  A missing file, or one that cannot be read or
    /// declares no version, is not protected: it cannot be preserved anyway.
    /// `what` names the document ("board") and `kind` its version ("format",
    /// "schema") in the message.
    std::optional<Error> existingVersionProblem(const std::filesystem::path& path, std::string_view what, std::string_view kind, std::int64_t supported,
                                                bool allowDowngrade, const VersionProbe& probe);

    /// `meta.version` of a JSON document (comments allowed).  A version too
    /// large for std::int64_t reads as its maximum.
    std::optional<std::int64_t> jsonMetadataVersion(const std::filesystem::path& path);

    /// `(version N)` directly inside the root list `head` of an S-expression
    /// document.
    std::optional<std::int64_t> sexprRootVersion(const std::filesystem::path& path, std::string_view head);

    /// existingVersionProblem for an S-expression document with root list
    /// `head` and a format version (sexprRootVersion).
    std::optional<Error> existingSexprVersionProblem(const std::filesystem::path& path, std::string_view head, std::int64_t supported, std::string_view what,
                                                     bool allowDowngrade);

}  // namespace qicad::detail
