/// @file
/// Data Matrix symbols.
#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

#include "Detail/DataMatrix.hpp"
#include "TestFramework.hpp"

namespace dm = qicad::detail::datamatrix;

namespace {

    std::vector<std::uint8_t> bytes(std::initializer_list<int> values) {
        std::vector<std::uint8_t> out;
        for (const int v : values) {
            out.push_back(static_cast<std::uint8_t>(v));
        }
        return out;
    }

    /// Whether row `row` of the mapping matrix is `expected`, each module
    /// written codeword times 10 plus bit (Figures F.9 to F.13).
    bool mappingRow(const std::vector<int>& mapping, int columns, int row, std::initializer_list<int> expected) {
        int c = 0;
        for (const int value : expected) {
            if (mapping[static_cast<std::size_t>(row * columns + c++)] != value) {
                return false;
            }
        }
        return true;
    }

}  // namespace

TEST_CASE("datamatrix: symbol sizes agree with Table 7") {
    int previous = 0;
    for (const auto& s : dm::symbolSizes()) {
        // Each data region plus its two-module frame tiles the symbol.
        CHECK(s.rows % (s.regionRows + 2) == 0);
        CHECK(s.columns % (s.regionColumns + 2) == 0);
        // Every mapping-matrix module holds a codeword bit, but for the
        // four fixed corner modules of some sizes.
        const int modules = s.mappingRows() * s.mappingColumns();
        const int bits = 8 * (s.dataCodewords + s.errorCodewords);
        CHECK((modules == bits || modules == bits + 4));
        CHECK(s.errorCodewords % s.blocks == 0);
        if (s.rows == s.columns) {
            CHECK(s.dataCodewords > previous);
            previous = s.dataCodewords;
        }
    }
    CHECK(dm::symbolSizes().size() == 30u);
}

TEST_CASE("datamatrix: encodation, padding and error correction") {
    // Digit pairs, single characters, and Upper Shift for bytes from 128.
    CHECK((dm::asciiCodewords("123456") == bytes({142, 164, 186})));
    CHECK((dm::asciiCodewords("A1") == bytes({66, 50})));
    CHECK((dm::asciiCodewords("\xA5") == bytes({235, 38})));  // the Yen sign of 5.2.4.2
    // The first pad is 129 and later ones randomised by position (Annex B.1).
    CHECK((dm::padded({50}, 4) == bytes({50, 129, 70, 220})));

    // A single codeword's error correction is its generator's lower
    // coefficients (Annex E.1).
    CHECK((dm::errorCorrection(bytes({1}), 5) == bytes({62, 111, 15, 48, 228})));
    CHECK((dm::errorCorrection(bytes({1}), 7) == bytes({254, 92, 240, 134, 144, 68, 23})));
    CHECK((dm::errorCorrection(bytes({1}), 10) == bytes({61, 110, 255, 116, 248, 223, 166, 185, 24, 28})));
    CHECK((dm::errorCorrection(bytes({1}), 11) == bytes({120, 97, 60, 245, 39, 168, 194, 12, 205, 138, 175})));
}

TEST_CASE("datamatrix: symbol character placement follows Annex F") {
    const auto f9 = dm::placement(8, 8);
    CHECK(mappingRow(f9, 8, 0, {21, 22, 36, 37, 38, 43, 44, 45}));
    CHECK(mappingRow(f9, 8, 3, {15, 61, 62, 56, 57, 58, 13, 14}));
    CHECK(mappingRow(f9, 8, 7, {77, 78, 33, 34, 35, 41, 42, 76}));

    // Size 10 leaves its lower right corner to the fixed pattern.
    const auto f10 = dm::placement(10, 10);
    CHECK(mappingRow(f10, 10, 0, {21, 22, 36, 37, 38, 43, 44, 45, 11, 12}));
    CHECK(mappingRow(f10, 10, 8, {31, 32, 86, 87, 88, 123, 124, 125, 1, 0}));
    CHECK(mappingRow(f10, 10, 9, {33, 34, 35, 41, 42, 126, 127, 128, 0, 1}));

    const auto f11 = dm::placement(12, 12);
    CHECK(mappingRow(f11, 12, 0, {21, 22, 36, 37, 38, 43, 44, 45, 131, 132, 84, 85}));
    CHECK(mappingRow(f11, 12, 11, {81, 82, 83, 176, 177, 178, 33, 34, 35, 41, 42, 76}));

    const auto f12 = dm::placement(14, 14);
    CHECK(mappingRow(f12, 14, 0, {21, 22, 36, 37, 38, 43, 44, 45, 131, 132, 84, 85, 86, 87}));

    const auto f13 = dm::placement(6, 16);
    CHECK(mappingRow(f13, 16, 0, {21, 22, 36, 37, 38, 43, 44, 45, 91, 92, 106, 107, 108, 73, 74, 75}));
    CHECK(mappingRow(f13, 16, 5, {71, 66, 67, 68, 33, 34, 35, 41, 42, 126, 127, 128, 103, 104, 105, 72}));
}

TEST_CASE("datamatrix: the encode example of Annex O") {
    const auto symbol = dm::encode("123456");
    REQUIRE(symbol);
    CHECK(symbol->size.rows == 10);
    CHECK((symbol->codewords == bytes({142, 164, 186, 114, 25, 5, 88, 102})));

    // Figure O.1, the mapping matrix, inside the finder pattern of Figure O.2.
    const std::vector<std::string> figure{
        "10010110", "10000010", "10001110", "10000100", "00000111", "11011000", "11101100", "00111010",
    };
    for (int r = 0; r < 8; ++r) {
        for (int c = 0; c < 8; ++c) {
            CHECK(symbol->dark(r + 1, c + 1) == (figure[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)] == '1'));
        }
    }
    for (int i = 0; i < 10; ++i) {
        CHECK(symbol->dark(i, 0));                  // the solid left side
        CHECK(symbol->dark(9, i));                  // and bottom
        CHECK(symbol->dark(0, i) == (i % 2 == 0));  // the alternating top
        CHECK(symbol->dark(i, 9) == (i % 2 == 1));  // and right
    }
}

TEST_CASE("datamatrix: symbols with several data regions and blocks") {
    // 62 codewords fill a 32 x 32 symbol of four regions; one more needs 36 x 36.
    CHECK(dm::encode(std::string(62, 'A'))->size.rows == 32);
    CHECK(dm::encode(std::string(63, 'A'))->size.rows == 36);
    // The largest symbol holds 1 558 codewords, in ten blocks.
    const auto largest = dm::encode(std::string(1558, 'A'));
    REQUIRE(largest);
    CHECK(largest->size.rows == 144);
    CHECK(largest->codewords.size() == 1558u + 620u);
    CHECK(!dm::encode(std::string(1559, 'A')));
    // Alignment patterns: a solid row below each region and column left of it.
    const auto four = dm::encode(std::string(62, 'A'));
    for (int i = 0; i < 32; ++i) {
        CHECK(four->dark(15, i));
        CHECK(four->dark(i, 16));
        CHECK(four->dark(16, i) == (i % 2 == 0));
        CHECK(four->dark(i, 15) == (i % 2 == 1));
    }
}
