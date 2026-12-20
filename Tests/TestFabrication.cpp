/// @file
/// Gerber and drill files.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Excellon.hpp"
#include "QiCad/Geometry/Arc.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/Circle.hpp"
#include "QiCad/Geometry/Line.hpp"
#include "QiCad/Geometry/RoundBox.hpp"
#include "QiCad/Gerber.hpp"
#include "QiCad/Json.hpp"
#include "QiCad/Project.hpp"
#include "TestFramework.hpp"

namespace fs = std::filesystem;
using qicad::geo::BRep2d;

namespace {

    const qicad::Environment environment;

    bool has(const std::string& haystack, const std::string& needle) {
        return haystack.find(needle) != std::string::npos;
    }

    std::size_t count(const std::string& haystack, const std::string& needle) {
        std::size_t n = 0;
        for (std::size_t at = haystack.find(needle); at != std::string::npos; at = haystack.find(needle, at + needle.size())) {
            ++n;
        }
        return n;
    }

    std::string slurp(const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

    /// A four-layer board: a track, a through via, a blind via, and a
    /// footprint with an SMD pad, a plated oval-drilled pad and a mounting
    /// hole.
    qicad::Board fabricationBoard(const std::string& extra = "") {
        auto parsed = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (4 \"In1.Cu\" signal) (6 \"In2.Cu\" signal) (2 \"B.Cu\" signal)\n"
            "    (1 \"F.Mask\" user) (3 \"B.Mask\" user) (13 \"F.Paste\" user) (5 \"F.SilkS\" user) (25 \"Edge.Cuts\" user) (35 \"F.Fab\" user))\n"
            "  (setup (pad_to_mask_clearance 0.05))\n"
            "  (net 0 \"\") (net 1 \"GND\")\n"
            "  (segment (start 1 5) (end 4 5) (width 0.25) (layer \"F.Cu\") (net \"GND\"))\n"
            "  (via (at 10 10) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))\n"
            "  (via blind (at 30 10) (size 0.45) (drill 0.2) (layers \"F.Cu\" \"In1.Cu\") (net \"GND\"))\n"
            "  (footprint \"L:F\" (layer \"F.Cu\") (at 20 10)\n"
            "    (property \"Reference\" \"R1\" (at 0 -3) (layer \"F.SilkS\") (effects (font (size 1 1))))\n"
            "    (pad \"1\" smd rect (at 0 0) (size 1 2) (layers \"F.Cu\" \"F.Paste\" \"F.Mask\") (net \"GND\"))\n"
            "    (pad \"2\" thru_hole oval (at 3 0) (size 1.5 2.5) (drill oval 0.8 1.6) (layers \"*.Cu\" \"*.Mask\"))\n"
            "    (pad \"\" np_thru_hole circle (at 6 0) (size 1.2 1.2) (drill 1.2) (layers \"*.Cu\" \"*.Mask\")))\n" +
            extra + ")");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsed.error().message);
            return qicad::Board{};
        }
        return std::move(*parsed);
    }

    qicad::board::GerberOptions gerberOptions() {
        qicad::board::GerberOptions options;
        options.baseName = "board";
        options.precision = 6;
        options.creationDate = std::chrono::system_clock::time_point{};
        return options;
    }

    qicad::board::DrillOptions drillOptions() {
        qicad::board::DrillOptions options;
        options.baseName = "board";
        options.units = qicad::board::DrillOptions::Units::Millimetres;
        options.creationDate = std::chrono::system_clock::time_point{};
        return options;
    }

    fs::path scratch(const std::string& name) {
        const fs::path directory = fs::temp_directory_path() / ("qicad_fabrication_" + name);
        fs::remove_all(directory);
        return directory;
    }

}  // namespace

// --- gerber::Writer -------------------------------------------------------------------

TEST_CASE("gerber writer: header, apertures, flashes and strokes") {
    qicad::gerber::Writer writer({.integerDigits = 4, .decimals = 5, .x2 = true});
    writer.fileAttribute({".FileFunction", {"Copper", "L1", "Top"}});
    const int round = writer.aperture({qicad::gerber::Aperture::Shape::Circle, {0.25, 0.25}, {{".AperFunction", {"Conductor"}}}});
    CHECK(round == 10);
    CHECK(writer.aperture({qicad::gerber::Aperture::Shape::Circle, {0.25, 0.25}, {{".AperFunction", {"Conductor"}}}}) == 10);
    const int square = writer.aperture({qicad::gerber::Aperture::Shape::Rectangle, {1, 2}});
    CHECK(square == 11);
    writer.setObjectAttributes({{".N", {"GND"}}});
    writer.line(round, qicad::geo::Line2d{{0, 0}, {1.5, -2}});
    writer.flash(square, {3, 4});
    writer.setObjectAttributes({});
    writer.arc(round, qicad::geo::Arc2d{{0, 0}, 1, qicad::Angled::degrees(0), qicad::Angled::degrees(90)});
    const std::string out = writer.finish();
    CHECK(out.starts_with("%TF.FileFunction,Copper,L1,Top*%\n"));
    CHECK(has(out, "%FSLAX45Y45*%\n%MOMM*%\n"));
    CHECK(has(out, "%TA.AperFunction,Conductor*%\n%ADD10C,0.25*%\n"));
    // The rectangle has no function: the attribute is deleted before it.
    CHECK(has(out, "%TD.AperFunction*%\n%ADD11R,1X2*%\n"));
    CHECK(has(out, "%TO.N,GND*%\nD10*\nX0Y0D02*\nG01*\nX150000Y-200000D01*\n"));
    CHECK(has(out, "D11*\nX300000Y400000D03*\n"));
    CHECK(has(out, "%TD.N*%\n"));
    // Counterclockwise, from (1, 0) to (0, 1), the centre (-1, 0) from the start.
    CHECK(has(out, "X100000Y0D02*\nG03*\nX0Y100000I-100000J0D01*\n"));
    CHECK(out.ends_with("M02*\n"));
}

