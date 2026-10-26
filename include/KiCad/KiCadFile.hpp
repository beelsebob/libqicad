// The part every S-expression document file has in common.
#pragma once

#include <utility>
#include <vector>

#include "KiCad/Unrecognized.hpp"

namespace kicad {

    /// Base of the documents read from one S-expression file (Board, Schematic,
    /// Footprint, SymbolLibrary, CustomRules): the whole-line `#` comments
    /// before and after the document's content (its root list, or for custom
    /// rules the version and rules), which are written back where they were.
    class KiCadFile {
    public:
        /// Comments before the content.
        [[nodiscard]] const std::vector<Comment>& leadingComments() const noexcept { return _leadingComments; }

        [[nodiscard]] std::vector<Comment>& leadingComments() noexcept { return _leadingComments; }

        void setLeadingComments(std::vector<Comment> value) { _leadingComments = std::move(value); }

        /// Comments after the content.
        [[nodiscard]] const std::vector<Comment>& trailingComments() const noexcept { return _trailingComments; }

        [[nodiscard]] std::vector<Comment>& trailingComments() noexcept { return _trailingComments; }

        void setTrailingComments(std::vector<Comment> value) { _trailingComments = std::move(value); }

        friend bool operator==(const KiCadFile&, const KiCadFile&) = default;

    protected:
        KiCadFile() = default;
        KiCadFile(const KiCadFile&) = default;
        KiCadFile(KiCadFile&&) = default;
        KiCadFile& operator=(const KiCadFile&) = default;
        KiCadFile& operator=(KiCadFile&&) = default;
        ~KiCadFile() = default;

    private:
        std::vector<Comment> _leadingComments;
        std::vector<Comment> _trailingComments;
    };

}  // namespace kicad
