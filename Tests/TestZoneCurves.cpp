/// @file
/// Zones and polygons whose outlines have Bézier curves: written as lines with the curves in the board's embedded
/// metadata, and read back as curves while the lines are still theirs.
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include <nlohmann/json.hpp>

#include "Detail/EmbeddedData.hpp"
#include "Detail/QiCadMetadata.hpp"
#include "Detail/ZoneCurves.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Board/ShapeItem.hpp"
#include "QiCad/Board/ZoneItem.hpp"
#include "QiCad/Geometry/Arc.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Bezier.hpp"
#include "TestFramework.hpp"

using qicad::Point2d;
using qicad::geo::Bezier2d;
using qicad::geo::BRep2d;
using qicad::geo::Line2d;

namespace {

    const std::string uuid = "a0000000-0000-4000-8000-000000000001";

    std::string file(const std::string& body) {
        return "(kicad_pcb (version 20260206) (generator \"test\") (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal))\n" + body + ")";
    }

    qicad::Board parsed(const std::string& text) {
        auto board = qicad::Board::parse(text);
        REQUIRE(board);
        return std::move(*board);
    }

    std::string written(const qicad::Board& board, double maxError = 0.005) {
        qicad::WriteOptions options;
        options.maxError = maxError;
        auto text = board.serialize(options);
        REQUIRE(text);
        return *text;
    }

    const qicad::board::ZoneItem& zoneOf(const qicad::Board& board) {
        for (const auto& item : board.items()) {
            if (const auto* zone = qicad::getIf<qicad::board::ZoneItem>(&item)) {
                return *zone;
            }
        }
        throw std::runtime_error("no zone");
    }

    BRep2d outline(std::vector<BRep2d::Edge> edges) {
        BRep2d out;
        out.loops.emplace_back().edges = std::move(edges);
        return out;
    }

    /// A board of one zone with the outlines `shapes`.
    qicad::Board boardWith(const std::vector<BRep2d>& shapes) {
        auto board = parsed(file("(zone (net \"GND\") (layer \"F.Cu\") (uuid \"" + uuid + "\") (polygon (pts (xy 0 0) (xy 1 0) (xy 1 1))))"));
        qicad::board::ZoneItem zone = zoneOf(board);
        zone.polygons.clear();
        for (const auto& shape : shapes) {
            zone.polygons.push_back({.shape = shape, .extra = {}});
        }
        REQUIRE_OK(board.transaction("Edit", [&](auto& m) { return m.replaceItem(board.itemIds().front(), zone); }));
        return board;
    }

    const Bezier2d top{{0, 10}, {3.3, 14.1}, {7, 6}, {10, 10}};
    const Bezier2d last{{10, 0}, {8, -3}, {2, 3.25}, {0, 0}};

    /// Up, over a curve, down, and back along another that closes it.
    BRep2d curved() { return outline({Line2d{{0, 0}, {0, 10}}, top, Line2d{{10, 10}, {10, 0}}, last}); }

    std::size_t curvesIn(const qicad::Board& board) {
        std::size_t count = 0;
        for (const auto& polygon : zoneOf(board).polygons) {
            for (const auto& loop : polygon.shape.loops) {
                count += static_cast<std::size_t>(std::ranges::count_if(loop.edges, [](const auto& edge) { return std::holds_alternative<Bezier2d>(edge); }));
            }
        }
        return count;
    }

    /// The metadata file in the board `text`, as its embedded files hold it; empty if there is none.
    std::string metadata(const std::string& text) {
        const auto at = text.find("(name \"qicad_metadata.json\")");
        if (at == std::string::npos) {
            return {};
        }
        qicad::EmbeddedFile file;
        const auto bar = text.find('|', at);
        qicad::StringList chunks;
        for (std::size_t from = text.find_first_not_of(" \t\n", bar + 1); text[from] != '|';) {
            const auto to = text.find_first_of(" \t\n|", from);
            chunks.push_back(text.substr(from, to - from));
            from = text.find_first_not_of(" \t\n", to);
        }
        file.data = chunks;
        const auto sum = text.find("(checksum \"", at) + 11;
        file.checksum = text.substr(sum, text.find('"', sum) - sum);
        const auto contents = qicad::detail::embeddedContents(file);
        REQUIRE_OK(contents);
        return contents->bytes;
    }