TEST_CASE("gerber writer: X1 attributes are comments, and values are escaped") {
    qicad::gerber::Writer writer({.integerDigits = 4, .decimals = 6, .x2 = false});
    writer.fileAttribute({".Part", {"a,b*c%d"}});
    const std::string out = writer.finish();
    CHECK(has(out, "G04 #@! TF.Part,a\\u002Cb\\u002Ac\\u0025d*\n"));
    CHECK(!has(out, "%TF"));
}

TEST_CASE("gerber writer: a region's holes are cut in to make one contour") {
    BRep2d square;
    square.loops.push_back(BRep2d::Loop{
        {qicad::geo::Line2d{{0, 0}, {10, 0}}, qicad::geo::Line2d{{10, 0}, {10, 10}}, qicad::geo::Line2d{{10, 10}, {0, 10}},
         qicad::geo::Line2d{{0, 10}, {0, 0}}}});
    const BRep2d ring = square.subtracted(qicad::geo::Circle2d{{5, 5}, 2}.brep());
    REQUIRE(ring.loops.size() == 2);
    qicad::gerber::Writer writer({.integerDigits = 4, .decimals = 6, .x2 = true});
    writer.region(ring);
    const std::string out = writer.finish();
    CHECK(count(out, "G36*") == 1);
    CHECK(count(out, "G37*") == 1);
    // The square's left side is split at (0, 5), and the cut-in runs from
    // there to the hole's leftmost point, (3, 5), round the hole and back.
    CHECK(has(out, "X0Y10000000D01*\nX0Y5000000D01*\nX3000000Y5000000D01*\nG02*\n"));
    CHECK(has(out, "G01*\nX0Y5000000D01*\nX0Y0D01*\nG37*\n"));
    // The hole stays a circle, turned clockwise.
    CHECK(has(out, "G02*"));
    CHECK(!has(out, "G03*"));
}

TEST_CASE("gerber writer: a region's contour ends exactly where it starts") {
    // The last side ends a hair off the start, which rounds to another digit.
    BRep2d shape;
    shape.loops.push_back(BRep2d::Loop{{qicad::geo::Line2d{{0, 0}, {10, 0}}, qicad::geo::Line2d{{10, 0}, {10, 10}},
                                        qicad::geo::Line2d{{10, 10}, {0, 10}}, qicad::geo::Line2d{{0, 10}, {0, 0.0000008}}}});
    qicad::gerber::Writer writer({.integerDigits = 4, .decimals = 6, .x2 = true});
    writer.region(shape);
    const std::string out = writer.finish();
    CHECK(has(out, "X0Y0D01*\nG37*\n"));
    CHECK(!has(out, "X0Y-1D01*"));
}

TEST_CASE("gerber writer: a region of nested islands is one contour each outer loop") {
    BRep2d shape = qicad::geo::Circle2d{{0, 0}, 5}.brep().subtracted(qicad::geo::Circle2d{{0, 0}, 3}.brep());
    shape = shape.united(qicad::geo::Circle2d{{0, 0}, 1}.brep());
    qicad::gerber::Writer writer;
    writer.region(shape);
    const std::string out = writer.finish();
    CHECK(count(out, "G36*") == 2);
}

// --- excellon::Writer ------------------------------------------------------------------

TEST_CASE("excellon writer: coordinates in each zero format") {
    using qicad::excellon::Units;
    using qicad::excellon::Writer;
    using qicad::excellon::ZeroFormat;
    CHECK(Writer::number(12.5, Units::Millimetres, ZeroFormat::Decimal) == "12.5");
    CHECK(Writer::number(-3, Units::Millimetres, ZeroFormat::Decimal) == "-3.0");
    CHECK(Writer::number(12.5, Units::Millimetres, ZeroFormat::Keep) == "012500");
    CHECK(Writer::number(12.5, Units::Millimetres, ZeroFormat::SuppressLeading) == "12500");
    CHECK(Writer::number(12.5, Units::Millimetres, ZeroFormat::SuppressTrailing) == "0125");
    CHECK(Writer::number(-0.01, Units::Millimetres, ZeroFormat::SuppressLeading) == "-10");
    CHECK(Writer::number(0, Units::Millimetres, ZeroFormat::SuppressLeading) == "0");
    CHECK(Writer::number(25.4, Units::Inches, ZeroFormat::Decimal) == "1.0");
    CHECK(Writer::number(25.4, Units::Inches, ZeroFormat::Keep) == "010000");
    CHECK(Writer::number(10, Units::Inches, ZeroFormat::Decimal) == "0.3937");
}

TEST_CASE("excellon writer: header, tools, hits and slots") {
    qicad::excellon::Writer writer(
        {.units = qicad::excellon::Units::Millimetres,
         .zeros = qicad::excellon::ZeroFormat::Decimal,
         .slots = qicad::excellon::SlotMode::Alternate,
         .minimalHeader = false,
         .generator = "qicad test",
         .creationDate = "2026-01-01T00:00:00+00:00",
         .headerAttributes = {"TF.FileFunction,Plated,1,2,PTH"}});
    const int t1 = writer.addTool({0.3, {"TA.AperFunction,ViaDrill"}});
    const int t2 = writer.addTool({0.8});
    writer.hit(t1, {1, -2});
    writer.hit(t1, {3, -4});
    writer.slot(t2, {5, -6}, {5, -7});
    const std::string out = writer.finish();
    CHECK(
        out.starts_with("M48\n; Drill file written by qicad test on 2026-01-01T00:00:00+00:00\n; Coordinates: absolute, millimetres, 3:3, decimal point\n"));
    CHECK(has(out, "; #@! TF.FileFunction,Plated,1,2,PTH\nFMAT,2\nMETRIC\n; #@! TA.AperFunction,ViaDrill\nT1C0.300\n; #@! TD\nT2C0.800\n%\nG90\nG05\n"));
    CHECK(has(out, "T1\nX1.0Y-2.0\nX3.0Y-4.0\nT2\nX5.0Y-6.0G85X5.0Y-7.0\nM30\n"));

    qicad::excellon::Writer routed(
        {.units = qicad::excellon::Units::Inches,
         .zeros = qicad::excellon::ZeroFormat::SuppressLeading,
         .slots = qicad::excellon::SlotMode::Route,
         .minimalHeader = true});
    routed.slot(routed.addTool({0.8}), {0, 0}, {25.4, 0});
    const std::string route = routed.finish();
    CHECK(route.starts_with("M48\nINCH,TZ\nT1C0.0315\n%\n"));
    CHECK(has(route, "G00X0Y0\nM15\nG01X10000Y0\nM16\nG05\n"));
    CHECK(!has(route, "FMAT"));
}

