// Library-table backend option strings.
#pragma once

#include <map>
#include <string>
#include <string_view>

#include "kicad/common.hpp"

namespace kicad::library_table {

    /// Decode an options string into a map.  Segments are separated by `|`
    /// (`\|` is a literal `|`; any other backslash is literal).  For each
    /// segment, leading ASCII whitespace is ignored and the text is split at the
    /// first `=` into name and value; a segment without `=` is an option with an
    /// empty value; a segment that is empty after the leading whitespace is
    /// skipped.  A later option with the same name replaces an earlier one.
    [[nodiscard]] std::map<std::string, std::string> parse_options(std::string_view text);

    /// The canonical options string: names in byte order, entries separated by
    /// `|`, `=` omitted for an empty value, and `|` in a name or value written
    /// as `\|`.  Fails (ErrorCode::InvalidValue) for a map that cannot be
    /// written so as to read back identically: an empty name, or one that
    /// starts with ASCII whitespace or contains `=`, or an entry other than the
    /// last whose name or value ends in a backslash.
    [[nodiscard]] Result<std::string> format_options(const std::map<std::string, std::string>& options);

}  // namespace kicad::library_table
