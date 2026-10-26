// Variable expansion in library-table URIs.
#pragma once

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace kicad::library_table {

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
    /// `use_environment` is set, from the process environment.  Names are
    /// case-sensitive.  An unterminated reference is literal text.
    [[nodiscard]] ExpandedUri expand_uri(std::string_view uri, const std::map<std::string, std::string>& variables, bool use_environment = false);

}  // namespace kicad::library_table