// --- Board::gerberData ------------------------------------------------------------------

TEST_CASE("board gerber: non-component pads are conductors unless their property says") {
    const auto plotted = [](std::string_view layer, std::string_view property) {
        const auto b = qicad::Board::parse(std::format(
            R"((kicad_pcb (version 20261031) (layers (0 "F.Cu" signal) (4 "In1.Cu" signal) (6 "In2.Cu" signal) (2 "B.Cu" signal))
              (footprint "L:F" (layer "F.Cu") (transform (translate 5 5) (rotate 0) (scale 1 1)) (pad "1" non_component circle (at 0 0) (size 1 1) {} (layers "{}")))))",
            property, layer));
        REQUIRE_OK(b);
        const auto out = b->gerberData(std::string(layer), environment, nullptr, gerberOptions());
        REQUIRE_OK(out);
        const std::size_t start = out->find("%TA.AperFunction,");
        return start == std::string::npos ? std::string() : out->substr(start + 17, out->find('*', start) - start - 17);
    };
    CHECK_EQ(plotted("F.Cu", ""), "Conductor");
    CHECK_EQ(plotted("In1.Cu", ""), "Conductor");
    CHECK_EQ(plotted("F.Cu", "(property pad_prop_testpoint)"), "TestPad");
    CHECK_EQ(plotted("In1.Cu", "(property pad_prop_testpoint)"), "Conductor");
    CHECK_EQ(plotted("F.Cu", "(property pad_prop_bga)"), "BGAPad,CuDef");
    CHECK_EQ(plotted("In1.Cu", "(property pad_prop_bga)"), "Conductor");
    CHECK_EQ(plotted("In1.Cu", "(property pad_prop_heatsink)"), "HeatsinkPad");
}

TEST_CASE("board gerber: copper, flipped upward, with netlist attributes") {
    const qicad::Board board = fabricationBoard();
    const auto copper = board.gerberData("F.Cu", environment, nullptr, gerberOptions());
    REQUIRE(copper.has_value());
    const std::string& out = *copper;
    CHECK(has(out, "%TF.GenerationSoftware,qicad,qicad,"));
    CHECK(has(out, "%TF.CreationDate,1970-01-01T00:00:00+00:00*%"));
    CHECK(has(out, "%TF.FileFunction,Copper,L1,Top*%"));
    CHECK(has(out, "%TF.FilePolarity,Positive*%"));
    CHECK(has(out, "%FSLAX46Y46*%"));
    // The track, by a round aperture of its width.
    CHECK(has(out, "%TA.AperFunction,Conductor*%\n%ADD"));
    CHECK(has(out, "C,0.25*%"));
    CHECK(has(out, "X1000000Y-5000000D02*\nG01*\nX4000000Y-5000000D01*\n"));
    // The via, flashed.
    CHECK(has(out, "%TA.AperFunction,ViaPad*%"));
    CHECK(has(out, "C,0.6*%"));
    CHECK(has(out, "X10000000Y-10000000D03*"));
    // The SMD pad, flashed with its pad and component.
    CHECK(has(out, "%TA.AperFunction,SMDPad,CuDef*%"));
    CHECK(has(out, "R,1X2*%"));
    CHECK(has(out, "%TO.P,R1,1*%"));
    CHECK(has(out, "%TO.C,R1*%"));
    CHECK(has(out, "X20000000Y-10000000D03*"));
    // The plated pad's land, whole: an obround, flashed, not drilled.
    CHECK(has(out, "%TA.AperFunction,ComponentPad*%"));
    CHECK(has(out, "O,1.5X2.5*%"));
    CHECK(has(out, "X23000000Y-10000000D03*"));
    // The mounting hole, its drill covering its land, has no copper.
    CHECK(!has(out, "X26000000Y-10000000D03*"));
    CHECK(!has(out, "G36*"));

    const auto inner = board.gerberData("In2.Cu", environment, nullptr, gerberOptions());
    REQUIRE(inner.has_value());
    CHECK(has(*inner, "%TF.FileFunction,Copper,L3,Inr*%"));
    // The blind via ends at In1.Cu.
    CHECK(!has(*inner, "X30000000Y-10000000D03*"));
}

