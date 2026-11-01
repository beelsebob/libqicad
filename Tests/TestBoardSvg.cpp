#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "KiCad/Board.hpp"
#include "KiCad/Board/FootprintInstanceItem.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Stylesheet.hpp"
#include "TestFramework.hpp"

namespace {

    kicad::Board fullBoard() {
        auto board = kicad::Board::read(std::filesystem::path(KICAD_RW_TEST_DATA_DIR) / "full.kicad_pcb");
        REQUIRE(board.has_value());
        return std::move(*board);
    }

    std::string text(const std::vector<std::uint8_t>& data) {
        return {data.begin(), data.end()};
    }

    std::size_t count(const std::string& haystack, const std::string& needle) {
        std::size_t n = 0;
        for (std::size_t at = haystack.find(needle); at != std::string::npos; at = haystack.find(needle, at + needle.size())) {
            ++n;
        }
        return n;
    }

}  // namespace

TEST_CASE("board svg: one page, titled by its layer") {
    const kicad::Board board = fullBoard();
    const auto front = board.svgData({}, 0);
    REQUIRE(front.has_value());
    const std::string svg = text(*front);
    CHECK(svg.starts_with("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<svg "));
    CHECK(svg.ends_with("</svg>\n"));
    CHECK(svg.find("viewBox=\"0 0 842.0000 595.0000\"") != std::string::npos);
    CHECK(svg.find("<title>F.Cu</title>") != std::string::npos);
    CHECK(svg.find(">F.Cu</text>") != std::string::npos);
    // Circles, such as vias' rings, are drawn exactly.
    CHECK(svg.find(" A ") != std::string::npos);
    const auto back = board.svgData({}, 1);
    REQUIRE(back.has_value());
    CHECK(text(*back).find(">B.Cu</text>") != std::string::npos);
}

TEST_CASE("board svg: pages past the last are refused") {
    const kicad::Board board = fullBoard();
    const auto past = board.svgData({}, board.copperLayerCount());
    REQUIRE(!past.has_value());
    CHECK(past.error().code == kicad::ErrorCode::InvalidArgument);
}

TEST_CASE("board svg: footprint popups as titles") {
    const kicad::Board board = fullBoard();
    std::size_t footprints = 0;
    for ([[maybe_unused]] const auto& footprint : board.items<kicad::board::ItemType::FootprintInstance>()) {
        ++footprints;
    }
    const auto data = board.svgData({}, 0, kicad::FootprintPopupStyleFrontAndBack);
    REQUIRE(data.has_value());
    CHECK(count(text(*data), "pointer-events=\"all\"><title>") == footprints);
    const auto none = board.svgData({}, 0);
    REQUIRE(none.has_value());
    CHECK(count(text(*none), "pointer-events=\"all\"") == 0);
}

TEST_CASE("board svg: exportSvg writes svgData") {
    const kicad::Board board = fullBoard();
    const auto data = board.svgData({}, 1);
    REQUIRE(data.has_value());
    const auto path = std::filesystem::temp_directory_path() / "kicad_rw_board_svg_test.svg";
    REQUIRE(board.exportSvg(path, {}, 1).has_value());
    std::ifstream in(path, std::ios::binary);
    const std::vector<std::uint8_t> written{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    CHECK((written == *data));
    std::filesystem::remove(path);
}
