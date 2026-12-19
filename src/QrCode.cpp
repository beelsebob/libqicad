/// @file
/// QR code and Micro QR code encoding (ISO/IEC 18004:2024).
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "Detail/QrCode.hpp"

namespace qicad::detail::qr {

    namespace {

        /// Table 9, versions 1 to 40, levels L, M, Q, H: error correction
        /// codewords per block, then each group's block count and data
        /// codewords per block.
        constexpr std::array<std::array<Blocks, 4>, 40> qrBlocks{{
            {{{7, 1, 19, 0, 0}, {10, 1, 16, 0, 0}, {13, 1, 13, 0, 0}, {17, 1, 9, 0, 0}}},
            {{{10, 1, 34, 0, 0}, {16, 1, 28, 0, 0}, {22, 1, 22, 0, 0}, {28, 1, 16, 0, 0}}},
            {{{15, 1, 55, 0, 0}, {26, 1, 44, 0, 0}, {18, 2, 17, 0, 0}, {22, 2, 13, 0, 0}}},
            {{{20, 1, 80, 0, 0}, {18, 2, 32, 0, 0}, {26, 2, 24, 0, 0}, {16, 4, 9, 0, 0}}},
            {{{26, 1, 108, 0, 0}, {24, 2, 43, 0, 0}, {18, 2, 15, 2, 16}, {22, 2, 11, 2, 12}}},
            {{{18, 2, 68, 0, 0}, {16, 4, 27, 0, 0}, {24, 4, 19, 0, 0}, {28, 4, 15, 0, 0}}},
            {{{20, 2, 78, 0, 0}, {18, 4, 31, 0, 0}, {18, 2, 14, 4, 15}, {26, 4, 13, 1, 14}}},
            {{{24, 2, 97, 0, 0}, {22, 2, 38, 2, 39}, {22, 4, 18, 2, 19}, {26, 4, 14, 2, 15}}},
            {{{30, 2, 116, 0, 0}, {22, 3, 36, 2, 37}, {20, 4, 16, 4, 17}, {24, 4, 12, 4, 13}}},
            {{{18, 2, 68, 2, 69}, {26, 4, 43, 1, 44}, {24, 6, 19, 2, 20}, {28, 6, 15, 2, 16}}},
            {{{20, 4, 81, 0, 0}, {30, 1, 50, 4, 51}, {28, 4, 22, 4, 23}, {24, 3, 12, 8, 13}}},
            {{{24, 2, 92, 2, 93}, {22, 6, 36, 2, 37}, {26, 4, 20, 6, 21}, {28, 7, 14, 4, 15}}},
            {{{26, 4, 107, 0, 0}, {22, 8, 37, 1, 38}, {24, 8, 20, 4, 21}, {22, 12, 11, 4, 12}}},
            {{{30, 3, 115, 1, 116}, {24, 4, 40, 5, 41}, {20, 11, 16, 5, 17}, {24, 11, 12, 5, 13}}},
            {{{22, 5, 87, 1, 88}, {24, 5, 41, 5, 42}, {30, 5, 24, 7, 25}, {24, 11, 12, 7, 13}}},
            {{{24, 5, 98, 1, 99}, {28, 7, 45, 3, 46}, {24, 15, 19, 2, 20}, {30, 3, 15, 13, 16}}},
            {{{28, 1, 107, 5, 108}, {28, 10, 46, 1, 47}, {28, 1, 22, 15, 23}, {28, 2, 14, 17, 15}}},
            {{{30, 5, 120, 1, 121}, {26, 9, 43, 4, 44}, {28, 17, 22, 1, 23}, {28, 2, 14, 19, 15}}},
            {{{28, 3, 113, 4, 114}, {26, 3, 44, 11, 45}, {26, 17, 21, 4, 22}, {26, 9, 13, 16, 14}}},
            {{{28, 3, 107, 5, 108}, {26, 3, 41, 13, 42}, {30, 15, 24, 5, 25}, {28, 15, 15, 10, 16}}},
            {{{28, 4, 116, 4, 117}, {26, 17, 42, 0, 0}, {28, 17, 22, 6, 23}, {30, 19, 16, 6, 17}}},
            {{{28, 2, 111, 7, 112}, {28, 17, 46, 0, 0}, {30, 7, 24, 16, 25}, {24, 34, 13, 0, 0}}},
            {{{30, 4, 121, 5, 122}, {28, 4, 47, 14, 48}, {30, 11, 24, 14, 25}, {30, 16, 15, 14, 16}}},
            {{{30, 6, 117, 4, 118}, {28, 6, 45, 14, 46}, {30, 11, 24, 16, 25}, {30, 30, 16, 2, 17}}},
            {{{26, 8, 106, 4, 107}, {28, 8, 47, 13, 48}, {30, 7, 24, 22, 25}, {30, 22, 15, 13, 16}}},
            {{{28, 10, 114, 2, 115}, {28, 19, 46, 4, 47}, {28, 28, 22, 6, 23}, {30, 33, 16, 4, 17}}},
            {{{30, 8, 122, 4, 123}, {28, 22, 45, 3, 46}, {30, 8, 23, 26, 24}, {30, 12, 15, 28, 16}}},
            {{{30, 3, 117, 10, 118}, {28, 3, 45, 23, 46}, {30, 4, 24, 31, 25}, {30, 11, 15, 31, 16}}},
            {{{30, 7, 116, 7, 117}, {28, 21, 45, 7, 46}, {30, 1, 23, 37, 24}, {30, 19, 15, 26, 16}}},
            {{{30, 5, 115, 10, 116}, {28, 19, 47, 10, 48}, {30, 15, 24, 25, 25}, {30, 23, 15, 25, 16}}},
            {{{30, 13, 115, 3, 116}, {28, 2, 46, 29, 47}, {30, 42, 24, 1, 25}, {30, 23, 15, 28, 16}}},
            {{{30, 17, 115, 0, 0}, {28, 10, 46, 23, 47}, {30, 10, 24, 35, 25}, {30, 19, 15, 35, 16}}},
            {{{30, 17, 115, 1, 116}, {28, 14, 46, 21, 47}, {30, 29, 24, 19, 25}, {30, 11, 15, 46, 16}}},
            {{{30, 13, 115, 6, 116}, {28, 14, 46, 23, 47}, {30, 44, 24, 7, 25}, {30, 59, 16, 1, 17}}},
            {{{30, 12, 121, 7, 122}, {28, 12, 47, 26, 48}, {30, 39, 24, 14, 25}, {30, 22, 15, 41, 16}}},
            {{{30, 6, 121, 14, 122}, {28, 6, 47, 34, 48}, {30, 46, 24, 10, 25}, {30, 2, 15, 64, 16}}},
            {{{30, 17, 122, 4, 123}, {28, 29, 46, 14, 47}, {30, 49, 24, 10, 25}, {30, 24, 15, 46, 16}}},
            {{{30, 4, 122, 18, 123}, {28, 13, 46, 32, 47}, {30, 48, 24, 14, 25}, {30, 42, 15, 32, 16}}},
            {{{30, 20, 117, 4, 118}, {28, 40, 47, 7, 48}, {30, 43, 24, 22, 25}, {30, 10, 15, 67, 16}}},
            {{{30, 19, 118, 6, 119}, {28, 18, 47, 31, 48}, {30, 34, 24, 34, 25}, {30, 20, 15, 61, 16}}},
        }};

