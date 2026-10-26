// Variable expansion in library-table URIs.
#pragma once

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace kicad::libraryTable {

    /// A URI with its variables expanded.
    struct ExpandedUri {
        std::string text;
        /// Names of the variables that could not be resolved; they are left in
        /// `text` as written.  A row with any is unusable.
        std::vector<std::string> unresolved;

        friend bool operator==(const ExpandedUri&, const ExpandedUri&) = default;
    };

    /// Expand every `${NAME}` and `$(NAME)` in `uri` once (the substituted text
    /// is not expanded again), from `variables` and then, when
    /// `useEnvironment` is set, from the process environment.  Names are
    /// case-sensitive.  An unterminated reference is literal text.
    [[nodiscard]] ExpandedUri expandUri(std::string_view uri, const std::map<std::string, std::string>& variables, bool useEnvironment = false);

}  // namespace kicad::libraryTable
