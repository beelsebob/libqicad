/// @file
/// Boards drawn as PNG.
#include <cstddef>
#include <cstdlib>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Environment.hpp"
#include "TestFramework.hpp"

namespace {

    qicad::Board fullBoard() {
        auto board = qicad::Board::read(std::filesystem::path(QICAD_TEST_DATA_DIR) / "full.kicad_pcb");
        REQUIRE(board.has_value());
        return std::move(*board);
    }

    /// A big-endian 32-bit number at `at`.
    std::uint32_t bigEndian(const std::vector<std::uint8_t>& data, std::size_t at) {
        return std::uint32_t{data[at]} << 24 | std::uint32_t{data[at + 1]} << 16 | std::uint32_t{data[at + 2]} << 8 | data[at + 3];
    }

}  // namespace

TEST_CASE("board png: a PNG whose size follows the resolution") {
    const qicad::Board board = fullBoard();
    const auto low = board.pngData({}, nullptr, 0, 50);
    REQUIRE(low.has_value());
    REQUIRE(low->size() > 24);
    const std::vector<std::uint8_t> signature{0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    CHECK((std::vector<std::uint8_t>(low->begin(), low->begin() + 8) == signature));
    const auto high = board.pngData({}, nullptr, 0, 100);
    REQUIRE(high.has_value());
    // IHDR width and height, at twice the resolution, to within rounding.
    for (const std::size_t at : {std::size_t{16}, std::size_t{20}}) {
        const auto twice = static_cast<std::int64_t>(bigEndian(*high, at));
        const auto once = static_cast<std::int64_t>(bigEndian(*low, at));
        CHECK(std::abs(twice - 2 * once) <= 2);
    }
    CHECK(bigEndian(*low, 16) > 0);
}

TEST_CASE("board png: bad pages and resolutions are refused") {
    const qicad::Board board = fullBoard();
    const auto pages = board.pngData({}, nullptr, 2, 50);
    REQUIRE(!pages.has_value());
    CHECK(pages.error().code == qicad::ErrorCode::InvalidArgument);
    CHECK(board.pngData({}, nullptr, 1, 50).has_value());
    const auto resolution = board.pngData({}, nullptr, 0, 0);
    REQUIRE(!resolution.has_value());
    CHECK(resolution.error().code == qicad::ErrorCode::InvalidArgument);
}

TEST_CASE("board png: exportPng writes pngData") {
    const qicad::Board board = fullBoard();
    const auto data = board.pngData({}, nullptr, 0, 50);
    REQUIRE(data.has_value());
    const auto path = std::filesystem::temp_directory_path() / "qicad_board_png_test.png";
    REQUIRE(board.exportPng(path, {}, nullptr, 0, 50).has_value());
    std::ifstream in(path, std::ios::binary);
    const std::vector<std::uint8_t> written{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    in.close();
    CHECK((written == *data));
    std::filesystem::remove(path);
}