    /// The text of `(embedded_files ...)` holding `json` as the metadata file.
    std::string embedding(const std::string& json) {
        const auto file = qicad::detail::embeddedFile("qicad_metadata.json", qicad::EmbeddedFileType::Other, json);
        std::string text = "(embedded_files (file (name \"" + file.name + "\") (type other) (data |";
        for (const auto& chunk : *file.data) {
            text += chunk + " ";
        }
        return text + "|) (checksum \"" + *file.checksum + "\")))";
    }

    /// The board `text` with its metadata `json` instead.
    std::string withMetadata(std::string text, const std::string& json) {
        const auto at = text.find("(embedded_files");
        REQUIRE(at != std::string::npos);
        return text.substr(0, at) + embedding(json) + ")";
    }

    std::string replaced(std::string text, const std::string& what, const std::string& with) {
        const auto at = text.find(what);
        REQUIRE(at != std::string::npos);
        return text.replace(at, what.size(), with);
    }

    /// The `n`th `(xy X Y)` of `text`.
    std::string vertex(const std::string& text, std::size_t n) {
        std::size_t at = text.find("(xy ");
        for (; n > 0; --n) {
            at = text.find("(xy ", at + 1);
        }
        REQUIRE(at != std::string::npos);
        return text.substr(at, text.find(')', at) + 1 - at);
    }

}  // namespace

TEST_CASE("zone curves: are written as lines with the curves beside them, and read back") {
    const auto board = boardWith({curved()});
    for (const double maxError : {0.001, 0.005, 1.0}) {
        const std::string text = written(board, maxError);
        CHECK(text.find("(bezier") == std::string::npos);
        const auto read = parsed(text);
        CHECK(zoneOf(read).polygons == zoneOf(board).polygons);
        CHECK(read.embeddedFiles().empty());
        CHECK_EQ(written(read, maxError), text);
    }
    const std::string bytes = metadata(written(board));
    // A length at which every version of KiCad makes the same checksum of it.
    CHECK_EQ(bytes.size() % 16, 0U);
    const auto json = nlohmann::json::parse(bytes);
    CHECK_EQ(json.size(), 1U);
    const auto& curves = json.at("zone_curves").at(uuid);
    REQUIRE(curves.size() == 2U);
    CHECK(curves[0] == nlohmann::json::parse(R"({"side_index": 1, "point_0_x": 0, "point_0_y": 10, "point_1_x": 3.3, "point_1_y": 14.1,
                                                 "point_2_x": 7, "point_2_y": 6, "point_3_x": 10, "point_3_y": 10})"));
    CHECK(curves[1].at("side_index") > 2);
    // A zone without any has no metadata.
    CHECK(written(boardWith({outline({Line2d{{0, 0}, {5, 0}}, Line2d{{5, 0}, {5, 5}}, Line2d{{5, 5}, {0, 0}}})})).find("qicad_metadata") == std::string::npos);
}

TEST_CASE("zone curves: are found among arcs, and in cutouts") {
    using qicad::geo::Angled;
    const qicad::geo::Arc2d arc{{5, 0}, 5, Angled::degrees(180), Angled::degrees(180)};
    const BRep2d outer = outline({arc, Line2d{{10, 0}, {10, 10}}, Bezier2d{{10, 10}, {7, 14}, {3, 6}, {0, 10}}, Line2d{{0, 10}, {0, 0}}});
    const BRep2d hole = outline({Bezier2d{{4, 4}, {4, 5}, {5, 6}, {6, 6}}, Bezier2d{{6, 6}, {6, 5}, {5, 4}, {4, 4}}});
    const auto board = boardWith({outer, hole});
    const auto read = parsed(written(board));
    CHECK_EQ(curvesIn(read), 3U);
    CHECK(zoneOf(read).polygons[1] == zoneOf(board).polygons[1]);
    REQUIRE(zoneOf(read).polygons[0].shape.loops.at(0).edges.size() == 4U);
    CHECK(zoneOf(read).polygons[0].shape.loops[0].edges[2] == outer.loops[0].edges[2]);
}