        /// Table 9, versions M1 to M4, levels L, M, Q (M1's L detects errors
        /// only); a version without a level has no blocks for it.
        constexpr std::array<std::array<Blocks, 3>, 4> microBlocks{{
            {{{2, 1, 3, 0, 0}, {}, {}}},
            {{{5, 1, 5, 0, 0}, {6, 1, 4, 0, 0}, {}}},
            {{{6, 1, 11, 0, 0}, {8, 1, 9, 0, 0}, {}}},
            {{{8, 1, 16, 0, 0}, {10, 1, 14, 0, 0}, {14, 1, 10, 0, 0}}},
        }};

        /// Table E.1: the alignment pattern centre coordinates after 6, of
        /// versions 2 to 40 (0 ends a shorter list).
        constexpr std::array<std::array<std::uint8_t, 6>, 39> alignment{{
            {18},
            {22},
            {26},
            {30},
            {34},
            {22, 38},
            {24, 42},
            {26, 46},
            {28, 50},
            {30, 54},
            {32, 58},
            {34, 62},
            {26, 46, 66},
            {26, 48, 70},
            {26, 50, 74},
            {30, 54, 78},
            {30, 56, 82},
            {30, 58, 86},
            {34, 62, 90},
            {28, 50, 72, 94},
            {26, 50, 74, 98},
            {30, 54, 78, 102},
            {28, 54, 80, 106},
            {32, 58, 84, 110},
            {30, 58, 86, 114},
            {34, 62, 90, 118},
            {26, 50, 74, 98, 122},
            {30, 54, 78, 102, 126},
            {26, 52, 78, 104, 130},
            {30, 56, 82, 108, 134},
            {34, 60, 86, 112, 138},
            {30, 58, 86, 114, 142},
            {34, 62, 90, 118, 146},
            {30, 54, 78, 102, 126, 150},
            {24, 50, 76, 102, 128, 154},
            {28, 54, 80, 106, 132, 158},
            {32, 58, 84, 110, 136, 162},
            {26, 54, 82, 110, 138, 166},
            {30, 58, 86, 114, 142, 170},
        }};

