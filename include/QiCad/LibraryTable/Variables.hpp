/// @file
/// Variable expansion in library-table URIs.
#pragma once

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace qicad::libraryTable {

    /// A URI with its variables expanded.
    struct ExpandedUri {
        std::string text;  ///< The text, expanded as far as it could be.
        /// Names of the variables that could not be resolved; they are left in
        /// `text` as written.  A row with any is unusable.
        std::vector<std::string> unresolved;

        friend bool operator==(const ExpandedUri&, const ExpandedUri&) = default;
    };

    /// The name a variable that has no value falls back on, if any (as
    /// libraryPaths::historicalAlias() gives KiCad's historical path names).
    using FallbackName = std::function<std::optional<std::string>(std::string_view name)>;

    /// Expand every `${NAME}` and `$(NAME)` in `uri` once (the substituted text
    /// is not expanded again), from `variables` and then, when
    /// `useEnvironment` is set, from the process environment; a name found in
    /// neither is looked up so under the name `fallback` gives it, if any.
    /// Names are case-sensitive.  An unterminated reference is literal text.
    [[nodiscard]] ExpandedUri expandUri(std::string_view uri, const std::map<std::string, std::string>& variables, bool useEnvironment = false,
                                        const FallbackName& fallback = {});

}  // namespace qicad::libraryTable
