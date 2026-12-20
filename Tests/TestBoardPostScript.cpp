/// @file
/// Boards plotted as PostScript.
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "QiCad/Board.hpp"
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

TEST_CASE("board postscript: a DSC page for each copper layer by default") {
    const qicad::Board board = fullBoard();
    const auto data = board.postScriptData({}, nullptr);
    REQUIRE(data.has_value());
    const std::string ps = text(*data);
    CHECK(ps.starts_with("%!PS-Adobe-3.0\n"));
    CHECK(ps.ends_with("%%EOF\n"));
    CHECK(ps.find("%%Pages: " + std::to_string(board.copperLayerCount()) + "\n") != std::string::npos);
    CHECK(count(ps, "%%Page: ") == board.copperLayerCount());
    CHECK(count(ps, "showpage\n") == board.copperLayerCount());
    CHECK(ps.find("(F.Cu) show") != std::string::npos);
    // Circles, such as vias' rings, are drawn exactly.
    CHECK(ps.find(" arcn\n") != std::string::npos);
}

TEST_CASE("board postscript: layer groups make the pages, titled by their primary layer") {
    const qicad::Board board = fullBoard();
    qicad::Environment environment;
    environment.stylesheet.edit().pcb.drawing.layers.push_back({{std::string("F.Cu"), std::string("B.Cu")}, 1});
    const auto data = board.postScriptData(environment, nullptr);
    REQUIRE(data.has_value());
    const std::string ps = text(*data);
    CHECK(count(ps, "%%Page: ") == 1);
    CHECK(ps.find("(B.Cu) show") != std::string::npos);
}

TEST_CASE("board postscript: exportPostScript writes postScriptData") {
    const qicad::Board board = fullBoard();
    const auto data = board.postScriptData({}, nullptr);
    REQUIRE(data.has_value());
    const auto path = std::filesystem::temp_directory_path() / "qicad_board_postscript_test.ps";
    REQUIRE(board.exportPostScript(path, {}, nullptr).has_value());
    std::ifstream in(path, std::ios::binary);
    const std::vector<std::uint8_t> written{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    in.close();
    CHECK((written == *data));
    std::filesystem::remove(path);
}