TEST_CASE("zone curves: are dropped when the vertices are no longer theirs") {
    const std::string text = written(boardWith({curved()}));
    REQUIRE(curvesIn(parsed(text)) == 2U);
    const std::string middle = vertex(text, 5);
    const auto check = [](const std::string& edited, std::size_t left) {
        const auto read = parsed(edited);
        CHECK_EQ(curvesIn(read), left);
        CHECK(read.embeddedFiles().empty());
        // What was dropped is not written again.
        CHECK_EQ(curvesIn(parsed(written(read))), left);
        if (left == 0) {
            CHECK(written(read).find("qicad_metadata") == std::string::npos);
        }
    };
    // One moved leaves the other curve; one taken away or added moves those after it on too.
    check(replaced(text, middle, "(xy 1 12)"), 1);
    check(replaced(text, middle, ""), 0);
    check(replaced(text, middle, middle + " " + middle), 0);
    check(replaced(text, "(xy 0 10)", "(xy 0 10.001)"), 1);
    // By a rounding is not moved.
    check(replaced(text, "(xy 0 10)", "(xy 0 10.000001)"), 2);
    // A curve of the least lines there can be is not taken for a line.
    const Bezier2d slight{{0, 10}, {3, 10.5}, {7, 10.5}, {10, 10}};
    const std::string coarse = written(boardWith({outline({Line2d{{0, 0}, {0, 10}}, slight, Line2d{{10, 10}, {0, 0}}})}), 1.0);
    check(coarse, 1);
    check(replaced(coarse, vertex(coarse, 2), ""), 0);
}

TEST_CASE("zone curves: are read without the vertex that closes the outline") {
    // As KiCad writes one, whose outlines close themselves.
    std::string text = written(boardWith({curved(), curved()}));
    for (std::size_t at = text.find("(xy 0 0)"); at != std::string::npos; at = text.find("(xy 0 0)", at + 1)) {
        at = text.find("(xy 0 0)", at + 1);
        REQUIRE(at != std::string::npos);
        text.erase(at, 8);
    }
    const auto read = parsed(text);
    CHECK_EQ(curvesIn(read), 4U);
    CHECK(zoneOf(read).polygons[0].shape == curved());
    CHECK(zoneOf(read).polygons[1].shape == curved());
}

TEST_CASE("zone curves: what is not one is dropped") {
    const std::string text = written(boardWith({curved()}));
    const std::string json = metadata(text);
    const auto left = [&](const std::string& what, const std::string& with) { return curvesIn(parsed(withMetadata(text, replaced(json, what, with)))); };
    CHECK_EQ(left("\"side_index\":1,", "\"side_index\": 1 ,"), 2U);
    for (const std::string side : {"-1", "2", "1.5", "\"1\"", "null", "99999999", "18446744073709551615"}) {
        CHECK_EQ(left("\"side_index\":1,", "\"side_index\":" + side + ","), 1U);
    }
    CHECK_EQ(left("\"point_1_x\":3.3", "\"point_1_x\":3.4"), 1U);
    CHECK_EQ(left("\"point_1_x\":3.3", "\"point_1_x\":\"3.3\""), 1U);
    CHECK_EQ(left("\"point_1_x\":3.3", "\"other\":3.3"), 1U);
    CHECK_EQ(left(uuid, "a0000000-0000-4000-8000-000000000009"), 0U);
    for (const std::string& all : {std::string("{}"), std::string("{\"zone_curves\":[]}"), "{\"zone_curves\":{\"" + uuid + "\":3}}", "{\"zone_curves\":{\"" + uuid + "\":[3,{}]}}"}) {
        CHECK_EQ(curvesIn(parsed(withMetadata(text, all))), 0U);
    }
}