TEST_CASE("board gerber: lands are plotted as copperShapes() leaves them undrilled") {
    // A via, a slotted pad, and a castellated pad: its offset moves its land, so the hole is on the edge.
    const qicad::Board board = fabricationBoard(
        "  (footprint \"L:C\" (layer \"F.Cu\") (at 40 10)\n"
        "    (pad \"1\" thru_hole rect (at 0 0) (size 2 3) (drill 0.5 (offset 1 0)) (layers \"*.Cu\")))\n");
    const auto plotted = board.gerberData("F.Cu", environment, nullptr, gerberOptions());
    REQUIRE(plotted.has_value());
    struct Land {
        std::size_t item;
        std::optional<std::size_t> child;
        std::string aperture;
        BRep2d shape;  ///< What the aperture covers where it is flashed.
        std::string flash;
    };
    const auto& items = board.items();
    const auto padOf = [&](std::size_t item, const std::string& number) {
        const auto& children = qicad::get<qicad::board::FootprintInstanceItem>(items.at(item)).footprint.items;
        return static_cast<std::size_t>(std::ranges::find_if(children, [&](const auto& child) {
            const auto* pad = qicad::getIf<qicad::board::PadItem>(&child);
            return pad && pad->number == number;
        }) - children.begin());
    };
    const std::vector<Land> lands = {
        {1, {}, "C,0.6*%", qicad::geo::Circle2d{{10, 10}, 0.3}.brep(), "X10000000Y-10000000D03*"},
        {3, padOf(3, "2"), "O,1.5X2.5*%", qicad::geo::RoundBox2d{{{22.25, 8.75}, {23.75, 11.25}}, 0.75}.brep(), "X23000000Y-10000000D03*"},
        {4, padOf(4, "1"), "R,2X3*%", qicad::geo::Box2d{{40, 8.5}, {42, 11.5}}.brep(), "X41000000Y-10000000D03*"},
    };
    for (const Land& land : lands) {
        CHECK(has(*plotted, land.aperture));
        CHECK(has(*plotted, land.flash));
        const auto shapes = board.copperShapes(items.at(land.item), "F.Cu", environment, qicad::board::LandHoles::Undrilled);
        REQUIRE_OK(shapes);
        const auto found = std::ranges::find(*shapes, land.child, &qicad::board::CopperShape::child);
        REQUIRE(found != shapes->end());
        CHECK(std::abs(found->shape.subtracted(land.shape).signedArea()) < 1e-9);
        CHECK(std::abs(land.shape.subtracted(found->shape).signedArea()) < 1e-9);
    }
}

TEST_CASE("board gerber: without netlist attributes or X2") {
    const qicad::Board board = fabricationBoard();
    auto options = gerberOptions();
    options.netlistAttributes = false;
    options.x2 = false;
    const auto copper = board.gerberData("F.Cu", environment, nullptr, options);
    REQUIRE(copper.has_value());
    CHECK(!has(*copper, "AperFunction"));
    CHECK(!has(*copper, "TO."));
    CHECK(has(*copper, "G04 #@! TF.FileFunction,Copper,L1,Top*"));
    CHECK(!has(*copper, "%TF"));
}

TEST_CASE("board gerber: mask openings are grown by their margins") {
    const qicad::Board board = fabricationBoard();
    const auto mask = board.gerberData("F.Mask", environment, nullptr, gerberOptions());
    REQUIRE(mask.has_value());
    const std::string& out = *mask;
    CHECK(has(out, "%TF.FileFunction,Soldermask,Top*%"));
    CHECK(has(out, "%TF.FilePolarity,Negative*%"));
    // The via, not tented, and the mounting hole, each grown by 0.05.
    CHECK(has(out, "C,0.7*%"));
    CHECK(has(out, "X10000000Y-10000000D03*"));
    CHECK(has(out, "C,1.3*%"));
    // The obround grows into a larger obround.
    CHECK(has(out, "O,1.6X2.6*%"));
    // The rectangle's grown corners are round: a region.
    CHECK(count(out, "G36*") == 1);
    CHECK(!has(out, "AperFunction"));

    // A mask web heals openings nearer than it into one region.
    const qicad::Board webbed = [] {
        auto parsed = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (1 \"F.Mask\" user))\n"
            "  (setup (pad_to_mask_clearance 0) (solder_mask_min_width 0.5))\n"
            "  (footprint \"L:F\" (layer \"F.Cu\") (at 0 0)\n"
            "    (pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\" \"F.Mask\"))\n"
            "    (pad \"2\" smd rect (at 1.3 0) (size 1 1) (layers \"F.Cu\" \"F.Mask\"))))");
        REQUIRE(parsed.has_value());
        return std::move(*parsed);
    }();
    const auto healed = webbed.gerberData("F.Mask", environment, nullptr, gerberOptions());
    REQUIRE(healed.has_value());
    CHECK(count(*healed, "G36*") == 1);
    CHECK(!has(*healed, "D03*"));
}

TEST_CASE("board gerber: paste, silkscreen clipping and references") {
    const qicad::Board board = fabricationBoard("  (gr_rect (start 19 9) (end 21 11) (stroke (width 0.1) (type solid)) (fill yes) (layer \"F.SilkS\"))\n");
    const auto paste = board.gerberData("F.Paste", environment, nullptr, gerberOptions());
    REQUIRE(paste.has_value());
    CHECK(has(*paste, "%TF.FileFunction,Paste,Top*%"));
    CHECK(has(*paste, "R,1X2*%"));
    CHECK(!has(*paste, "X23000000"));

    auto options = gerberOptions();
    const auto silk = board.gerberData("F.SilkS", environment, nullptr, options);
    REQUIRE(silk.has_value());
    const std::size_t withReference = count(*silk, "G36*");
    CHECK(withReference > 1);
    options.plotReferences = false;
    const auto unreferenced = board.gerberData("F.SilkS", environment, nullptr, options);
    REQUIRE(unreferenced.has_value());
    CHECK(count(*unreferenced, "G36*") == 1);
    // Clipped by the mask, the rectangle has the SMD pad's opening, which
    // reaches past it above and below, cut from it: two pieces are left.
    options.subtractMaskFromSilk = true;
    const auto clipped = board.gerberData("F.SilkS", environment, nullptr, options);
    REQUIRE(clipped.has_value());
    CHECK(count(*clipped, "G36*") == 2);
    CHECK(*clipped != *unreferenced);
}