        /// GF(2^8) with the prime modulus x^8 + x^4 + x^3 + x^2 + 1 (7.5.2).
        struct Field {
            std::array<std::uint8_t, 512> exp{};
            std::array<int, 256> log{};

            constexpr Field() {
                int x = 1;
                for (int i = 0; i < 255; ++i) {
                    exp[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(x);
                    log[static_cast<std::size_t>(x)] = i;
                    x <<= 1;
                    if (x & 0x100) {
                        x ^= 0x11D;
                    }
                }
                for (std::size_t i = 255; i < exp.size(); ++i) {
                    exp[i] = exp[i - 255];
                }
            }

            [[nodiscard]] constexpr std::uint8_t multiply(std::uint8_t a, std::uint8_t b) const {
                return a == 0 || b == 0 ? 0 : exp[static_cast<std::size_t>(log[a] + log[b])];
            }
        };

        constexpr Field field;

        /// The remainder of `value` divided by `generator`, both binary
        /// polynomials, `generator` of degree `degree`.
        constexpr std::uint32_t polynomialRemainder(std::uint32_t value, std::uint32_t generator, int degree) {
            for (int bit = 31; bit >= degree; --bit) {
                if (value & (std::uint32_t{1} << bit)) {
                    value ^= generator << (bit - degree);
                }
            }
            return value;
        }

        /// How data is coded.
        enum class Mode {
            Numeric,
            Alphanumeric,
            Byte,
        };

        /// The value of an alphanumeric-mode character (Table 5), or -1.
        int alphanumericValue(char c) {
            if (c >= '0' && c <= '9') {
                return c - '0';
            }
            if (c >= 'A' && c <= 'Z') {
                return c - 'A' + 10;
            }
            constexpr std::string_view symbols = " $%*+-./:";
            const auto at = symbols.find(c);
            return at == std::string_view::npos ? -1 : 36 + static_cast<int>(at);
        }

        /// The bits of the character count indicator (Table 3), or 0 where
        /// the version has no such mode.
        int countBits(Mode mode, int version, bool micro) {
            if (micro) {
                constexpr int table[3][4] = {{3, 4, 5, 6}, {0, 3, 4, 5}, {0, 0, 4, 5}};
                return table[static_cast<int>(mode)][version - 1];
            }
            constexpr int table[3][3] = {{10, 12, 14}, {9, 11, 13}, {8, 16, 16}};
            return table[static_cast<int>(mode)][version < 10 ? 0 : version < 27 ? 1 : 2];
        }

        /// The data bits a version holds at a level (Table 7): every data
        /// codeword is 8 bits, but the last of M1 and M3 is 4.
        int dataBits(int version, bool micro, const Blocks& b) {
            const bool shortLast = micro && (version == 1 || version == 3);
            return b.dataCodewords() * 8 - (shortLast ? 4 : 0);
        }

        /// A string of bits, the first the most significant.
        struct Bits {
            std::vector<bool> bits;

            void put(std::uint32_t value, int count) {
                for (int i = count - 1; i >= 0; --i) {
                    bits.push_back((value >> i) & 1);
                }
            }

