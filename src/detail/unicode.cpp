// Internal: canonical caseless comparison of names (Unicode canonical
// decomposition, canonical ordering and full case folding).
#include "detail/unicode.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace kicad::detail {
    namespace {

        struct Mapping {
            char32_t code_point;
            std::uint32_t offset;
            std::uint8_t length;
        };

        struct CombiningRange {
            char32_t first;
            char32_t last;
            std::uint8_t ccc;
        };

#include "detail/unicode_tables.inc"

        constexpr char32_t hangul_first = 0xAC00;
        constexpr char32_t hangul_l_first = 0x1100;
        constexpr char32_t hangul_v_first = 0x1161;
        constexpr char32_t hangul_t_first = 0x11A7;
        constexpr char32_t hangul_v_count = 21;
        constexpr char32_t hangul_t_count = 28;
        constexpr char32_t hangul_count = 19 * hangul_v_count * hangul_t_count;

        std::optional<std::u32string> decode_utf8(std::string_view text) {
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
            const auto it = std::ranges::lower_bound(table, cp, {}, &Mapping::code_point);
            if (it == table.end() || it->code_point != cp) {
                return {};
            }
            return std::span<const char32_t>(mapping_pool).subspan(it->offset, it->length);
        }

        std::uint8_t combining_class(char32_t cp) {
            const auto it = std::ranges::upper_bound(combining_classes, cp, {}, &CombiningRange::first);
            if (it == std::begin(combining_classes)) {
                return 0;
            }
            const auto& range = *std::prev(it);
            return cp <= range.last ? range.ccc : 0;
        }

        /// Full canonical decomposition followed by canonical ordering.
        std::u32string decompose(const std::u32string& text) {
            std::u32string out;
            for (const char32_t cp : text) {
                if (cp >= hangul_first && cp < hangul_first + hangul_count) {
                    const char32_t index = cp - hangul_first;
                    out.push_back(hangul_l_first + index / (hangul_v_count * hangul_t_count));
                    out.push_back(hangul_v_first + (index % (hangul_v_count * hangul_t_count)) / hangul_t_count);
                    if (const char32_t t = index % hangul_t_count; t != 0) {
                        out.push_back(hangul_t_first + t);
                    }
                } else if (const auto mapped = lookup(decompositions, cp); !mapped.empty()) {
                    out.append(mapped.begin(), mapped.end());
                } else {
                    out.push_back(cp);
                }
            }
            // Each run of non-starters is ordered by combining class, stably.
            for (auto it = out.begin(); it != out.end();) {
                if (combining_class(*it) == 0) {
                    ++it;
                    continue;
                }
                const auto run_end = std::find_if(it, out.end(), [](char32_t cp) { return combining_class(cp) == 0; });
                std::stable_sort(it, run_end, [](char32_t a, char32_t b) { return combining_class(a) < combining_class(b); });
                it = run_end;
            }
            return out;
        }

        std::u32string case_fold(const std::u32string& text) {
            std::u32string out;
            for (const char32_t cp : text) {
                if (const auto mapped = lookup(case_folds, cp); !mapped.empty()) {
                    out.append(mapped.begin(), mapped.end());
                } else {
                    out.push_back(cp);
                }
            }
            return out;
        }

    }  // namespace

    std::optional<std::u32string> canonical_caseless_key(std::string_view text) {
        auto decoded = decode_utf8(text);
        if (!decoded) {
            return std::nullopt;
        }
        return decompose(case_fold(decompose(*decoded)));
    }

}  // namespace kicad::detail
