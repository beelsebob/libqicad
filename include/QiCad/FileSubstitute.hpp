/// @file
/// What is read in place of a file: see ProjectContextOptions::substitutes.
#pragma once

#include <concepts>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>

namespace qicad {

    /// The contents a file is to be taken to have: those of another file, or
    /// some held in memory.  A path converts to one.
    struct FileSubstitute {
        /// The file that holds them, read when they are wanted.  With
        /// `contents`, only what messages and ProjectContext::File call them:
        /// nothing need be there.
        std::filesystem::path path{};
        /// The contents themselves, if they are in no file of their own.
        std::shared_ptr<const std::string> contents{};

        FileSubstitute() = default;
        /// The contents of the file at `file`.
        template <std::convertible_to<std::filesystem::path> Path>
        FileSubstitute(Path&& file) : path(std::forward<Path>(file)) {}  // NOLINT(google-explicit-constructor,bugprone-forwarding-reference-overload)
        /// The contents `held`, under the name `name`.
        FileSubstitute(std::filesystem::path name, std::shared_ptr<const std::string> held) : path(std::move(name)), contents(std::move(held)) {}
    };

}  // namespace qicad
