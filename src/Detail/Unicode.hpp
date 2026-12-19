/// @file
/// Internal: canonical caseless comparison of names, for portability
/// warnings only.  Names are always identified byte for byte.
#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace qicad::detail {

    /// NFD(casefold(NFD(text))): two names with the same key differ only in
    /// case or Unicode normalization, and may denote one file on some host
    /// filesystems.  Nothing when `text` is not valid UTF-8.
    std::optional<std::u32string> canonicalCaselessKey(std::string_view text);

    /// `code` appended to `out` as UTF-8; a surrogate, or a code past
    /// U+10FFFF, as U+FFFD.
    void appendUtf8(std::string& out, char32_t code);

    /// `text` made valid UTF-8: each well-formed UTF-8 sequence kept, and
    /// each byte not in one taken as ISO 8859-1, the character of its value
    /// (so text in some other 8-bit encoding comes out changed, but whole).
    [[nodiscard]] std::string validUtf8(std::string_view text);

}  // namespace qicad::detail