TEST_CASE("board gerber: common layers, origin and errors") {
    const qicad::Board board = fabricationBoard("  (gr_line (start 0 0) (end 40 0) (stroke (width 0.1) (type solid)) (layer \"Edge.Cuts\"))\n");
    auto options = gerberOptions();
    options.commonLayers = {"Edge.Cuts"};
    const auto copper = board.gerberData("F.Cu", environment, nullptr, options);
    REQUIRE(copper.has_value());
    CHECK(has(*copper, "%TF.FileFunction,Copper,L1,Top*%"));
    // The edge is drawn along its centreline, so a profile can be traced.
    CHECK(has(*copper, "C,0.1*%"));
    CHECK(has(*copper, "X0Y0D02*"));
    CHECK(has(*copper, "X40000000Y0D01*"));
    CHECK(!has(*copper, "G36*"));

    const auto edge = board.gerberData("Edge.Cuts", environment, nullptr, gerberOptions());
    REQUIRE(edge.has_value());
    CHECK(has(*edge, "%TF.FileFunction,Profile,NP*%"));

    options = gerberOptions();
    options.precision = 7;
    const auto refused = board.gerberData("F.Cu", environment, nullptr, options);
    REQUIRE(!refused.has_value());
    CHECK(refused.error().code == qicad::ErrorCode::InvalidArgument);
    const auto missing = board.gerberData("In7.Cu", environment, nullptr, gerberOptions());
    REQUIRE(!missing.has_value());
    CHECK(missing.error().code == qicad::ErrorCode::InvalidArgument);
}

TEST_CASE("board gerber: an outline with tiny gaps is drawn as one closed path") {
    // Drawn out of order, one reversed, with a 5 um gap between two of them.
    const qicad::Board board = fabricationBoard(
        "  (gr_line (start 10 0) (end 10 10) (stroke (width 0.05) (type solid)) (layer \"Edge.Cuts\"))\n"
        "  (gr_line (start 0 10) (end 0 0) (stroke (width 0.05) (type solid)) (layer \"Edge.Cuts\"))\n"
        "  (gr_line (start 0 0) (end 10 0) (stroke (width 0.05) (type solid)) (layer \"Edge.Cuts\"))\n"
        "  (gr_line (start 0.005 10) (end 10 10) (stroke (width 0.05) (type solid)) (layer \"Edge.Cuts\"))\n");
    const auto edge = board.gerberData("Edge.Cuts", environment, nullptr, gerberOptions());
    REQUIRE(edge.has_value());
    std::size_t moves = 0;
    for (std::size_t at = edge->find("D02*"); at != std::string::npos; at = edge->find("D02*", at + 1)) {
        ++moves;
    }
    CHECK(moves == 1);
    CHECK(!has(*edge, "G36*"));
    // The gap is bridged.
    CHECK(has(*edge, "X5000Y-10000000D01*\nX0Y-10000000D01*"));
}

TEST_CASE("board gerber: an unfilled poly is drawn with its closing side") {
    const qicad::Board board = fabricationBoard(
        "  (gr_poly (pts (xy 0 0) (xy 4 0) (xy 4 2) (xy 0 2)) (stroke (width 0.1) (type solid)) (fill no) (layer \"F.SilkS\"))\n");
    auto options = gerberOptions();
    options.plotReferences = false;
    const auto silk = board.gerberData("F.SilkS", environment, nullptr, options);
    REQUIRE(silk.has_value());
    CHECK(has(*silk, "X0Y0D02*"));
    CHECK(has(*silk, "X0Y-2000000D01*\nX0Y0D01*"));
}

TEST_CASE("board gerber: the outline's draws are marked as the profile") {
    const qicad::Board board = fabricationBoard("  (gr_line (start 0 0) (end 40 0) (stroke (width 0.1) (type solid)) (layer \"Edge.Cuts\"))\n");
    const auto edge = board.gerberData("Edge.Cuts", environment, nullptr, gerberOptions());
    REQUIRE(edge.has_value());
    CHECK(has(*edge, "%TA.AperFunction,Profile*%"));
}

TEST_CASE("board gerber: fab layers sketch pads and cross out DNP footprints") {
    const std::string dnp =
        "  (footprint \"L:G\" (layer \"F.Cu\") (at 50 10) (attr smd dnp)\n"
        "    (pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\")))\n";
    const qicad::Board board = fabricationBoard(dnp);
    auto options = gerberOptions();
    const auto plain = board.gerberData("F.Fab", environment, nullptr, options);
    REQUIRE(plain.has_value());
    CHECK(has(*plain, "%TF.FileFunction,AssemblyDrawing,Top*%"));
    // Crossed out: two diagonals through the pad's box.
    CHECK(has(*plain, "X49500000Y-9500000D02*"));
    options.crossoutDnpOnFab = false;
    options.sketchPadsOnFab = true;
    const auto sketched = board.gerberData("F.Fab", environment, nullptr, options);
    REQUIRE(sketched.has_value());
    CHECK(!has(*sketched, "X49500000Y-9500000D02*\nG01*\nX50500000Y-10500000D01*"));
    CHECK(has(*sketched, "C,0.1*%"));
    CHECK(has(*sketched, "D01*"));
}

// --- Board::exportGerbers -------------------------------------------------------------------

TEST_CASE("board gerber: the job file has the size of the outline that closes") {
    const qicad::Board board = fabricationBoard("  (gr_rect (start 0 0) (end 40 20) (stroke (width 0.1) (type solid)) (fill no) (layer \"Edge.Cuts\"))\n"
                                                  "  (gr_line (start 35 10) (end 50 10) (stroke (width 0.1) (type solid)) (layer \"Edge.Cuts\"))\n");
    REQUIRE(board.outline().faults.size() == 1);
    auto options = gerberOptions();
    options.layers = {"F.Cu"};
    const auto written = board.exportGerbers(scratch("gerber_size"), environment, nullptr, options);
    REQUIRE(written.has_value());
    const auto job = nlohmann::json::parse(slurp(written->back()));
    REQUIRE(job["GeneralSpecs"].contains("Size"));
    CHECK(std::abs(job["GeneralSpecs"]["Size"]["X"].get<double>() - 40.0) < 1e-9);
    CHECK(std::abs(job["GeneralSpecs"]["Size"]["Y"].get<double>() - 20.0) < 1e-9);
}

