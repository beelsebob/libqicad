/// @file
/// QR and Micro QR codes.
#include <array>
#include <initializer_list>
#include <cstdint>
#include <string>
#include <vector>

#include "Detail/QrCode.hpp"
#include "TestFramework.hpp"

namespace qr = qicad::detail::qr;

namespace {

    // ISO/IEC 18004:2024, Table 1: total codewords and data modules of
    // versions 1 to 40.
    constexpr std::array<int, 40> totalCodewords{26,   44,   70,   100,  134,  172,  196,  242,  292,  346,  404,  466,  532,  581,
                                                 655,  733,  815,  901,  991,  1085, 1156, 1258, 1364, 1474, 1588, 1706, 1828, 1921,
                                                 2051, 2185, 2323, 2465, 2611, 2761, 2876, 3034, 3196, 3362, 3532, 3706};
    constexpr std::array<int, 40> dataModules{208,   359,   567,   807,   1079,  1383,  1568,  1936,  2336,  2768,  3232,  3728,  4256,  4651,
                                              5243,  5867,  6523,  7211,  7931,  8683,  9252,  10068, 10916, 11796, 12708, 13652, 14628, 15371,
                                              16411, 17483, 18587, 19723, 20891, 22091, 23008, 24272, 25568, 26896, 28256, 29648};

    // Table 7: data codewords of versions 1 to 40 at L, M, Q, H.
    constexpr std::array<std::array<int, 4>, 40> dataCodewords{{
        {19, 16, 13, 9},         {34, 28, 22, 16},        {55, 44, 34, 26},        {80, 64, 48, 36},        {108, 86, 62, 46},
        {136, 108, 76, 60},      {156, 124, 88, 66},      {194, 154, 110, 86},     {232, 182, 132, 100},    {274, 216, 154, 122},
        {324, 254, 180, 140},    {370, 290, 206, 158},    {428, 334, 244, 180},    {461, 365, 261, 197},    {523, 415, 295, 223},
        {589, 453, 325, 253},    {647, 507, 367, 283},    {721, 563, 397, 313},    {795, 627, 445, 341},    {861, 669, 485, 385},
        {932, 714, 512, 406},    {1006, 782, 568, 442},   {1094, 860, 614, 464},   {1174, 914, 664, 514},   {1276, 1000, 718, 538},
        {1370, 1062, 754, 596},  {1468, 1128, 808, 628},  {1531, 1193, 871, 661},  {1631, 1267, 911, 701},  {1735, 1373, 985, 745},
        {1843, 1455, 1033, 793}, {1955, 1541, 1115, 845}, {2071, 1631, 1171, 901}, {2191, 1725, 1231, 961}, {2306, 1812, 1286, 986},
        {2434, 1914, 1354, 1054}, {2566, 1992, 1426, 1096}, {2702, 2102, 1502, 1142}, {2812, 2216, 1582, 1222}, {2956, 2334, 1666, 1276},
    }};

    /// alpha^e in GF(2^8) under x^8 + x^4 + x^3 + x^2 + 1.
    std::uint8_t alpha(int e) {
        int x = 1;
        for (int i = 0; i < e; ++i) {
            x <<= 1;
            if (x & 0x100) {
                x ^= 0x11D;
            }
        }
        return static_cast<std::uint8_t>(x);
    }

    // Figure I.2 (the version 1-M symbol, mask 010) and Figure I.4 (the
    // version M2-L symbol, mask 01), row by row, '#' dark.  Figure I.2's
    // leader line from its key crosses module (7, 5), a separator module
    // that is light.
    const std::vector<std::string> figureI2{
        "#######..#.##.#######",
        "#.....#..####.#.....#",
        "#.###.#.#.....#.###.#",
        "#.###.#.##....#.###.#",
        "#.###.#.#.###.#.###.#",
        "#.....#.#...#.#.....#",
        "#######.#.#.#.#######",
        "........#..##........",
        "#.#####..#..#.#####..",
        "...#.#.##.#.#..#.##..",
        "..#...##.#.#.#..#####",
        "....#....#.....####..",
        "...######..#.#..#....",
        "........#.#####..##..",
        "#######..##.#.##.....",
        "#.....#.#.#####...#.#",
        "#.###.#.#...#..#.##..",
        "#.###.#.##..#..#.....",
        "#.###.#.#.##.#..#.#..",
        "#.....#........##.##.",
        "#######.####.#..#.#..",
    };
    const std::vector<std::string> figureI4{
        "#######.#.#.#",
        "#.....#.###.#",
        "#.###.#..##.#",
        "#.###.#..####",
        "#.###.#.###..",
        "#.....#.#...#",
        "#######..####",
        ".........##..",
        "##.#....#...#",
        ".##.#.#.#.#.#",
        "###..#######.",
        "...#.#....##.",
        "###.#..##.###",
    };