TEST_CASE("zone curves: whatever else the metadata and the embedded files hold is kept") {
    const std::string text = written(boardWith({curved()}));
    const auto root = nlohmann::json::parse(metadata(text));
    auto more = root;
    more["later"] = {{"a", 1}};
    more["zone_settings"][uuid] = {{"thermal_spoke_count", 3}, {"further_hatch_gaps", {2.5}}};
    const std::string other = "(file (name \"f.ttf\") (type font) (data |AAAA|) (checksum \"ABCD\"))";
    std::string held = replaced(withMetadata(text, more.dump()), "(embedded_files ", "(embedded_files " + other + " ");
    const auto read = parsed(held);
    CHECK_EQ(curvesIn(read), 2U);
    CHECK(zoneOf(read).fill->thermalSpokeCount == 3);
    CHECK_EQ(read.embeddedFiles().size(), 2U);
    const std::string again = written(read);
    CHECK(nlohmann::json::parse(metadata(again)) == more);
    CHECK(again.find("f.ttf") != std::string::npos);
    CHECK_EQ(curvesIn(parsed(again)), 2U);
    // One that cannot be read is left alone, until there are curves to hold.
    const auto broken = parsed(withMetadata(text, "not json"));
    CHECK_EQ(curvesIn(broken), 0U);
    CHECK_EQ(broken.embeddedFiles().size(), 1U);
    CHECK_EQ(metadata(written(broken)), std::string("not json"));
}

