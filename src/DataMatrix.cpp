/// @file
/// Data Matrix ECC 200 encoding (ISO/IEC 16022:2006).
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "Detail/DataMatrix.hpp"

namespace qicad::detail::datamatrix {

    namespace {

        /// Table 7: symbol rows and columns, data region rows and columns,
        /// data and error correction codewords, and interleaved blocks.
        constexpr std::array<SymbolSize, 30> sizes{{
            {10, 10, 8, 8, 3, 5, 1},
            {12, 12, 10, 10, 5, 7, 1},
            {14, 14, 12, 12, 8, 10, 1},
            {16, 16, 14, 14, 12, 12, 1},
            {18, 18, 16, 16, 18, 14, 1},
            {20, 20, 18, 18, 22, 18, 1},
            {22, 22, 20, 20, 30, 20, 1},
            {24, 24, 22, 22, 36, 24, 1},
            {26, 26, 24, 24, 44, 28, 1},
            {32, 32, 14, 14, 62, 36, 1},
            {36, 36, 16, 16, 86, 42, 1},
            {40, 40, 18, 18, 114, 48, 1},
            {44, 44, 20, 20, 144, 56, 1},
            {48, 48, 22, 22, 174, 68, 1},
            {52, 52, 24, 24, 204, 84, 2},
            {64, 64, 14, 14, 280, 112, 2},
            {72, 72, 16, 16, 368, 144, 4},
            {80, 80, 18, 18, 456, 192, 4},
            {88, 88, 20, 20, 576, 224, 4},
            {96, 96, 22, 22, 696, 272, 4},
            {104, 104, 24, 24, 816, 336, 6},
            {120, 120, 18, 18, 1050, 408, 6},
            {132, 132, 20, 20, 1304, 496, 8},
            {144, 144, 22, 22, 1558, 620, 10},
            {8, 18, 6, 16, 5, 7, 1},
            {8, 32, 6, 14, 10, 11, 1},
            {12, 26, 10, 24, 16, 14, 1},
            {12, 36, 10, 16, 22, 18, 1},
            {16, 36, 14, 16, 32, 24, 1},
            {16, 48, 14, 22, 49, 28, 1},
        }};

        constexpr std::size_t squareSizes = 24;

        /// GF(2^8) with the prime modulus x^8 + x^5 + x^3 + x^2 + 1 (5.7.1).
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
                        x ^= 301;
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

        /// The symbol character placement of Annex F.1, filling `array`.
        class Placement {
        public:
            Placement(int rows, int columns)
            : _rows(rows)
            , _columns(columns)
            , _array(static_cast<std::size_t>(rows * columns), 0)
            {}

            std::vector<int> run() {
                int chr = 1;
                int row = 4;
                int col = 0;
                do {
                    // The special corner cases first.
                    if (row == _rows && col == 0) {
                        corner1(chr++);
                    }
                    if (row == _rows - 2 && col == 0 && _columns % 4 != 0) {
                        corner2(chr++);
                    }
                    if (row == _rows - 2 && col == 0 && _columns % 8 == 4) {
                        corner3(chr++);
                    }
                    if (row == _rows + 4 && col == 2 && _columns % 8 == 0) {
                        corner4(chr++);
                    }
                    // Sweep up and to the right...
                    do {
                        if (row < _rows && col >= 0 && at(row, col) == 0) {
                            utah(row, col, chr++);
                        }
                        row -= 2;
                        col += 2;
                    } while (row >= 0 && col < _columns);
                    row += 1;
                    col += 3;
                    // ...then down and to the left.
                    do {
                        if (row >= 0 && col < _columns && at(row, col) == 0) {
                            utah(row, col, chr++);
                        }
                        row += 2;
                        col -= 2;
                    } while (row < _rows && col >= 0);
                    row += 3;
                    col += 1;
                } while (row < _rows || col < _columns);
                // An untouched lower right corner holds a fixed pattern.
                if (at(_rows - 1, _columns - 1) == 0) {
                    at(_rows - 1, _columns - 1) = 1;
                    at(_rows - 2, _columns - 2) = 1;
                }
                return std::move(_array);
            }