            [[nodiscard]] int size() const { return static_cast<int>(bits.size()); }
        };

        /// The bits of the data segment's payload, after its count.
        void putPayload(Bits& out, std::string_view data, Mode mode) {
            const std::size_t n = data.size();
            switch (mode) {
                case Mode::Numeric:
                    for (std::size_t i = 0; i < n; i += 3) {
                        const std::size_t digits = std::min<std::size_t>(3, n - i);
                        std::uint32_t value = 0;
                        for (std::size_t k = 0; k < digits; ++k) {
                            value = value * 10 + static_cast<std::uint32_t>(data[i + k] - '0');
                        }
                        out.put(value, digits == 3 ? 10 : digits == 2 ? 7 : 4);
                    }
                    break;
                case Mode::Alphanumeric:
                    for (std::size_t i = 0; i < n; i += 2) {
                        if (i + 1 < n) {
                            out.put(static_cast<std::uint32_t>(alphanumericValue(data[i]) * 45 + alphanumericValue(data[i + 1])), 11);
                        } else {
                            out.put(static_cast<std::uint32_t>(alphanumericValue(data[i])), 6);
                        }
                    }
                    break;
                case Mode::Byte:
                    for (const char c : data) {
                        out.put(static_cast<unsigned char>(c), 8);
                    }
                    break;
            }
        }

        int payloadBits(std::size_t n, Mode mode) {
            const auto count = static_cast<int>(n);
            switch (mode) {
                case Mode::Numeric:
                    return 10 * (count / 3) + (count % 3 == 0 ? 0 : count % 3 == 1 ? 4 : 7);
                case Mode::Alphanumeric:
                    return 11 * (count / 2) + 6 * (count % 2);
                case Mode::Byte:
                    break;
            }
            return 8 * count;
        }

        /// A matrix of modules under construction: each module's colour, and
        /// whether a function pattern or format or version information holds
        /// it.
        struct Matrix {
            int size = 0;
            std::vector<bool> dark;
            std::vector<bool> function;

            explicit Matrix(int n)
            : size(n)
            , dark(static_cast<std::size_t>(n * n))
            , function(static_cast<std::size_t>(n * n))
            {}

            [[nodiscard]] std::size_t at(int row, int column) const { return static_cast<std::size_t>(row * size + column); }

            void set(int row, int column, bool isDark) {
                dark[at(row, column)] = isDark;
                function[at(row, column)] = true;
            }

            /// A finder pattern (5.3.3) with its top left at `row`, `column`,
            /// and its separator (5.3.4) where that lies in the symbol.
            void finder(int row, int column) {
                for (int i = -1; i <= 7; ++i) {
                    for (int j = -1; j <= 7; ++j) {
                        const int r = row + i;
                        const int c = column + j;
                        if (r < 0 || r >= size || c < 0 || c >= size) {
                            continue;
                        }
                        const int ring = std::max(std::abs(i - 3), std::abs(j - 3));
                        set(r, c, ring != 2 && ring != 4);
                    }
                }
            }

            /// An alignment pattern (5.3.6) centred on `row`, `column`.
            void alignmentPattern(int row, int column) {
                for (int i = -2; i <= 2; ++i) {
                    for (int j = -2; j <= 2; ++j) {
                        set(row + i, column + j, std::max(std::abs(i), std::abs(j)) != 1);
                    }
                }
            }
        };

