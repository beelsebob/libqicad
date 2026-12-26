/// @file
/// Arrays of vias: groups of vias to KiCad, with what lays them out in the board's embedded metadata.
#include <string>
#include <utility>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Board/TrackItems.hpp"
#include "QiCad/Board/ViaArray.hpp"
#include "QiCad/Geometry/Arc.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Bezier.hpp"
#include "TestFramework.hpp"

using qicad::board::ViaArray;
using qicad::geo::BRep2d;
using qicad::geo::Line2d;

namespace {

    std::string via(int n, const std::string& at, const std::string& size = "0.6") {
        return "(via (at " + at + ") (size " + size + ") (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\") (uuid \"b0000000-0000-4000-8000-00000000000" +
               std::to_string(n) + "\"))\n";
    }

    qicad::Board parsed(const std::string& text) {
        auto board = qicad::Board::parse(text);
        REQUIRE(board);
        return std::move(*board);
    }

    std::string written(const qicad::Board& board) {
        auto text = board.serialize();
        REQUIRE(text);
        return *text;
    }

    const qicad::GroupItem& groupOf(const qicad::Board& board) {
        for (const auto& item : board.items()) {
            if (const auto* group = qicad::getIf<qicad::GroupItem>(&item)) {
                return *group;
            }
        }
        throw std::runtime_error("no group");
    }

    ViaArray array() {
        ViaArray out;
        BRep2d::Loop loop;
        loop.edges = {Line2d{{0, 0}, {5, 0}}, qicad::geo::Arc2d{{5, 2.5}, 2.5, qicad::geo::Angled::degrees(-90), qicad::geo::Angled::degrees(180)},
                      qicad::geo::Bezier2d{{5, 5}, {4, 6}, {1, 4}, {0, 5}}, Line2d{{0, 5}, {0, 0}}};
        out.outline.loops.push_back(loop);
        out.pattern = qicad::board::ViaArrayPattern::Hexagonal;
        out.first = {1, 1};
        out.offset = {1.25, 1.5};
        out.rotation = 30;
        out.size = 0.6;
        out.drill = 0.3;
        out.layers = qicad::board::ViaLayers{"F.Cu", "B.Cu"};
        out.net = "GND";
        return out;
    }

    /// The text of a board with an array of two vias; none of them with `empty`.
    std::string arrayed(bool empty = false) {
        auto board = parsed("(kicad_pcb (version 20260206) (generator \"test\") (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal))\n" +
                            (empty ? std::string() : via(1, "1 1") + via(2, "2.25 1")) +
                            "(group \"Via Array\" (uuid \"a0000000-0000-4000-8000-000000000001\") (members" +
                            (empty ? "" : " \"b0000000-0000-4000-8000-000000000001\" \"b0000000-0000-4000-8000-000000000002\"") + ")))");
        auto group = groupOf(board);
        group.viaArray = array();
        REQUIRE_OK(board.transaction("Edit", [&](auto& m) { return m.replaceItem(board.itemIds().back(), group); }));
        return written(board);
    }

    std::string replaced(std::string text, const std::string& what, const std::string& with) {
        const auto at = text.find(what);
        REQUIRE(at != std::string::npos);
        return text.replace(at, what.size(), with);
    }

}  // namespace

TEST_CASE("via arrays: are written as groups and read back") {
    for (const bool empty : {false, true}) {
        const std::string text = arrayed(empty);
        CHECK(text.find("qicad_metadata.json") != std::string::npos);
        const auto board = parsed(text);
        CHECK(board.embeddedFiles().empty());
        REQUIRE(groupOf(board).viaArray.has_value());
        CHECK(*groupOf(board).viaArray == array());
        CHECK_EQ(written(board), text);
    }
}

TEST_CASE("via arrays: move with their vias, and take the settings they are given") {
    const auto moved = parsed(replaced(replaced(arrayed(), "(at 1 1)", "(at 11 3)"), "(at 2.25 1)", "(at 12.25 3)"));
    REQUIRE(groupOf(moved).viaArray.has_value());
    const ViaArray& to = *groupOf(moved).viaArray;
    CHECK((to.first - qicad::Point2d{11, 3}).magnitude() < 1e-9);
    CHECK(to.outline.closed(1e-9));
    CHECK((to.outline.boundingBox().min() - qicad::Point2d{10, 2}).magnitude() < 1e-9);
    CHECK_EQ(to.offset.x(), 1.25);

    const auto bigger = parsed(replaced(replaced(arrayed(), "(size 0.6)", "(size 0.8)"), "(size 0.6)", "(size 0.8)"));
    REQUIRE(groupOf(bigger).viaArray.has_value());
    CHECK_EQ(groupOf(bigger).viaArray->size, 0.8);
}

TEST_CASE("via arrays: are groups like any other once their vias are not theirs") {
    const std::string text = arrayed();
    for (const auto& changed : {replaced(text, "(at 2.25 1)", "(at 2.5 1)"), replaced(text, "(size 0.6)", "(size 0.8)")}) {
        const auto board = parsed(changed);
        CHECK(!groupOf(board).viaArray.has_value());
        CHECK_EQ(groupOf(board).members.size(), 2U);
        CHECK(written(board).find("qicad_metadata") == std::string::npos);
    }
}
