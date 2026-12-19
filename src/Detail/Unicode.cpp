/// @file
/// Internal: canonical caseless comparison of names (Unicode canonical
/// decomposition, canonical ordering and full case folding).
#include "Detail/Unicode.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace qicad::detail {
    namespace {

        /// A character and where in the table its decomposition is.
        struct Mapping {
            char32_t codePoint;
            std::uint32_t offset;
            std::uint8_t length;
        };

        /// Characters of one combining class.
        struct CombiningRange {
            char32_t first;
            char32_t last;
            std::uint8_t ccc;
        };

#include "Detail/UnicodeTables.inc"

        constexpr char32_t hangulFirst = 0xAC00;
        constexpr char32_t hangulLFirst = 0x1100;
        constexpr char32_t hangulVFirst = 0x1161;
        constexpr char32_t hangulTFirst = 0x11A7;
        constexpr char32_t hangulVCount = 21;
        constexpr char32_t hangulTCount = 28;
        constexpr char32_t hangulCount = 19 * hangulVCount * hangulTCount;

        std::optional<std::u32string> decodeUtf8(std::string_view text) {
            std::u32string out;
            std::size_t i = 0;
            while (i < text.size()) {
                const auto lead = static_cast<unsigned char>(text[i]);
                std::size_t length = 1;
                char32_t cp = lead;
                char32_t minimum = 0;
                if (lead >= 0xF0 && lead < 0xF8) {
                    length = 4;
                    cp = lead & 0x07U;
                    minimum = 0x10000;
                } else if (lead >= 0xE0) {
                    length = lead < 0xF0 ? 3 : 0;
                    cp = lead & 0x0FU;
                    minimum = 0x800;
                } else if (lead >= 0xC0) {
                    length = 2;
                    cp = lead & 0x1FU;
                    minimum = 0x80;
                } else if (lead >= 0x80) {
                    length = 0;
                }
                if (length == 0 || text.size() - i < length) {
                    return std::nullopt;
                }
                for (std::size_t k = 1; k < length; ++k) {
                    const auto next = static_cast<unsigned char>(text[i + k]);
                    if ((next & 0xC0U) != 0x80U) {
                        return std::nullopt;
                    }
                    cp = (cp << 6) | (next & 0x3FU);
                }
                if (cp < minimum || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
                    return std::nullopt;
                }
                out.push_back(cp);
                i += length;
            }
            return out;
        }

        std::span<const char32_t> lookup(std::span<const Mapping> table, char32_t cp) {
            const auto it = std::ranges::lower_bound(table, cp, {}, &Mapping::codePoint);
            if (it == table.end() || it->codePoint != cp) {
                return {};
            }
            return std::span<const char32_t>(mappingPool).subspan(it->offset, it->length);
        }

        std::uint8_t combiningClass(char32_t cp) {
            const auto it = std::ranges::upper_bound(combiningClasses, cp, {}, &CombiningRange::first);
            if (it == std::begin(combiningClasses)) {
                return 0;
            }
            const auto& range = *std::prev(it);
            return cp <= range.last ? range.ccc : 0;
        }

        /// Full canonical decomposition followed by canonical ordering.
        std::u32string decompose(const std::u32string& text) {
            std::u32string out;
            for (const char32_t cp : text) {
                if (cp >= hangulFirst && cp < hangulFirst + hangulCount) {
                    const char32_t index = cp - hangulFirst;
                    out.push_back(hangulLFirst + index / (hangulVCount * hangulTCount));
                    out.push_back(hangulVFirst + (index % (hangulVCount * hangulTCount)) / hangulTCount);
                    if (const char32_t t = index % hangulTCount; t != 0) {
                        out.push_back(hangulTFirst + t);
                    }
                } else if (const auto mapped = lookup(decompositions, cp); !mapped.empty()) {
                    out.append(mapped.begin(), mapped.end());
                } else {
                    out.push_back(cp);
                }
            }
            // Each run of non-starters is ordered by combining class, stably.
            for (auto it = out.begin(); it != out.end();) {
                if (combiningClass(*it) == 0) {
                    ++it;
                    continue;
                }
                const auto runEnd = std::find_if(it, out.end(), [](char32_t cp) { return combiningClass(cp) == 0; });
                std::stable_sort(it, runEnd, [](char32_t a, char32_t b) { return combiningClass(a) < combiningClass(b); });
                it = runEnd;
            }
            return out;
        }

        std::u32string caseFold(const std::u32string& text) {
            std::u32string out;
            for (const char32_t cp : text) {
                if (const auto mapped = lookup(caseFolds, cp); !mapped.empty()) {
                    out.append(mapped.begin(), mapped.end());
                } else {
                    out.push_back(cp);
                }
            }
            return out;
        }

    }  // namespace

    std::optional<std::u32string> canonicalCaselessKey(std::string_view text) {
        auto decoded = decodeUtf8(text);
        if (!decoded) {
            return std::nullopt;
        }
        return decompose(caseFold(decompose(*decoded)));
    }

    void appendUtf8(std::string& out, char32_t code) {
        if (code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) {
            code = 0xFFFD;
        }
        if (code < 0x80) {
            out += static_cast<char>(code);
        } else if (code < 0x800) {
            out += static_cast<char>(0xC0 | (code >> 6));
            out += static_cast<char>(0x80 | (code & 0x3F));
        } else if (code < 0x10000) {
            out += static_cast<char>(0xE0 | (code >> 12));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (code >> 18));
            out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        }
    }

    std::string validUtf8(std::string_view text) {
        std::string out;
        out.reserve(text.size());
        std::size_t i = 0;
        while (i < text.size()) {
            const auto lead = static_cast<unsigned char>(text[i]);
            if (lead < 0x80) {
                out += static_cast<char>(lead);
                ++i;
                continue;
            }
            // The sequence `lead` starts, if it is a whole, shortest one of a
            // code point that is no surrogate and at most U+10FFFF.
            std::size_t length = 0;
            char32_t code = 0;
            char32_t least = 0;
            if ((lead & 0xE0U) == 0xC0U) {
                length = 2;
                code = lead & 0x1FU;
                least = 0x80;
            } else if ((lead & 0xF0U) == 0xE0U) {
                length = 3;
                code = lead & 0x0FU;
                least = 0x800;
            } else if ((lead & 0xF8U) == 0xF0U) {
                length = 4;
                code = lead & 0x07U;
                least = 0x10000;
            }
            bool whole = length > 0 && i + length <= text.size();
            for (std::size_t k = 1; whole && k < length; ++k) {
                const auto next = static_cast<unsigned char>(text[i + k]);
                whole = (next & 0xC0U) == 0x80U;
                code = (code << 6) | (next & 0x3FU);
            }
            if (whole && code >= least && code <= 0x10FFFF && !(code >= 0xD800 && code <= 0xDFFF)) {
                out.append(text.substr(i, length));
                i += length;
            } else {
                appendUtf8(out, lead);
                ++i;
            }
        }
        return out;
    }

}  // namespace qicad::detail