    bool matches(const qr::Symbol& symbol, const std::vector<std::string>& rows) {
        for (int r = 0; r < symbol.size; ++r) {
            for (int c = 0; c < symbol.size; ++c) {
                if (symbol.dark(r, c) != (rows[static_cast<std::size_t>(r)][static_cast<std::size_t>(c)] == '#')) {
                    return false;
                }
            }
        }
        return true;
    }

    std::vector<std::uint8_t> bytes(std::initializer_list<int> values) {
        std::vector<std::uint8_t> out;
        for (const int v : values) {
            out.push_back(static_cast<std::uint8_t>(v));
        }
        return out;
    }

}  // namespace

TEST_CASE("qr: block structures agree with the capacity tables") {
    for (int version = 1; version <= 40; ++version) {
        for (int level = 0; level < 4; ++level) {
            const auto b = qr::blocks(version, false, static_cast<qr::Level>(level));
            REQUIRE(b);
            CHECK(b->totalCodewords() == totalCodewords[static_cast<std::size_t>(version - 1)]);
            CHECK(b->dataCodewords() == dataCodewords[static_cast<std::size_t>(version - 1)][static_cast<std::size_t>(level)]);
            // A second group's blocks hold one more data codeword.
            CHECK((b->count2 == 0 || b->data2 == b->data1 + 1));
        }
    }
    // Micro QR (Tables 1 and 9): total codewords 5, 10, 17, 24.
    const std::array<int, 4> microTotals{5, 10, 17, 24};
    const std::array<int, 4> microLevels{1, 2, 2, 3};
    for (int version = 1; version <= 4; ++version) {
        for (int level = 0; level < 4; ++level) {
            const auto b = qr::blocks(version, true, static_cast<qr::Level>(level));
            CHECK(b.has_value() == (level < microLevels[static_cast<std::size_t>(version - 1)]));
            if (b) {
                CHECK(b->totalCodewords() == microTotals[static_cast<std::size_t>(version - 1)]);
            }
        }
    }
}

TEST_CASE("qr: function patterns leave the data modules of Table 1") {
    for (int version = 1; version <= 40; ++version) {
        CHECK(qr::dataModules(version, false) == dataModules[static_cast<std::size_t>(version - 1)]);
        const auto centres = qr::alignmentCentres(version);
        if (version > 1) {
            // The last alignment pattern sits as far in as the finders' centres.
            CHECK(centres.back() == qr::symbolSize(version, false) - 7);
        }
    }
    const std::array<int, 4> microModules{36, 80, 132, 192};
    for (int version = 1; version <= 4; ++version) {
        CHECK(qr::dataModules(version, true) == microModules[static_cast<std::size_t>(version - 1)]);
    }
}

TEST_CASE("qr: generator polynomials, and format and version information") {
    // Table A.1, as powers of alpha after the leading x^n.
    const auto check = [](int degree, std::initializer_list<int> exponents) {
        const auto g = qr::generatorPolynomial(degree);
        REQUIRE(g.size() == static_cast<std::size_t>(degree) + 1);
        CHECK(g[0] == 1);
        std::size_t i = 1;
        for (const int e : exponents) {
            CHECK(g[i++] == alpha(e));
        }
    };
    check(2, {25, 1});
    check(5, {113, 164, 166, 119, 10});
    check(7, {87, 229, 146, 149, 238, 102, 21});
    check(10, {251, 67, 46, 61, 118, 70, 64, 94, 32, 45});

    // Table C.1.
    CHECK(qr::formatInformation(1, false, qr::Level::M, 0) == 0x5412);
    CHECK(qr::formatInformation(1, false, qr::Level::M, 5) == 0x40CE);
    CHECK(qr::formatInformation(1, false, qr::Level::L, 7) == 0x6976);
    CHECK(qr::formatInformation(1, false, qr::Level::H, 0) == 0x1689);
    CHECK(qr::formatInformation(1, false, qr::Level::Q, 7) == 0x2BED);
    CHECK(qr::formatInformation(1, true, qr::Level::L, 3) == 0x4B1C);  // symbol number 0
    CHECK(qr::formatInformation(4, true, qr::Level::Q, 3) == 0x3BBA);  // symbol number 7

    // Table D.1.
    CHECK(qr::versionInformation(7) == 0x07C94);
    CHECK(qr::versionInformation(21) == 0x15683);
    CHECK(qr::versionInformation(40) == 0x28C69);
}