TEST_CASE("board gerber: a file per layer, named, and the job file") {
    const qicad::Board board = fabricationBoard();
    const fs::path directory = scratch("gerbers");
    auto options = gerberOptions();
    options.layers = {"F.Cu", "*.Mask", "In1.Cu"};
    const auto written = board.exportGerbers(directory, environment, nullptr, options);
    REQUIRE(written.has_value());
    REQUIRE(written->size() == 5);
    // Board order: copper first, by stack, then the masks.
    CHECK((*written)[0].filename() == "board-F_Cu.gtl");
    CHECK((*written)[1].filename() == "board-In1_Cu.g1");
    CHECK((*written)[2].filename() == "board-F_Mask.gts");
    CHECK((*written)[3].filename() == "board-B_Mask.gbs");
    CHECK((*written)[4].filename() == "board-job.gbrjob");
    for (const auto& path : *written) {
        CHECK(fs::exists(path));
    }
    const auto job = nlohmann::json::parse(slurp((*written)[4]));
    CHECK(job["GeneralSpecs"]["LayerNumber"] == 4);
    REQUIRE(job["FilesAttributes"].size() == 4);
    CHECK(job["FilesAttributes"][0]["Path"] == "board-F_Cu.gtl");
    CHECK(job["FilesAttributes"][0]["FileFunction"] == "Copper,L1,Top");
    CHECK(job["FilesAttributes"][2]["FilePolarity"] == "Negative");

    options.protelExtensions = false;
    options.createJobFile = false;
    options.layers = {"F.Cu"};
    const auto plain = board.exportGerbers(directory, environment, nullptr, options);
    REQUIRE(plain.has_value());
    REQUIRE(plain->size() == 1);
    CHECK(plain->front().filename() == "board-F_Cu.gbr");

    options.baseName.clear();
    const auto unnamed = board.exportGerbers(directory, environment, nullptr, options);
    REQUIRE(!unnamed.has_value());
    CHECK(unnamed.error().code == qicad::ErrorCode::InvalidArgument);
    fs::remove_all(directory);
}

TEST_CASE("board gerber: one file of several layers") {
    const qicad::Board board = fabricationBoard();
    const fs::path directory = scratch("gerber");
    auto options = gerberOptions();
    options.layers = {"F.Cu", "F.Mask"};
    REQUIRE(board.exportGerber(directory / "all.gbr", environment, nullptr, options).has_value());
    const std::string out = slurp(directory / "all.gbr");
    CHECK(has(out, "%TF.FileFunction,Copper,L1,Top*%"));
    CHECK(has(out, "C,0.7*%"));
    options.layers.clear();
    CHECK(!board.exportGerber(directory / "none.gbr", environment, nullptr, options).has_value());
    fs::remove_all(directory);
}

// --- Board::exportDrill ------------------------------------------------------------------

TEST_CASE("board drill: combined Excellon, tools ordered, slots after hits") {
    const qicad::Board board = fabricationBoard();
    const fs::path directory = scratch("drill");
    const auto written = board.exportDrill(directory, environment, drillOptions());
    REQUIRE(written.has_value());
    REQUIRE(written->size() == 2);
    CHECK((*written)[0].filename() == "board.drl");
    CHECK((*written)[1].filename() == "board-front-in1.drl");
    const std::string through = slurp((*written)[0]);
    CHECK(through.starts_with("M48\n"));
    CHECK(has(through, "; #@! TF.FileFunction,MixedPlating,1,4\n"));
    CHECK(has(through, "METRIC\n"));
    CHECK(has(through, "; #@! TA.AperFunction,ViaDrill\nT1C0.300\n"));
    CHECK(has(through, "; #@! TA.AperFunction,ComponentDrill\nT2C0.800\n"));
    CHECK(has(through, "; #@! TA.AperFunction,MechanicalDrill\nT3C1.200\n"));
    CHECK(has(through, "T1\nX10.0Y-10.0\nT3\nX26.0Y-10.0\nT2\nX23.0Y-9.6G85X23.0Y-10.4\nM30\n"));
    const std::string blind = slurp((*written)[1]);
    CHECK(has(blind, "; #@! TF.FileFunction,Plated,1,2,Blind\n"));
    CHECK(has(blind, "T1C0.200\n"));
    CHECK(has(blind, "X30.0Y-10.0\n"));
    fs::remove_all(directory);
}

TEST_CASE("board drill: separate files, inches, mirror and report") {
    const qicad::Board board = fabricationBoard();
    const fs::path directory = scratch("drill_separate");
    auto options = drillOptions();
    options.combinePlatedAndNonPlated = false;
    options.units = qicad::board::DrillOptions::Units::Inches;
    options.zeros = qicad::board::DrillOptions::ZeroFormat::Keep;
    options.mirrorY = true;
    options.ovalFormat = qicad::board::DrillOptions::OvalFormat::Route;
    options.generateReport = true;
    const auto written = board.exportDrill(directory, environment, options);
    REQUIRE(written.has_value());
    REQUIRE(written->size() == 4);
    CHECK((*written)[0].filename() == "board-PTH.drl");
    CHECK((*written)[1].filename() == "board-NPTH.drl");
    CHECK((*written)[3].filename() == "board-drill.rpt");
    const std::string plated = slurp((*written)[0]);
    CHECK(has(plated, "INCH,LZ\n"));
    CHECK(has(plated, "X003937Y003937\n"));
    CHECK(has(plated, "M15\n"));
    CHECK(!has(plated, "T3C"));
    const std::string unplated = slurp((*written)[1]);
    CHECK(has(unplated, "T1C0.0472\n"));
    const std::string report = slurp((*written)[3]);
    CHECK(has(report, "Drill report: board\n"));
    CHECK(has(report, "  3  In2.Cu\n"));
    CHECK(has(report, "File board-PTH.drl:\n"));
    CHECK(has(report, "tool 2: 0.800 mm (0.0315 in), 1 hole, 1 of them slot\n"));
    CHECK(has(report, "File board-NPTH.drl:\n  Non-plated through holes:\n    tool 1: 1.200 mm (0.0472 in), 1 hole\n    total: 1\n"));
    fs::remove_all(directory);
}

