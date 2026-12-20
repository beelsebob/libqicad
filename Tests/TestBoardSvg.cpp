/// @file
/// Boards plotted as SVG.
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Stylesheet.hpp"
#include "TestFramework.hpp"

namespace {

    qicad::Board fullBoard() {
        auto board = qicad::Board::read(std::filesystem::path(QICAD_TEST_DATA_DIR) / "full.kicad_pcb");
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
    const qicad::Board board = fullBoard();
    const auto front = board.svgData({}, nullptr, 0);
    REQUIRE(front.has_value());
    const std::string svg = text(*front);
    CHECK(svg.starts_with("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<svg "));
    CHECK(svg.ends_with("</svg>\n"));
    CHECK(svg.find("viewBox=\"0 0 842.0000 595.0000\"") != std::string::npos);
    CHECK(svg.find("<title>F.Cu</title>") != std::string::npos);
    CHECK(svg.find(">F.Cu</text>") != std::string::npos);
    // Circles, such as vias' rings, are drawn exactly.
    CHECK(svg.find(" A ") != std::string::npos);
    const auto back = board.svgData({}, nullptr, 1);
    REQUIRE(back.has_value());
    CHECK(text(*back).find(">B.Cu</text>") != std::string::npos);
}

TEST_CASE("board svg: pages past the last are refused") {
    const qicad::Board board = fullBoard();
    const auto past = board.svgData({}, nullptr, board.copperLayerCount());
    REQUIRE(!past.has_value());
    CHECK(past.error().code == qicad::ErrorCode::InvalidArgument);
}

TEST_CASE("board svg: footprint popups as titles") {
    const qicad::Board board = fullBoard();
    std::size_t footprints = 0;
    for ([[maybe_unused]] const auto& footprint : board.items<qicad::board::ItemType::FootprintInstance>()) {
        ++footprints;
    }
    const auto data = board.svgData({}, nullptr, 0, qicad::FootprintPopupStyleFrontAndBack);
    REQUIRE(data.has_value());
    CHECK(count(text(*data), "pointer-events=\"all\"><title>") == footprints);
    const auto none = board.svgData({}, nullptr, 0);
    REQUIRE(none.has_value());
    CHECK(count(text(*none), "pointer-events=\"all\"") == 0);
}

TEST_CASE("board svg: exportSvg writes svgData") {
    const qicad::Board board = fullBoard();
    const auto data = board.svgData({}, nullptr, 1);
    REQUIRE(data.has_value());
    const auto path = std::filesystem::temp_directory_path() / "qicad_board_svg_test.svg";
    REQUIRE(board.exportSvg(path, {}, nullptr, 1).has_value());
    std::ifstream in(path, std::ios::binary);
    const std::vector<std::uint8_t> written{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    in.close();
    CHECK((written == *data));
    std::filesystem::remove(path);
}