TEST_CASE("zone curves: an embedded file made here is read back, whatever its size") {
    for (const std::size_t size : {std::size_t{1}, std::size_t{300}, std::size_t{128 * 1024}, std::size_t{300'000}}) {
        std::string bytes(size, 'x');
        for (std::size_t i = 0; i < size; ++i) {
            bytes[i] = static_cast<char>(i * 31 % 251);
        }
        const auto read = qicad::detail::embeddedContents(qicad::detail::embeddedFile("f", qicad::EmbeddedFileType::Other, bytes));
        REQUIRE_OK(read);
        CHECK(read->bytes == bytes);
    }
}

TEST_CASE("zone curves: a footprint's are written as lines wherever it is") {
    for (const std::string at : {"0 0", "20 30 90"}) {
        auto board = parsed(file("(footprint \"P\" (layer \"F.Cu\") (at " + at + ") (zone (layer \"F.Cu\") (polygon (pts (xy 0 0) (xy 1 0) (xy 1 1)))))"));
        auto footprint = qicad::get<qicad::board::FootprintInstanceItem>(board.items().front());
        qicad::get<qicad::board::ZoneItem>(footprint.footprint.items.front()).polygons.front().shape = curved();
        REQUIRE_OK(board.transaction("Edit", [&](auto& m) { return m.replaceItem(board.itemIds().front(), footprint); }));
        const auto read = parsed(written(board));
        const auto& zone = qicad::get<qicad::board::ZoneItem>(qicad::get<qicad::board::FootprintInstanceItem>(read.items().front()).footprint.items.front());
        CHECK(zone.polygons.front().shape.loops.front().edges.size() > 10);
        CHECK(std::abs(zone.polygons.front().shape.signedArea() - curved().signedArea()) < 0.1);
    }
}

namespace {

    /// A board of one graphic polygon with the outline `shape`.
    qicad::Board boardWithPolygon(const BRep2d& shape) {
        auto board = parsed(file("(gr_poly (pts (xy 0 0) (xy 1 0) (xy 1 1)) (stroke (width 0) (type solid)) (fill yes) (layer \"F.Cu\") (uuid \"" + uuid + "\"))"));
        auto polygon = qicad::get<qicad::board::ShapeItem>(board.items().front());
        polygon.shape = shape;
        REQUIRE_OK(board.transaction("Edit", [&](auto& m) { return m.replaceItem(board.itemIds().front(), polygon); }));
        return board;
    }

    const BRep2d& polygonOf(const qicad::Board& board) {
        return std::get<BRep2d>(qicad::get<qicad::board::ShapeItem>(board.items().front()).shape);
    }

    std::size_t polygonCurvesIn(const qicad::Board& board) {
        const auto& edges = polygonOf(board).loops.at(0).edges;
        return static_cast<std::size_t>(std::ranges::count_if(edges, [](const auto& edge) { return std::holds_alternative<Bezier2d>(edge); }));
    }

}  // namespace

TEST_CASE("polygon curves: are written as lines with the curves beside them, and read back") {
    const auto board = boardWithPolygon(curved());
    for (const double maxError : {0.001, 0.005, 1.0}) {
        const std::string text = written(board, maxError);
        const auto read = parsed(text);
        CHECK(polygonOf(read) == curved());
        CHECK(read.embeddedFiles().empty());
        CHECK_EQ(written(read, maxError), text);
    }
    const auto json = nlohmann::json::parse(metadata(written(board)));
    CHECK_EQ(json.size(), 1U);
    CHECK_EQ(json.at("polygon_curves").at(uuid).size(), 2U);
    const auto plain = boardWithPolygon(outline({Line2d{{0, 0}, {5, 0}}, Line2d{{5, 0}, {5, 5}}, Line2d{{5, 5}, {0, 0}}}));
    CHECK(written(plain).find("qicad_metadata") == std::string::npos);
}

TEST_CASE("polygon curves: are dropped when the vertices are no longer theirs") {
    const std::string text = written(boardWithPolygon(curved()));
    const auto edited = parsed(replaced(text, vertex(text, 5), "(xy 1 12)"));
    CHECK_EQ(polygonCurvesIn(edited), 1U);
    CHECK_EQ(polygonCurvesIn(parsed(written(edited))), 1U);
    // Without the vertex that closes it, as another program may write it.
    const auto closing = text.rfind("(xy 0 0)");
    REQUIRE(closing != text.find("(xy 0 0)"));
    CHECK(polygonOf(parsed(std::string(text).erase(closing, 8))) == curved());
}

TEST_CASE("polygon curves: are kept beside a zone's") {
    const auto zone = boardWith({curved()});
    auto both = boardWithPolygon(curved());
    auto other = zoneOf(zone);
    other.uuid() = qicad::Uuid("a0000000-0000-4000-8000-000000000002");
    REQUIRE_OK(both.transaction("Add", [&](auto& m) { m.addItem(other); }));
    const auto read = parsed(written(both));
    CHECK_EQ(polygonCurvesIn(read), 2U);
    CHECK_EQ(curvesIn(read), 2U);
}

TEST_CASE("polygon curves: a footprint's are written as lines") {
    auto board = parsed(file("(footprint \"P\" (layer \"F.Cu\") (at 20 30 90) (fp_poly (pts (xy 0 0) (xy 1 0) (xy 1 1)) (fill yes) (layer \"F.Cu\")))"));
    auto footprint = qicad::get<qicad::board::FootprintInstanceItem>(board.items().front());
    qicad::get<qicad::board::ShapeItem>(footprint.footprint.items.front()).shape = curved();
    REQUIRE_OK(board.transaction("Edit", [&](auto& m) { return m.replaceItem(board.itemIds().front(), footprint); }));
    const auto read = parsed(written(board));
    const auto& polygon = qicad::get<qicad::board::ShapeItem>(qicad::get<qicad::board::FootprintInstanceItem>(read.items().front()).footprint.items.front());
    const auto& shape = std::get<BRep2d>(polygon.shape);
    CHECK(shape.loops.front().edges.size() > 10);
    CHECK(std::abs(shape.signedArea() - curved().signedArea()) < 0.1);
}