TEST_CASE("qr: the worked examples of Annex I") {
    // A version 1-M symbol, its mask pattern 010.
    const auto symbol = qr::encode("01234567", qr::Level::M, false);
    REQUIRE(symbol);
    CHECK(symbol->version == 1);
    CHECK(symbol->size == 21);
    CHECK((symbol->dataCodewords == bytes({0x10, 0x20, 0x0C, 0x56, 0x61, 0x80, 0xEC, 0x11, 0xEC, 0x11, 0xEC, 0x11, 0xEC, 0x11, 0xEC, 0x11})));
    const auto ec = std::vector<std::uint8_t>(symbol->codewords.begin() + 16, symbol->codewords.end());
    CHECK((ec == bytes({0xA5, 0x24, 0xD4, 0xC1, 0xED, 0x36, 0xC7, 0x87, 0x2C, 0x55})));
    // Annex I says mask 010 is chosen, but Table 11 scores 000 lower (297
    // points to 397: fewer in every feature), so the encoder chooses 000.
    // With 010 asked for, the symbol is Figure I.2's.
    CHECK(symbol->mask == 0);
    const auto figure = qr::encode("01234567", qr::Level::M, false, 2);
    REQUIRE(figure);
    CHECK(matches(*figure, figureI2));

    // A version M2-L symbol, its mask pattern 01.
    const auto micro = qr::encode("01234567", qr::Level::L, true);
    REQUIRE(micro);
    CHECK(micro->version == 2);
    CHECK(micro->size == 13);
    CHECK((micro->codewords == bytes({0x40, 0x18, 0xAC, 0xC3, 0x00, 0x86, 0x0D, 0x22, 0xAE, 0x30})));
    CHECK(micro->mask == 1);
    CHECK(matches(*micro, figureI4));
}

TEST_CASE("qr: versions and modes are chosen by the data") {
    // 41 digits fill version 1-L; one more needs version 2.
    CHECK(qr::encode(std::string(41, '7'), qr::Level::L, false)->version == 1);
    CHECK(qr::encode(std::string(42, '7'), qr::Level::L, false)->version == 2);
    // 25 alphanumeric characters fill version 1-L; 17 bytes do.
    CHECK(qr::encode(std::string(25, 'A'), qr::Level::L, false)->version == 1);
    CHECK(qr::encode(std::string(26, 'A'), qr::Level::L, false)->version == 2);
    CHECK(qr::encode(std::string(17, 'a'), qr::Level::L, false)->version == 1);
    CHECK(qr::encode(std::string(18, 'a'), qr::Level::L, false)->version == 2);
    // Version 40-L holds 2 953 bytes, and no more.
    CHECK(qr::encode(std::string(2953, 'a'), qr::Level::L, false)->version == 40);
    CHECK(!qr::encode(std::string(2954, 'a'), qr::Level::L, false));

    // Micro QR: 5 digits fit M1; byte mode needs M3; H is made at Q.
    CHECK(qr::encode("12345", qr::Level::L, true)->version == 1);
    CHECK(qr::encode("123456", qr::Level::L, true)->version == 2);
    CHECK(qr::encode("abc", qr::Level::L, true)->version == 3);
    const auto high = qr::encode("1", qr::Level::H, true);
    REQUIRE(high);
    CHECK(high->version == 4);
    CHECK(high->level == qr::Level::Q);
    CHECK(!qr::encode(std::string(16, 'a'), qr::Level::L, true));
}