        private:
            int& at(int row, int col) { return _array[static_cast<std::size_t>(row * _columns + col)]; }

            /// Places bit `bit` of codeword `chr`, wrapping round the edges.
            void module(int row, int col, int chr, int bit) {
                if (row < 0) {
                    row += _rows;
                    col += 4 - ((_rows + 4) % 8);
                }
                if (col < 0) {
                    col += _columns;
                    row += 4 - ((_columns + 4) % 8);
                }
                at(row, col) = 10 * chr + bit;
            }

            /// The eight bits of a regular symbol character, its last bit at
            /// `row`, `col`.
            void utah(int row, int col, int chr) {
                module(row - 2, col - 2, chr, 1);
                module(row - 2, col - 1, chr, 2);
                module(row - 1, col - 2, chr, 3);
                module(row - 1, col - 1, chr, 4);
                module(row - 1, col, chr, 5);
                module(row, col - 2, chr, 6);
                module(row, col - 1, chr, 7);
                module(row, col, chr, 8);
            }

            void corner1(int chr) {
                module(_rows - 1, 0, chr, 1);
                module(_rows - 1, 1, chr, 2);
                module(_rows - 1, 2, chr, 3);
                module(0, _columns - 2, chr, 4);
                module(0, _columns - 1, chr, 5);
                module(1, _columns - 1, chr, 6);
                module(2, _columns - 1, chr, 7);
                module(3, _columns - 1, chr, 8);
            }

            void corner2(int chr) {
                module(_rows - 3, 0, chr, 1);
                module(_rows - 2, 0, chr, 2);
                module(_rows - 1, 0, chr, 3);
                module(0, _columns - 4, chr, 4);
                module(0, _columns - 3, chr, 5);
                module(0, _columns - 2, chr, 6);
                module(0, _columns - 1, chr, 7);
                module(1, _columns - 1, chr, 8);
            }

            void corner3(int chr) {
                module(_rows - 3, 0, chr, 1);
                module(_rows - 2, 0, chr, 2);
                module(_rows - 1, 0, chr, 3);
                module(0, _columns - 2, chr, 4);
                module(0, _columns - 1, chr, 5);
                module(1, _columns - 1, chr, 6);
                module(2, _columns - 1, chr, 7);
                module(3, _columns - 1, chr, 8);
            }

            void corner4(int chr) {
                module(_rows - 1, 0, chr, 1);
                module(_rows - 1, _columns - 1, chr, 2);
                module(0, _columns - 3, chr, 3);
                module(0, _columns - 2, chr, 4);
                module(0, _columns - 1, chr, 5);
                module(1, _columns - 3, chr, 6);
                module(1, _columns - 2, chr, 7);
                module(1, _columns - 1, chr, 8);
            }

            int _rows;
            int _columns;
            std::vector<int> _array;
        };

    }  // namespace

    std::span<const SymbolSize> symbolSizes() {
        return sizes;
    }

    std::vector<std::uint8_t> asciiCodewords(std::string_view data) {
        std::vector<std::uint8_t> out;
        const auto digit = [](char c) { return c >= '0' && c <= '9'; };
        for (std::size_t i = 0; i < data.size(); ++i) {
            const auto c = static_cast<unsigned char>(data[i]);
            if (i + 1 < data.size() && digit(data[i]) && digit(data[i + 1])) {
                out.push_back(static_cast<std::uint8_t>((data[i] - '0') * 10 + (data[i + 1] - '0') + 130));
                ++i;
            } else if (c >= 128) {
                out.push_back(235);  // Upper Shift
                out.push_back(static_cast<std::uint8_t>(c - 128 + 1));
            } else {
                out.push_back(static_cast<std::uint8_t>(c + 1));
            }
        }
        return out;
    }

    std::vector<std::uint8_t> padded(std::vector<std::uint8_t> codewords, int capacity) {
        // The first pad is 129 as it is; those after it are randomised by
        // their position, counting codewords from 1.
        bool first = true;
        while (static_cast<int>(codewords.size()) < capacity) {
            const int position = static_cast<int>(codewords.size()) + 1;
            int value = 129;
            if (!first) {
                value += (149 * position) % 253 + 1;
                if (value > 254) {
                    value -= 254;
                }
            }
            codewords.push_back(static_cast<std::uint8_t>(value));
            first = false;
        }
        return codewords;
    }