        /// The function patterns of a version, its format and version
        /// information areas reserved (dark where they are fixed dark).
        Matrix functionPatterns(int version, bool micro) {
            const int n = symbolSize(version, micro);
            Matrix m(n);
            m.finder(0, 0);
            if (micro) {
                for (int i = 8; i < n; ++i) {
                    m.set(0, i, i % 2 == 0);
                    m.set(i, 0, i % 2 == 0);
                }
                for (int i = 1; i <= 8; ++i) {
                    m.set(8, i, false);
                    m.set(i, 8, false);
                }
                return m;
            }
            m.finder(0, n - 7);
            m.finder(n - 7, 0);
            for (int i = 8; i < n - 8; ++i) {
                m.set(6, i, i % 2 == 0);
                m.set(i, 6, i % 2 == 0);
            }
            const std::vector<int> centres = alignmentCentres(version);
            for (const int row : centres) {
                for (const int column : centres) {
                    const bool onFinder = (row == 6 && (column == 6 || column == n - 7)) || (row == n - 7 && column == 6);
                    if (!onFinder) {
                        m.alignmentPattern(row, column);
                    }
                }
            }
            for (int i = 0; i <= 8; ++i) {
                if (i != 6) {
                    m.set(8, i, false);
                    m.set(i, 8, false);
                }
            }
            for (int i = 0; i < 8; ++i) {
                m.set(8, n - 1 - i, false);
                m.set(n - 1 - i, 8, false);
            }
            m.set(n - 8, 8, true);  // always dark (7.9.1)
            if (version >= 7) {
                for (int i = 0; i < 6; ++i) {
                    for (int j = 0; j < 3; ++j) {
                        m.set(i, n - 11 + j, false);
                        m.set(n - 11 + j, i, false);
                    }
                }
            }
            return m;
        }

        /// Places `bits` in the modules no function pattern holds (7.7.3):
        /// up and down two-module columns from the right, the vertical
        /// timing pattern's column skipped, and 0 once the bits run out.
        void place(Matrix& m, const std::vector<bool>& bits, bool micro) {
            std::size_t next = 0;
            bool upwards = true;
            for (int right = m.size - 1; right >= 1; right -= 2) {
                if (!micro && right == 6) {
                    right = 5;
                }
                for (int step = 0; step < m.size; ++step) {
                    const int row = upwards ? m.size - 1 - step : step;
                    for (int column = right; column >= right - 1; --column) {
                        if (!m.function[m.at(row, column)]) {
                            m.dark[m.at(row, column)] = next < bits.size() && bits[next];
                            ++next;
                        }
                    }
                }
                upwards = !upwards;
            }
        }

        /// Whether data mask pattern `condition` (Table 10, by its QR code
        /// reference) darkens the module at `i`, `j`.
        bool masks(int condition, int i, int j) {
            switch (condition) {
                case 0:
                    return (i + j) % 2 == 0;
                case 1:
                    return i % 2 == 0;
                case 2:
                    return j % 3 == 0;
                case 3:
                    return (i + j) % 3 == 0;
                case 4:
                    return (i / 2 + j / 3) % 2 == 0;
                case 5:
                    return (i * j) % 2 + (i * j) % 3 == 0;
                case 6:
                    return ((i * j) % 2 + (i * j) % 3) % 2 == 0;
                default:
                    return ((i + j) % 2 + (i * j) % 3) % 2 == 0;
            }
        }

        /// The QR code condition of a Micro QR code mask reference (Table 10).
        constexpr std::array<int, 4> microConditions{1, 4, 6, 7};

        /// Writes the format information (and version information) into `m`.
        void putInformation(Matrix& m, int version, bool micro, Level level, int mask) {
            const std::uint32_t format = formatInformation(version, micro, level, mask);
            const auto bit = [&](int i) { return ((format >> i) & 1) != 0; };
            const int n = m.size;
            if (micro) {
                // Bits 0 to 6 run down column 8 to bit 7 at (8, 8), then
                // bits 8 to 14 left along row 8 (Figure 26).
                for (int i = 0; i <= 6; ++i) {
                    m.dark[m.at(i + 1, 8)] = bit(i);
                }
                m.dark[m.at(8, 8)] = bit(7);
                for (int i = 8; i <= 14; ++i) {
                    m.dark[m.at(8, 15 - i)] = bit(i);
                }
                return;
            }
            for (int i = 0; i <= 5; ++i) {
                m.dark[m.at(i, 8)] = bit(i);
            }
            m.dark[m.at(7, 8)] = bit(6);
            m.dark[m.at(8, 8)] = bit(7);
            m.dark[m.at(8, 7)] = bit(8);
            for (int i = 9; i <= 14; ++i) {
                m.dark[m.at(8, 14 - i)] = bit(i);
            }
            for (int i = 0; i <= 7; ++i) {
                m.dark[m.at(8, n - 1 - i)] = bit(i);
            }
            for (int i = 8; i <= 14; ++i) {
                m.dark[m.at(n - 15 + i, 8)] = bit(i);
            }
            if (version >= 7) {
                const std::uint32_t info = versionInformation(version);
                for (int k = 0; k < 18; ++k) {
                    const bool on = ((info >> k) & 1) != 0;
                    m.dark[m.at(n - 11 + k % 3, k / 3)] = on;
                    m.dark[m.at(k / 3, n - 11 + k % 3)] = on;
                }
            }
        }

