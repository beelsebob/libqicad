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

namespace {

    /// A two-layer board with `items`, and 0.5 mm square pads by padOn().
    qicad::Board boardOf(const std::string& items) {
        auto board = qicad::Board::parse(R"((kicad_pcb (version 20260206)
            (layers (0 "F.Cu" signal) (2 "B.Cu" signal) (5 "F.SilkS" user) (25 "Edge.Cuts" user)) )" + items + ")");
        REQUIRE(board.has_value());
        return std::move(*board);
    }

    std::string padOn(const std::string& layer, double x, const std::string& net) {
        const std::string at = std::to_string(x);
        return "(footprint \"R\" (layer \"" + layer + "\") (at " + at + " 10) (pad \"1\" smd rect (at 0 0) (size 0.5 0.5) (layers \"" + layer +
               "\") (net \"" + net + "\")))\n";
    }

    const std::string ratsNestColour = "#010203";

    /// How many shapes page `page` of `board` strokes in the rats nest's colour.
    std::size_t ratsNestLines(const qicad::Board& board, std::size_t page = 0, bool drawn = true, const std::vector<std::string>& layers = {}) {
        qicad::Environment environment;
        qicad::BoardStyles& styles = environment.stylesheet.edit().pcb;
        styles.ratsNest.color = qicad::Color4f(1, 2, 3, 1.0f);
        styles.drawing.ratsNest = drawn;
        if (!layers.empty()) {
            styles.drawing.layers.push_back({{layers.begin(), layers.end()}, 0});
        }
        const auto svg = board.svgData(environment, nullptr, page);
        REQUIRE(svg.has_value());
        return count(text(*svg), "stroke=\"" + ratsNestColour + "\"");
    }

}  // namespace

TEST_CASE("board svg: a rats nest line joins each pair of pads a net leaves apart") {
    const std::string pads = padOn("F.Cu", 0, "GND") + padOn("F.Cu", 10, "GND");
    const qicad::Board apart = boardOf(pads);
    CHECK(ratsNestLines(apart) == 1);
    // On every page with copper, but on no other, nor when turned off.
    CHECK(ratsNestLines(apart, 1) == 1);
    CHECK(ratsNestLines(apart, 0, true, {"F.SilkS"}) == 0);
    CHECK(ratsNestLines(apart, 0, true, {"F.SilkS", "F.Cu"}) == 1);
    CHECK(ratsNestLines(apart, 0, false) == 0);
    // Three pads need two lines, not three.
    CHECK(ratsNestLines(boardOf(pads + padOn("F.Cu", 20, "GND"))) == 2);
    // A track between them leaves nothing to join, and one part of the way still leaves a line.
    const std::string track = R"((segment (start 0 10) (end 10 10) (width 0.2) (layer "F.Cu") (net "GND")))";
    CHECK(ratsNestLines(boardOf(pads + track)) == 0);
    const std::string stub = R"((segment (start 0 10) (end 5 10) (width 0.2) (layer "F.Cu") (net "GND")))";
    CHECK(ratsNestLines(boardOf(pads + stub)) == 1);
    // Other nets, and none, are not joined.
    CHECK(ratsNestLines(boardOf(padOn("F.Cu", 0, "GND") + padOn("F.Cu", 10, "VCC"))) == 0);
    CHECK(ratsNestLines(boardOf(padOn("F.Cu", 0, "") + padOn("F.Cu", 10, ""))) == 0);
}

TEST_CASE("board svg: the rats nest joins pads on opposite sides, with a ring where one is over the other") {
    CHECK(ratsNestLines(boardOf(padOn("F.Cu", 0, "GND") + padOn("B.Cu", 10, "GND"))) == 1);
    CHECK(ratsNestLines(boardOf(padOn("F.Cu", 5, "GND") + padOn("B.Cu", 5, "GND"))) == 1);
}