    std::vector<std::uint8_t> errorCorrection(std::span<const std::uint8_t> data, int count) {
        // The generator is the product of x - 2^i for i from 1 to count.
        std::vector<std::uint8_t> g{1};
        for (int i = 1; i <= count; ++i) {
            const std::uint8_t root = field.exp[static_cast<std::size_t>(i)];
            std::vector<std::uint8_t> next(g.size() + 1, 0);
            for (std::size_t k = 0; k < g.size(); ++k) {
                next[k] ^= g[k];
                next[k + 1] ^= field.multiply(g[k], root);
            }
            g = std::move(next);
        }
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

    std::vector<int> placement(int rows, int columns) {
        return Placement(rows, columns).run();
    }

    std::optional<Symbol> encode(std::string_view data) {
        const std::vector<std::uint8_t> encoded = asciiCodewords(data);
        const auto fits = std::ranges::find_if(sizes.begin(), sizes.begin() + squareSizes,
                                               [&](const SymbolSize& s) { return static_cast<int>(encoded.size()) <= s.dataCodewords; });
        if (fits == sizes.begin() + squareSizes) {
            return std::nullopt;
        }
        Symbol symbol;
        symbol.size = *fits;
        const SymbolSize& s = symbol.size;
        std::vector<std::uint8_t> codewords = padded(encoded, s.dataCodewords);

        // Data codeword i belongs to block i mod blocks, and so does error
        // correction codeword j (Annex A).
        const auto blocks = static_cast<std::size_t>(s.blocks);
        const std::size_t ecPerBlock = static_cast<std::size_t>(s.errorCodewords) / blocks;
        std::vector<std::uint8_t> ec(static_cast<std::size_t>(s.errorCodewords));
        for (std::size_t b = 0; b < blocks; ++b) {
            std::vector<std::uint8_t> block;
            for (std::size_t i = b; i < codewords.size(); i += blocks) {
                block.push_back(codewords[i]);
            }
            const auto check = errorCorrection(block, static_cast<int>(ecPerBlock));
            for (std::size_t j = 0; j < ecPerBlock; ++j) {
                ec[j * blocks + b] = check[j];
            }
        }
        codewords.insert(codewords.end(), ec.begin(), ec.end());
        symbol.codewords = codewords;

        // Each data region is framed by its finder or alignment patterns: a
        // solid column on its left and row below it, and modules alternating
        // above it and to its right, dark at even columns and odd rows.
        const int mappingRows = s.mappingRows();
        const int mappingColumns = s.mappingColumns();
        const std::vector<int> mapping = placement(mappingRows, mappingColumns);
        symbol.modules.assign(static_cast<std::size_t>(s.rows * s.columns), false);
        const int blockRows = s.regionRows + 2;
        const int blockColumns = s.regionColumns + 2;
        for (int r = 0; r < s.rows; ++r) {
            for (int c = 0; c < s.columns; ++c) {
                const int lr = r % blockRows;
                const int lc = c % blockColumns;
                bool dark = false;
                if (lc == 0 || lr == blockRows - 1) {
                    dark = true;
                } else if (lr == 0) {
                    dark = lc % 2 == 0;
                } else if (lc == blockColumns - 1) {
                    dark = lr % 2 == 1;
                } else {
                    const int mr = r / blockRows * s.regionRows + lr - 1;
                    const int mc = c / blockColumns * s.regionColumns + lc - 1;
                    const int value = mapping[static_cast<std::size_t>(mr * mappingColumns + mc)];
                    if (value == 1) {
                        dark = true;
                    } else if (value >= 10) {
                        const std::uint8_t codeword = codewords[static_cast<std::size_t>(value / 10 - 1)];
                        dark = ((codeword >> (8 - value % 10)) & 1) != 0;
                    }
                }
                symbol.modules[static_cast<std::size_t>(r * s.columns + c)] = dark;
            }
        }
        return symbol;
    }

}  // namespace qicad::detail::datamatrix