TEST_CASE("board drill: Gerber format, empty groups left out") {
    const qicad::Board board = fabricationBoard();
    const fs::path directory = scratch("drill_gerber");
    auto options = drillOptions();
    options.format = qicad::board::DrillOptions::Format::Gerber;
    const auto written = board.exportDrill(directory, environment, options);
    REQUIRE(written.has_value());
    REQUIRE(written->size() == 3);
    CHECK((*written)[0].filename() == "board-PTH-drl.gbr");
    CHECK((*written)[1].filename() == "board-NPTH-drl.gbr");
    CHECK((*written)[2].filename() == "board-front-in1-drl.gbr");
    const std::string plated = slurp((*written)[0]);
    CHECK(has(plated, "%TF.FileFunction,Plated,1,4,PTH*%"));
    CHECK(has(plated, "%TA.AperFunction,ViaDrill*%"));
    CHECK(has(plated, "X10000000Y-10000000D03*"));
    // The slot, drawn.
    CHECK(has(plated, "X23000000Y-9600000D02*\nG01*\nX23000000Y-10400000D01*"));
    CHECK(has(slurp((*written)[1]), "%TA.AperFunction,MechanicalDrill*%"));

    options.gerberPrecision = 4;
    CHECK(!board.exportDrill(directory, environment, options).has_value());
    fs::remove_all(directory);
}

TEST_CASE("board drill: backdrills have files of their own and a copy") {
    auto parsed = qicad::Board::parse(
        "(kicad_pcb (version 20260206)\n"
        "  (layers (0 \"F.Cu\" signal) (4 \"In1.Cu\" signal) (6 \"In2.Cu\" signal) (2 \"B.Cu\" signal))\n"
        "  (via (at 1 1) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (backdrill (size 0.5) (layers \"B.Cu\" \"In2.Cu\"))))");
    REQUIRE(parsed.has_value());
    const fs::path directory = scratch("drill_back");
    const auto written = parsed->exportDrill(directory, environment, drillOptions());
    REQUIRE(written.has_value());
    REQUIRE(written->size() == 3);
    CHECK((*written)[1].filename() == "board_Backdrills_Drill_4_3.drl");
    CHECK((*written)[2].filename() == "board-in2-back-backdrill.drl");
    CHECK(has(slurp((*written)[1]), "T1C0.500\n"));
    CHECK(has(slurp((*written)[0]), "T1C0.300\n"));
    fs::remove_all(directory);
}

TEST_CASE("board gerber and drill: the full board exports") {
    auto board = qicad::Board::read(fs::path(QICAD_TEST_DATA_DIR) / "full.kicad_pcb");
    REQUIRE(board.has_value());
    const fs::path directory = scratch("full");
    const auto gerbers = board->exportGerbers(directory, environment, nullptr, gerberOptions());
    REQUIRE(gerbers.has_value());
    CHECK(gerbers->size() == board->layers().size() + 1);
    for (const auto& path : *gerbers) {
        const std::string text = slurp(path);
        CHECK(path.extension() == ".gbrjob" || text.ends_with("M02*\n"));
    }
    const auto drills = board->exportDrill(directory, environment, drillOptions());
    REQUIRE(drills.has_value());
    CHECK(!drills->empty());
    fs::remove_all(directory);
}

// --- clarified conventions --------------------------------------------------------------

TEST_CASE("board gerber: paste ratio applies to each axis") {
    auto parsed = qicad::Board::parse(
        "(kicad_pcb (version 20260206)\n"
        "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (13 \"F.Paste\" user))\n"
        "  (footprint \"L:F\" (layer \"F.Cu\") (at 0 0)\n"
        "    (pad \"1\" smd rect (at 0 0) (size 1 2) (layers \"F.Cu\" \"F.Paste\") (solder_paste_margin_ratio -0.1))))");
    REQUIRE(parsed.has_value());
    const auto paste = parsed->gerberData("F.Paste", environment, nullptr, gerberOptions());
    REQUIRE(paste.has_value());
    // The documented example: a 1 × 2 mm land at -10% is a 0.8 × 1.6 mm opening.
    CHECK(has(*paste, "R,0.8X1.6*%"));
}

TEST_CASE("board gerber: files follow the fixed layer order") {
    const qicad::Board board = fabricationBoard();
    const fs::path directory = scratch("order");
    auto options = gerberOptions();
    options.createJobFile = false;
    options.protelExtensions = false;
    options.layers = {"F.Fab", "Edge.Cuts", "F.Mask", "B.Cu", "F.SilkS", "In2.Cu", "F.Cu", "F.Paste"};
    const auto written = board.exportGerbers(directory, environment, nullptr, options);
    REQUIRE(written.has_value());
    std::vector<std::string> names;
    for (const auto& path : *written) {
        names.push_back(path.filename().string());
    }
    const std::vector<std::string> expected{"board-F_Cu.gbr",    "board-In2_Cu.gbr", "board-B_Cu.gbr",      "board-F_Paste.gbr",
                                            "board-F_SilkS.gbr", "board-F_Mask.gbr", "board-Edge_Cuts.gbr", "board-F_Fab.gbr"};
    CHECK(names == expected);
    fs::remove_all(directory);
}