        /// The penalty points of a QR code symbol (7.8.3.1, Table 11).  The
        /// finder-like pattern counts once wherever four light modules of
        /// the symbol lie before or after it.
        int penalty(const Matrix& m) {
            const int n = m.size;
            int points = 0;
            int darkCount = 0;
            for (int pass = 0; pass < 2; ++pass) {
                for (int line = 0; line < n; ++line) {
                    const auto get = [&](int k) { return pass == 0 ? m.dark[m.at(line, k)] : m.dark[m.at(k, line)]; };
                    int run = 1;
                    for (int k = 1; k <= n; ++k) {
                        if (k < n && get(k) == get(k - 1)) {
                            ++run;
                            continue;
                        }
                        if (run >= 5) {
                            points += 3 + (run - 5);
                        }
                        run = 1;
                    }
                    for (int k = 0; k + 7 <= n; ++k) {
                        constexpr std::array<bool, 7> finderLike{true, false, true, true, true, false, true};
                        bool match = true;
                        for (int t = 0; t < 7 && match; ++t) {
                            match = get(k + t) == finderLike[static_cast<std::size_t>(t)];
                        }
                        if (!match) {
                            continue;
                        }
                        const auto light = [&](int from) {
                            if (from < 0 || from + 4 > n) {
                                return false;
                            }
                            for (int t = 0; t < 4; ++t) {
                                if (get(from + t)) {
                                    return false;
                                }
                            }
                            return true;
                        };
                        if (light(k - 4) || light(k + 7)) {
                            points += 40;
                        }
                    }
                }
            }
            for (int r = 0; r < n; ++r) {
                for (int c = 0; c < n; ++c) {
                    darkCount += m.dark[m.at(r, c)] ? 1 : 0;
                    if (r + 1 < n && c + 1 < n) {
                        const bool d = m.dark[m.at(r, c)];
                        if (m.dark[m.at(r, c + 1)] == d && m.dark[m.at(r + 1, c)] == d && m.dark[m.at(r + 1, c + 1)] == d) {
                            points += 3;
                        }
                    }
                }
            }
            const int percent = darkCount * 100 / (n * n);
            points += 10 * (std::abs(percent - 50) / 5);
            return points;
        }

        /// The evaluation score of a Micro QR code symbol (7.8.3.2): higher
        /// is better.
        int microScore(const Matrix& m) {
            const int n = m.size;
            int right = 0;
            int lower = 0;
            for (int i = 1; i < n; ++i) {
                right += m.dark[m.at(i, n - 1)] ? 1 : 0;
                lower += m.dark[m.at(n - 1, i)] ? 1 : 0;
            }
            return right <= lower ? right * 16 + lower : lower * 16 + right;
        }

    }  // namespace

    std::optional<Blocks> blocks(int version, bool micro, Level level) {
        const auto l = static_cast<std::size_t>(level);
        if (micro) {
            if (version < 1 || version > 4 || l > 2 || microBlocks[static_cast<std::size_t>(version - 1)][l].count1 == 0) {
                return std::nullopt;
            }
            return microBlocks[static_cast<std::size_t>(version - 1)][l];
        }
        if (version < 1 || version > 40) {
            return std::nullopt;
        }
        return qrBlocks[static_cast<std::size_t>(version - 1)][l];
    }

    int symbolSize(int version, bool micro) {
        return micro ? 9 + 2 * version : 17 + 4 * version;
    }

    std::vector<int> alignmentCentres(int version) {
        if (version < 2) {
            return {};
        }
        std::vector<int> out{6};
        for (const auto centre : alignment[static_cast<std::size_t>(version - 2)]) {
            if (centre != 0) {
                out.push_back(centre);
            }
        }
        return out;
    }

