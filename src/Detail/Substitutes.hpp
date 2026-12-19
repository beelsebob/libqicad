/// @file
/// Internal: reading a project's files from their substitutes (see
/// ProjectContextOptions::substitutes).
#pragma once

#include <filesystem>
#include <type_traits>
#include <utility>
#include <vector>

#include "Detail/Files.hpp"
#include "Detail/Paths.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Environment.hpp"

namespace qicad {
    class Project;
}

namespace qicad::detail {

    /// Document::read(source, options), but with the bytes of `source`'s
    /// substitute if it has one.  The document then counts as modified, as
    /// `source` does not hold its contents, and errors name both files.
    template <class Document>
    Result<ReadResult<Document>> readSubstituted(const std::filesystem::path& source, const std::vector<Substitute>& substitutes, const ReadOptions& options) {
        const Substitute* substitute = Substitute::find(substitutes, source);
        if (!substitute) {
            return Document::read(source, options);
        }
        const auto text = substitute->contents ? Result<std::string>(*substitute->contents) : readFile(substitute->file);
        if (!text) {
            return std::unexpected(Error{text.error().code, quoted(source) + ", read from its substitute: " + text.error().message});
        }
        auto result = Document::parse(*text, options);
        if (!result) {
            return std::unexpected(
                Error{result.error().code, quoted(source) + ", read from its substitute " + quoted(substitute->file) + ": " + result.error().message});
        }
        if constexpr (std::is_same_v<Document, Project>) {
            result->value.setPath(source);
        }
        return result;
    }

}  // namespace qicad::detail
