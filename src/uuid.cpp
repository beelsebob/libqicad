// UUID text shared by every format: generation and the canonical shape.
#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <string_view>
#include <utility>

#include "kicad/common.hpp"

namespace kicad {

    Uuid new_uuid() {
        thread_local std::mt19937_64 engine{std::random_device{}()};
        std::uniform_int_distribution<std::uint64_t> dist;
        const std::uint64_t hi = (dist(engine) & 0xFFFFFFFFFFFF0FFFULL) | 0x0000000000004000ULL;  // version 4
        const std::uint64_t lo = (dist(engine) & 0x3FFFFFFFFFFFFFFFULL) | 0x8000000000000000ULL;  // variant 1
        static constexpr std::string_view digits = "0123456789abcdef";
        std::string out;
        out.reserve(36);
        for (int i = 0; i < 32; ++i) {
            const std::uint64_t word = i < 16 ? hi : lo;
            const int shift = 60 - 4 * (i % 16);
            out.push_back(digits[(word >> shift) & 0xFU]);
            if (i == 7 || i == 11 || i == 15 || i == 19) {
                out.push_back('-');
            }
        }
        return Uuid(std::move(out));
    }

    bool is_canonical_uuid(std::string_view id) noexcept {
        if (id.size() != 36) {
            return false;
        }
        for (std::size_t i = 0; i < id.size(); ++i) {
            const char ch = id[i];
            if (i == 8 || i == 13 || i == 18 || i == 23) {
                if (ch != '-') {
                    return false;
                }
            } else if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) {
                return false;
            }
        }
        return true;
    }

}  // namespace kicad