    int dataModules(int version, bool micro) {
        const Matrix m = functionPatterns(version, micro);
        return static_cast<int>(std::ranges::count(m.function, false));
    }

    std::vector<std::uint8_t> generatorPolynomial(int degree) {
        std::vector<std::uint8_t> g{1};
        for (int i = 0; i < degree; ++i) {
            // Multiply by x - 2^i, which is x + 2^i in this field.
            const std::uint8_t root = field.exp[static_cast<std::size_t>(i)];
            std::vector<std::uint8_t> next(g.size() + 1, 0);
            for (std::size_t k = 0; k < g.size(); ++k) {
                next[k] ^= g[k];
                next[k + 1] ^= field.multiply(g[k], root);
            }
            g = std::move(next);
        }
        return g;
    }

    std::vector<std::uint8_t> errorCorrection(std::span<const std::uint8_t> data, int count) {
        const std::vector<std::uint8_t> g = generatorPolynomial(count);
        std::vector<std::uint8_t> registers(static_cast<std::size_t>(count), 0);
        for (const std::uint8_t d : data) {
            const std::uint8_t factor = d ^ registers.front();
            std::rotate(registers.begin(), registers.begin() + 1, registers.end());
            registers.back() = 0;
            for (std::size_t i = 0; i < registers.size(); ++i) {
                registers[i] ^= field.multiply(g[i + 1], factor);
            }
        }
        return registers;
    }

    std::uint32_t formatInformation(int version, bool micro, Level level, int mask) {
        std::uint32_t data = 0;
        if (micro) {
            // The symbol number (Table 13).
            constexpr int first[4] = {0, 1, 3, 5};
            data = static_cast<std::uint32_t>((first[version - 1] + static_cast<int>(level)) << 2 | mask);
        } else {
            // The level indicator (Table 12).
            constexpr std::uint32_t indicator[4] = {0b01, 0b00, 0b11, 0b10};
            data = indicator[static_cast<int>(level)] << 3 | static_cast<std::uint32_t>(mask);
        }
        const std::uint32_t coded = data << 10 | polynomialRemainder(data << 10, 0b10100110111, 10);
        return coded ^ (micro ? 0b100010001000101 : 0b101010000010010);
    }

    std::uint32_t versionInformation(int version) {
        const auto data = static_cast<std::uint32_t>(version);
        return data << 12 | polynomialRemainder(data << 12, 0b1111100100101, 12);
    }

