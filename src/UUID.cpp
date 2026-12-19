/// @file
/// UUID text shared by every format: generation and the canonical shape.
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>

#include "QiCad/Common.hpp"

namespace qicad {

    Uuid newUuid() {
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

    namespace {

        /// The SHA-1 digest (FIPS 180-4) of `message`.
        std::array<std::uint8_t, 20> sha1(const std::string& message) {
            std::array<std::uint32_t, 5> h = {0x67452301U, 0xEFCDAB89U, 0x98BADCFEU, 0x10325476U, 0xC3D2E1F0U};
            std::string padded = message;
            padded.push_back(static_cast<char>(0x80));
            while (padded.size() % 64 != 56) {
                padded.push_back('\0');
            }
            const std::uint64_t bits = static_cast<std::uint64_t>(message.size()) * 8U;
            for (int shift = 56; shift >= 0; shift -= 8) {
                padded.push_back(static_cast<char>((bits >> shift) & 0xFFU));
            }
            const auto rotl = [](std::uint32_t x, int n) { return (x << n) | (x >> (32 - n)); };
            for (std::size_t block = 0; block < padded.size(); block += 64) {
                std::array<std::uint32_t, 80> w{};
                for (std::size_t t = 0; t < 16; ++t) {
                    for (std::size_t b = 0; b < 4; ++b) {
                        w[t] = (w[t] << 8) | static_cast<std::uint8_t>(padded[block + 4 * t + b]);
                    }
                }
                for (std::size_t t = 16; t < 80; ++t) {
                    w[t] = rotl(w[t - 3] ^ w[t - 8] ^ w[t - 14] ^ w[t - 16], 1);
                }
                std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
                for (std::size_t t = 0; t < 80; ++t) {
                    std::uint32_t f = 0;
                    std::uint32_t k = 0;
                    if (t < 20) {
                        f = (b & c) | (~b & d);
                        k = 0x5A827999U;
                    } else if (t < 40) {
                        f = b ^ c ^ d;
                        k = 0x6ED9EBA1U;
                    } else if (t < 60) {
                        f = (b & c) | (b & d) | (c & d);
                        k = 0x8F1BBCDCU;
                    } else {
                        f = b ^ c ^ d;
                        k = 0xCA62C1D6U;
                    }
                    const std::uint32_t next = rotl(a, 5) + f + e + k + w[t];
                    e = d;
                    d = c;
                    c = rotl(b, 30);
                    b = a;
                    a = next;
                }
                h[0] += a;
                h[1] += b;
                h[2] += c;
                h[3] += d;
                h[4] += e;
            }
            std::array<std::uint8_t, 20> out{};
            for (std::size_t i = 0; i < 20; ++i) {
                out[i] = static_cast<std::uint8_t>((h[i / 4] >> (24 - 8 * (i % 4))) & 0xFFU);
            }
            return out;
        }

        int hexValue(char ch) {
            if (ch >= '0' && ch <= '9') {
                return ch - '0';
            }
            if (ch >= 'a' && ch <= 'f') {
                return ch - 'a' + 10;
            }
            if (ch >= 'A' && ch <= 'F') {
                return ch - 'A' + 10;
            }
            return -1;
        }

    }  // namespace

    std::optional<Uuid> nameBasedUuid(const Uuid& space, std::string_view name) {
        std::string message;
        for (std::size_t i = 0; i < space.str().size(); ++i) {
            const char ch = space.str()[i];
            if (ch == '-') {
                continue;
            }
            const int high = hexValue(ch);
            const int low = i + 1 < space.str().size() ? hexValue(space.str()[i + 1]) : -1;
            if (high < 0 || low < 0) {
                return std::nullopt;
            }
            message.push_back(static_cast<char>(high * 16 + low));
            ++i;
        }
        if (message.size() != 16) {
            return std::nullopt;
        }
        message.append(name);
        std::array<std::uint8_t, 20> digest = sha1(message);
        digest[6] = static_cast<std::uint8_t>((digest[6] & 0x0FU) | 0x50U);  // version 5
        digest[8] = static_cast<std::uint8_t>((digest[8] & 0x3FU) | 0x80U);  // variant 1
        static constexpr std::string_view digits = "0123456789abcdef";
        std::string out;
        out.reserve(36);
        for (std::size_t i = 0; i < 16; ++i) {
            out.push_back(digits[digest[i] >> 4]);
            out.push_back(digits[digest[i] & 0xFU]);
            if (i == 3 || i == 5 || i == 7 || i == 9) {
                out.push_back('-');
            }
        }
        return Uuid(std::move(out));
    }

    bool isCanonicalUuid(std::string_view id) noexcept {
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

}  // namespace qicad
