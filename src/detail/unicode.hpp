// Internal: canonical caseless comparison of names, for portability
// warnings only.  Names are always identified byte for byte.
#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace kicad::detail {

    /// NFD(casefold(NFD(text))): two names with the same key differ only in
    /// case or Unicode normalization, and may denote one file on some host
    /// filesystems.  Nothing when `text` is not valid UTF-8.
    std::optional<std::u32string> canonical_caseless_key(std::string_view text);

}  // namespace kicad::detail