    std::optional<Symbol> encode(std::string_view data, Level level, bool micro, std::optional<int> forcedMask) {
        Mode mode = Mode::Byte;
        if (std::ranges::all_of(data, [](char c) { return c >= '0' && c <= '9'; })) {
            mode = Mode::Numeric;
        } else if (std::ranges::all_of(data, [](char c) { return alphanumericValue(c) >= 0; })) {
            mode = Mode::Alphanumeric;
        }
        if (micro && level == Level::H) {
            level = Level::Q;
        }

        // The smallest version that holds the data.
        Symbol symbol;
        symbol.micro = micro;
        std::optional<Blocks> structure;
        int capacity = 0;
        for (int version = 1; version <= (micro ? 4 : 40) && !structure; ++version) {
            const auto b = blocks(version, micro, level);
            const int count = countBits(mode, version, micro);
            if (!b || count == 0 || data.size() >= (std::size_t{1} << count)) {
                continue;
            }
            const int modeBits = micro ? version - 1 : 4;
            if (modeBits + count + payloadBits(data.size(), mode) <= dataBits(version, micro, *b)) {
                symbol.version = version;
                structure = b;
                capacity = dataBits(version, micro, *b);
            }
        }
        if (!structure) {
            return std::nullopt;
        }
        const int version = symbol.version;
        symbol.level = level;

        // The bit stream (7.4): mode, count, data, terminator, padding.
        Bits bits;
        if (micro) {
            bits.put(static_cast<std::uint32_t>(mode), version - 1);
        } else {
            constexpr std::uint32_t indicator[3] = {0b0001, 0b0010, 0b0100};
            bits.put(indicator[static_cast<int>(mode)], 4);
        }
        bits.put(static_cast<std::uint32_t>(data.size()), countBits(mode, version, micro));
        putPayload(bits, data, mode);
        const int terminator = micro ? 2 * version + 1 : 4;
        bits.put(0, std::min(terminator, capacity - bits.size()));
        const bool shortLast = capacity % 8 != 0;
        const int boundary = bits.size() < capacity - (shortLast ? 4 : 0) ? (bits.size() + 7) / 8 * 8 : capacity;
        bits.put(0, boundary - bits.size());
        for (bool first = true; bits.size() < capacity; first = !first) {
            if (capacity - bits.size() == 4) {
                bits.put(0, 4);
            } else {
                bits.put(first ? 0b11101100 : 0b00010001, 8);
            }
        }

        // Data codewords, a final 4-bit one in the high nibble.
        for (int i = 0; i < capacity; i += 8) {
            std::uint8_t value = 0;
            for (int k = 0; k < 8; ++k) {
                value = static_cast<std::uint8_t>(value << 1 | (i + k < capacity && bits.bits[static_cast<std::size_t>(i + k)] ? 1 : 0));
            }
            symbol.dataCodewords.push_back(value);
        }

        // Error correction per block, then interleaved (7.6).
        std::vector<std::vector<std::uint8_t>> dataBlocks;
        std::vector<std::vector<std::uint8_t>> ecBlocks;
        std::size_t offset = 0;
        for (int group = 0; group < 2; ++group) {
            const int count = group == 0 ? structure->count1 : structure->count2;
            const int size = group == 0 ? structure->data1 : structure->data2;
            for (int b = 0; b < count; ++b) {
                dataBlocks.emplace_back(symbol.dataCodewords.begin() + static_cast<std::ptrdiff_t>(offset),
                                        symbol.dataCodewords.begin() + static_cast<std::ptrdiff_t>(offset + static_cast<std::size_t>(size)));
                ecBlocks.push_back(errorCorrection(dataBlocks.back(), structure->ecPerBlock));
                offset += static_cast<std::size_t>(size);
            }
        }
        const std::size_t longest = dataBlocks.back().size();
        for (std::size_t i = 0; i < longest; ++i) {
            for (const auto& block : dataBlocks) {
                if (i < block.size()) {
                    symbol.codewords.push_back(block[i]);
                }
            }
        }
        for (std::size_t i = 0; i < static_cast<std::size_t>(structure->ecPerBlock); ++i) {
            for (const auto& block : ecBlocks) {
                symbol.codewords.push_back(block[i]);
            }
        }

        // The modules' bits: the data bits (so 4 of a short final codeword),
        // then the error correction codewords; remainder bits are 0.
        std::vector<bool> stream;
        for (std::size_t i = 0; i < symbol.codewords.size(); ++i) {
            const bool shortCodeword = shortLast && i + 1 == symbol.dataCodewords.size();
            for (int k = 7; k >= (shortCodeword ? 4 : 0); --k) {
                stream.push_back(((symbol.codewords[i] >> k) & 1) != 0);
            }
        }

        Matrix base = functionPatterns(version, micro);
        place(base, stream, micro);

        // Each mask in turn; the best scoring is kept, the first of equals.
        const int maskCount = micro ? 4 : 8;
        std::optional<Matrix> best;
        int bestScore = 0;
        for (int mask = 0; mask < maskCount; ++mask) {
            if (forcedMask && mask != *forcedMask) {
                continue;
            }
            Matrix candidate = base;
            const int condition = micro ? microConditions[static_cast<std::size_t>(mask)] : mask;
            for (int r = 0; r < candidate.size; ++r) {
                for (int c = 0; c < candidate.size; ++c) {
                    if (!candidate.function[candidate.at(r, c)] && masks(condition, r, c)) {
                        candidate.dark[candidate.at(r, c)] = !candidate.dark[candidate.at(r, c)];
                    }
                }
            }
            putInformation(candidate, version, micro, level, mask);
            const int score = micro ? -microScore(candidate) : penalty(candidate);
            if (!best || score < bestScore) {
                best = std::move(candidate);
                bestScore = score;
                symbol.mask = mask;
            }
        }
        if (!best) {
            return std::nullopt;
        }
        symbol.size = best->size;
        symbol.modules = std::move(best->dark);
        return symbol;
    }

}  // namespace qicad::detail::qr