TEST_CASE("board gerber: a DNP cross turns with its footprint and takes the project's fab width") {
    const qicad::Board board = fabricationBoard(
        "  (footprint \"L:G\" (layer \"F.Cu\") (at 50 10 30) (attr smd dnp)\n"
        "    (pad \"1\" smd rect (at 0 0 30) (size 2 1) (layers \"F.Cu\")))\n");
    auto project = qicad::Project::parse(R"({"board": {"design_settings": {"defaults": {"fab_line_width": 0.15}}}})");
    REQUIRE(project.has_value());
    qicad::Environment withProject;
    withProject.project = &*project;
    const auto fab = board.gerberData("F.Fab", withProject, nullptr, gerberOptions());
    REQUIRE(fab.has_value());
    CHECK(has(*fab, "C,0.15*%"));
    // The diagonal from the corner (-1, -0.5) of the pad, in the footprint's axes,
    // to (1, 0.5), turned 30° one way or the other, and y turned upward.
    const auto corner = [](double sign) {
        const double angle = sign * std::numbers::pi / 6.0;
        const double x = 50.0 + (-1.0 * std::cos(angle) - -0.5 * std::sin(angle));
        const double y = 10.0 + (-1.0 * std::sin(angle) + -0.5 * std::cos(angle));
        return "X" + std::to_string(std::llround(x * 1e6)) + "Y" + std::to_string(std::llround(-y * 1e6)) + "D02*";
    };
    CHECK(has(*fab, corner(1.0)) || has(*fab, corner(-1.0)));
}

TEST_CASE("board drill: a via without a drill takes its net class's") {
    auto parsed = qicad::Board::parse(
        "(kicad_pcb (version 20260206)\n"
        "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal))\n"
        "  (net 0 \"\") (net 1 \"VCC\")\n"
        "  (via (at 1 1) (size 0.8) (drill 0) (layers \"F.Cu\" \"B.Cu\") (net \"VCC\"))\n"
        "  (via micro (at 2 1) (size 0.3) (drill 0) (layers \"F.Cu\" \"B.Cu\")))");
    REQUIRE(parsed.has_value());
    const fs::path directory = scratch("drill_fallback");
    // Without a project, the built-in drills.
    REQUIRE(parsed->exportDrill(directory, environment, drillOptions()).has_value());
    std::string out = slurp(directory / "board.drl");
    CHECK(has(out, "T1C0.100\n"));
    CHECK(has(out, "T2C0.300\n"));
    auto project = qicad::Project::parse(R"({"net_settings": {"classes": [{"name": "Default", "via_drill": 0.35, "microvia_drill": 0.15},
                                                                           {"name": "Power", "via_drill": 0.5}],
                                                               "netclass_assignments": {"VCC": ["Power"]}}})");
    REQUIRE(project.has_value());
    qicad::Environment withProject;
    withProject.project = &*project;
    REQUIRE(parsed->exportDrill(directory, withProject, drillOptions()).has_value());
    out = slurp(directory / "board.drl");
    CHECK(has(out, "T1C0.150\n"));
    CHECK(has(out, "T2C0.500\n"));
    fs::remove_all(directory);
}

TEST_CASE("board drill: the report keeps a shared file's tool numbers") {
    const qicad::Board board = fabricationBoard();
    const fs::path directory = scratch("drill_report");
    auto options = drillOptions();
    options.generateReport = true;
    REQUIRE(board.exportDrill(directory, environment, options).has_value());
    const std::string report = slurp(directory / "board-drill.rpt");
    CHECK(has(report, "File board.drl:\n"));
    CHECK(has(report, "  Non-plated through holes:\n    tool 3: 1.200 mm (0.0472 in), 1 hole\n"));
    fs::remove_all(directory);
}

TEST_CASE("board drill: pads' backdrills go with those of vias of their span") {
    auto parsed = qicad::Board::parse(
        "(kicad_pcb (version 20260206)\n"
        "  (layers (0 \"F.Cu\" signal) (4 \"In1.Cu\" signal) (6 \"In2.Cu\" signal) (2 \"B.Cu\" signal))\n"
        "  (via (at 1 1) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (backdrill (size 0.5) (layers \"B.Cu\" \"In2.Cu\")))\n"
        "  (footprint \"L:F\" (layer \"F.Cu\") (at 10 10 90)\n"
        "    (pad \"1\" thru_hole circle (at 2 0) (size 1.6 1.6) (drill 0.8) (layers \"*.Cu\") (backdrill (size 1.1) (layers \"B.Cu\" \"In2.Cu\"))\n"
        "      (tertiary_drill (size 1.2) (layers \"F.Cu\" \"In1.Cu\")))))");
    REQUIRE(parsed.has_value());
    const fs::path directory = scratch("drill_pad_back");
    const auto written = parsed->exportDrill(directory, environment, drillOptions());
    REQUIRE(written.has_value());
    const std::string back = slurp(directory / "board_Backdrills_Drill_4_3.drl");
    CHECK(has(back, "; #@! TA.AperFunction,BackDrill\nT1C0.500\n; #@! TA.AperFunction,BackDrill\nT2C1.100\n"));
    CHECK(has(back, "T1\nX1.0Y-1.0\nT2\nX10.0Y-8.0\n"));
    const std::string front = slurp(directory / "board_Backdrills_Drill_1_2.drl");
    CHECK(has(front, "T1C1.200\n"));
    // Its own hole stays in the file of through holes, the others out of it.
    const std::string through = slurp(directory / "board.drl");
    CHECK(has(through, "T2C0.800\n"));
    CHECK(!has(through, "BackDrill"));

    auto gerber = drillOptions();
    gerber.format = qicad::board::DrillOptions::Format::Gerber;
    REQUIRE(parsed->exportDrill(directory, environment, gerber).has_value());
    const std::string drawn = slurp(directory / "board_Backdrills_Drill_4_3-drl.gbr");
    CHECK(has(drawn, "%TF.FileFunction,NonPlated,3,4,Blind*%"));
    CHECK(has(drawn, "%TA.AperFunction,BackDrill*%"));
    CHECK(has(drawn, "X10000000Y-8000000D03*"));

    auto minimal = drillOptions();
    minimal.minimalHeader = true;
    REQUIRE(parsed->exportDrill(directory, environment, minimal).has_value());
    CHECK(!has(slurp(directory / "board.drl"), "#@!"));
    fs::remove_all(directory);
}
