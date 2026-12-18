// What a board's layers are as manufactured (Board::layerShapes() and layerShape()), its outline, its
// stackup and its vias' protection.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <map>
#include <numbers>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/CustomRules.hpp"
#include "QiCad/DesignRules.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Geometry/Arc.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Circle.hpp"
#include "QiCad/Geometry/Line.hpp"
#include "QiCad/Geometry/RoundBox.hpp"
#include "TestFramework.hpp"

namespace {

    using qicad::Point2d;
    using qicad::board::ItemReference;
    using qicad::drc::OutlineCondition;
    using qicad::geo::BRep2d;
    using std::numbers::pi;

    const qicad::Environment environment;

    qicad::Board parsed(const std::string& body, const std::string& setup = "", const std::string& general = "") {
        auto board = qicad::Board::parse(
            "(kicad_pcb (version 20260206) " + general +
            "\n  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (1 \"F.Mask\" user) (3 \"B.Mask\" user) (13 \"F.Paste\" user) (5 \"F.SilkS\" user)"
            " (25 \"Edge.Cuts\" user))\n  (setup " +
            setup + ")\n  (net 0 \"\") (net 1 \"GND\")\n" + body + ")");
        if (!board) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + board.error().message);
            return qicad::Board{};
        }
        return std::move(*board);
    }

    qicad::CustomRules rulesOf(const std::string& text) {
        auto read = qicad::CustomRules::parse("(version 1)\n" + text);
        if (!read) {
            test::fail(__FILE__, __LINE__, "the rules do not parse: " + read.error().message);
            return qicad::CustomRules{};
        }
        return std::move(*read);
    }

    bool near(double a, double b, double tolerance = 1e-6) {
        return std::abs(a - b) <= tolerance;
    }

    double area(const BRep2d& shape) {
        return std::abs(shape.signedArea());
    }

    /// How much of either shape is not in the other.
    double difference(const BRep2d& a, const BRep2d& b) {
        return area(a.subtracted(b)) + area(b.subtracted(a));
    }

    BRep2d layer(const qicad::Board& board, const std::string& name, const qicad::CustomRules* rules = nullptr) {
        auto shape = board.layerShape(name, environment, rules);
        if (!shape) {
            test::fail(__FILE__, __LINE__, name + ": " + shape.error().message);
            return {};
        }
        return std::move(*shape);
    }

    /// Every item's own shapes on a layer, united.
    BRep2d itemsOn(const qicad::Board& board, const std::string& name, const qicad::CustomRules* rules = nullptr) {
        std::vector<BRep2d> shapes;
        for (const auto& item : board.items()) {
            auto parts = board.layerShapes(item, name, environment, rules);
            if (!parts) {
                test::fail(__FILE__, __LINE__, name + ": " + parts.error().message);
                continue;
            }
            for (auto& part : *parts) {
                shapes.push_back(std::move(part.shape));
            }
        }
        return BRep2d::united(shapes);
    }

    /// Area of a `width` × `height` rectangle grown by `margin`, its corners round.
    double grownRectangle(double width, double height, double margin) {
        return width * height + 2.0 * (width + height) * margin + pi * margin * margin;
    }

    double disc(double diameter) {
        return pi * diameter * diameter / 4.0;
    }

    /// A 1 × 2 mm pad of a footprint at (10, 10).
    std::string padded(const std::string& pad = "", const std::string& footprint = "", const std::string& layers = "\"F.Cu\" \"F.Mask\" \"F.Paste\"") {
        return "(footprint \"L:F\" (layer \"F.Cu\") (at 10 10) " + footprint + " (pad \"1\" smd rect (at 0 0) (size 1 2) " + pad + " (layers " + layers +
               ") (net \"GND\")))\n";
    }

    std::string via(double x, const std::string& extra = "") {
        return "(via (at " + std::to_string(x) + " 5) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") " + extra + " (net \"GND\"))\n";
    }

    // --- reading Gerber back ------------------------------------------------------------

    /// What a Gerber file of circles, axis-square rectangles and obrounds flashed, and regions, draws, in
    /// board coordinates: read from the file alone, as a board house would.
    BRep2d drawnBy(const std::string& gerber) {
        std::map<int, BRep2d> apertures;
        std::vector<BRep2d> shapes;
        std::optional<BRep2d::Loop> contour;
        Point2d at;
        int mode = 1;
        int aperture = 0;
        const auto endContour = [&] {
            if (contour && !contour->edges.empty()) {
                BRep2d region{{std::move(*contour)}};
                if (region.signedArea() < 0.0) {
                    region.loops.front() = region.loops.front().reversed();
                }
                shapes.push_back(region.simplified());
            }
            contour.emplace();
        };
        std::istringstream lines(gerber);
        for (std::string line; std::getline(lines, line);) {
            if (line.starts_with("%ADD")) {
                const std::size_t comma = line.find(',');
                char* after = nullptr;
                const double width = std::strtod(line.c_str() + comma + 1, &after);
                const double height = *after == 'X' ? std::strtod(after + 1, nullptr) : width;
                const char kind = line[comma - 1];
                const double radius = kind == 'R' ? 0.0 : std::min(width, height) / 2.0;
                REQUIRE((kind == 'C' || kind == 'R' || kind == 'O'));
                const Point2d half{width / 2.0, height / 2.0};
                apertures[std::atoi(line.c_str() + 4)] =
                    kind == 'C' ? qicad::geo::Circle2d{{}, radius}.brep() : qicad::geo::RoundBox2d{{-half, half}, radius}.brep();
            } else if (line == "G36*") {
                contour.emplace();
            } else if (line == "G37*") {
                endContour();
                contour.reset();
            } else if (line == "G01*" || line == "G02*" || line == "G03*") {
                mode = line[2] - '0';
            } else if (line.starts_with("D")) {
                aperture = std::atoi(line.c_str() + 1);
            } else if (line.starts_with("X") || line.starts_with("Y")) {
                Point2d to = at;
                Point2d offset;
                int operation = 0;
                for (const char* p = line.c_str(); *p && *p != '*';) {
                    const char field = *p;
                    char* end = nullptr;
                    const double value = static_cast<double>(std::strtoll(p + 1, &end, 10));
                    p = end;
                    if (field == 'X') {
                        to = {value / 1e6, to.y()};
                    } else if (field == 'Y') {
                        to = {to.x(), -value / 1e6};
                    } else if (field == 'I') {
                        offset = {value / 1e6, offset.y()};
                    } else if (field == 'J') {
                        offset = {offset.x(), -value / 1e6};
                    } else if (field == 'D') {
                        operation = static_cast<int>(value);
                    }
                }
                if (operation == 3) {
                    shapes.push_back(apertures.at(aperture).transformed(qicad::geo::translationMatrix(to)));
                } else if (operation == 2 && contour) {
                    endContour();
                } else if (operation == 1) {
                    REQUIRE(contour.has_value());
                    if (mode == 1) {
                        contour->edges.emplace_back(qicad::geo::Line2d{at, to});
                    } else {
                        // Clockwise in the file's frame, y up, is anticlockwise in the board's numbers.
                        const Point2d centre = at + offset;
                        const double start = std::atan2(at.y() - centre.y(), at.x() - centre.x());
                        double sweep = std::atan2(to.y() - centre.y(), to.x() - centre.x()) - start;
                        if (mode == 2 && sweep <= 1e-12) {
                            sweep += 2.0 * pi;
                        } else if (mode == 3 && sweep >= -1e-12) {
                            sweep -= 2.0 * pi;
                        }
                        contour->edges.emplace_back(qicad::geo::Arc2d{centre, offset.magnitude(), qicad::Angled::radians(start), qicad::Angled::radians(sweep)});
                    }
                }
                at = to;
            }
        }
        return BRep2d::united(shapes);
    }

    BRep2d plotted(const qicad::Board& board, const std::string& name, const qicad::CustomRules* rules = nullptr) {
        qicad::board::GerberOptions options;
        options.baseName = "board";
        options.precision = 6;
        options.rules = rules;
        const auto data = board.gerberData(name, environment, options);
        if (!data) {
            test::fail(__FILE__, __LINE__, name + ": " + data.error().message);
            return {};
        }
        return drawnBy(*data);
    }

    /// One of everything that opens a mask.
    const char* const everyOpening = R"(
        (gr_rect (start 2 20) (end 6 24) (stroke (width 0.1) (type solid)) (fill yes) (layer "F.Mask"))
        (gr_circle (center 12 22) (end 13 22) (stroke (width 0.2) (type solid)) (fill no) (layer "F.Mask"))
        (segment (start 1 5) (end 8 5) (width 0.5) (layers "F.Cu" "F.Mask") (solder_mask_margin 0.1) (net "GND"))
        (arc (start 1 8) (mid 4 9) (end 8 8) (width 0.5) (layers "F.Cu" "F.Mask") (net "GND"))
        (via (at 10 10) (size 0.6) (drill 0.3) (layers "F.Cu" "B.Cu") (net "GND"))
        (via (at 12 10) (size 0.6) (drill 0.3) (layers "F.Cu" "B.Cu") (tenting (front yes) (back no)) (net "GND"))
        (footprint "L:F" (layer "F.Cu") (at 20 10 30) (solder_mask_margin 0.08) (solder_paste_margin -0.02)
          (pad "1" smd rect (at 0 0 30) (size 1 2) (layers "F.Cu" "F.Paste" "F.Mask") (net "GND"))
          (pad "2" smd roundrect (at 1.3 0 30) (size 1 2) (roundrect_rratio 0.25) (layers "F.Cu" "F.Paste" "F.Mask"))
          (pad "3" smd oval (at 3 0 30) (size 1 2) (solder_mask_margin 0.2) (solder_paste_margin 0.04) (layers "F.Cu" "F.Paste" "F.Mask"))
          (pad "4" smd rect (at 5 0 30) (size 1 1) (layers "F.Paste" "F.Mask"))
          (pad "5" thru_hole circle (at 7 0 30) (size 1.6 1.6) (drill 0.8) (layers "*.Cu" "*.Mask"))
          (pad "" np_thru_hole circle (at 9 0) (size 1.2 1.2) (drill 1.2) (layers "*.Cu" "*.Mask"))))";

}  // namespace

// --- openings in the mask ---------------------------------------------------------------

TEST_CASE("layer shapes: a pad's opening takes its own margin, else its footprint's, else the board's") {
    const std::string board = "(pad_to_mask_clearance 0.05)";
    const std::string footprint = "(solder_mask_margin 0.1)";
    const std::string pad = "(solder_mask_margin 0.2)";
    CHECK(near(area(layer(parsed(padded()), "F.Mask")), 2.0));
    CHECK(near(area(layer(parsed(padded(), board), "F.Mask")), grownRectangle(1, 2, 0.05)));
    CHECK(near(area(layer(parsed(padded("", footprint), board), "F.Mask")), grownRectangle(1, 2, 0.1)));
    CHECK(near(area(layer(parsed(padded(pad, footprint), board), "F.Mask")), grownRectangle(1, 2, 0.2)));
    // A margin of 0 is one, and a negative one shrinks, as far as nothing.
    CHECK(near(area(layer(parsed(padded("(solder_mask_margin 0)", footprint), board), "F.Mask")), 2.0));
    CHECK(near(area(layer(parsed(padded("(solder_mask_margin -0.1)"), board), "F.Mask")), 0.8 * 1.8));
    CHECK(layer(parsed(padded("(solder_mask_margin -0.6)"), board), "F.Mask").loops.empty());
    // A pad on technical layers alone is the opening it stores.
    CHECK(near(area(layer(parsed(padded(pad, footprint, "\"F.Mask\""), board), "F.Mask")), 2.0));
    // Its copper, and the other side's mask, know nothing of it.
    CHECK(near(area(layer(parsed(padded(pad), board), "F.Cu")), 2.0));
    CHECK(layer(parsed(padded(pad), board), "B.Mask").loops.empty());
}

TEST_CASE("layer shapes: each part is an item's own, with its child and net") {
    const qicad::Board board = parsed(padded("(solder_mask_margin 0.2)") + via(3), "(pad_to_mask_clearance 0.05)");
    const auto pads = board.layerShapes(board.items()[0], "F.Mask", environment);
    REQUIRE(pads.has_value());
    REQUIRE(pads->size() == 1);
    CHECK(pads->front().child == std::optional<std::size_t>(0));
    CHECK(pads->front().net.has_value());
    CHECK(near(area(pads->front().shape), grownRectangle(1, 2, 0.2)));
    const auto vias = board.layerShapes(board.items()[1], "F.Mask", environment);
    REQUIRE(vias.has_value());
    REQUIRE(vias->size() == 1);
    CHECK(!vias->front().child.has_value());
    REQUIRE(vias->front().net.has_value());
    CHECK(vias->front().net->name == "GND");
    CHECK(near(area(vias->front().shape), disc(0.7)));

    const auto refused = board.layerShape("No.Such", environment);
    REQUIRE(!refused.has_value());
    CHECK(refused.error().code == qicad::ErrorCode::InvalidArgument);
    CHECK(!qicad::Board{}.layerShape("F.Mask", environment).has_value());
}

TEST_CASE("layer shapes: expansion rules decide every margin once there are any") {
    const std::string setup = "(pad_to_mask_clearance 0.05)";
    const qicad::Board board = parsed(padded("(solder_mask_margin 0.2)") + via(3), setup);
    const qicad::CustomRules all = rulesOf("(rule \"r\" (constraint solder_mask_expansion (opt 0.15mm)))");
    CHECK(near(area(layer(board, "F.Mask", &all)), grownRectangle(1, 2, 0.15) + disc(0.7)));
    CHECK(difference(layer(board, "F.Mask", &all), itemsOn(board, "F.Mask", &all)) < 1e-6);
    // One selecting nothing here still leaves the pad's margin out of it.
    const qicad::CustomRules others = rulesOf("(rule \"r\" (condition \"A.NetName == 'VCC'\") (constraint solder_mask_expansion (opt 0.15mm)))");
    CHECK(near(area(layer(board, "F.Mask", &others)), 2.0 + disc(0.7)));
    // Rules about something else change nothing.
    const qicad::CustomRules clearance = rulesOf("(rule \"r\" (constraint clearance (min 0.15mm)))");
    CHECK(near(area(layer(board, "F.Mask", &clearance)), grownRectangle(1, 2, 0.2) + disc(0.7)));
    // A rule reaches exposed tracks too, on the layer it names only.
    const qicad::Board track = parsed("(segment (start 0 0) (end 4 0) (width 0.5) (layers \"F.Cu\" \"F.Mask\") (solder_mask_margin 0.3) (net \"GND\"))");
    CHECK(near(area(layer(track, "F.Mask", &all)), 4.0 * 0.8 + disc(0.8)));
    const qicad::CustomRules back = rulesOf("(rule \"r\" (layer \"B.Mask\") (constraint solder_mask_expansion (opt 0.15mm)))");
    CHECK(near(area(layer(track, "F.Mask", &back)), 4.0 * 0.5 + disc(0.5)));
    for (const qicad::CustomRules* rules : {&all, &others, &back}) {
        CHECK(difference(layer(board, "F.Mask", rules), plotted(board, "F.Mask", rules)) < 1e-4);
        CHECK(difference(layer(track, "F.Mask", rules), plotted(track, "F.Mask", rules)) < 1e-4);
    }
}

TEST_CASE("layer shapes: a via opens the mask unless it is tented there") {
    const double open = disc(0.7);
    const auto openings = [&](const std::string& own, const std::string& board) {
        const qicad::Board b = parsed(via(5, own), "(pad_to_mask_clearance 0.05) " + board);
        return std::pair{near(area(layer(b, "F.Mask")), open), near(area(layer(b, "B.Mask")), open)};
    };
    const std::string front = "(tenting (front yes) (back no))";
    const std::string both = "(tenting (front yes) (back yes))";
    const std::string neither = "(tenting (front no) (back no))";
    CHECK((openings("", "") == std::pair{true, true}));
    CHECK((openings("", front) == std::pair{false, true}));
    CHECK((openings(front, "") == std::pair{false, true}));
    CHECK((openings(neither, both) == std::pair{true, true}));
    CHECK((openings(both, neither) == std::pair{false, false}));
    // Covering and plugging are not tenting.
    CHECK((openings("(covering (front yes) (back yes)) (plugging (front yes) (back yes))", "") == std::pair{true, true}));
    // One that does not reach a side does not open its mask.
    const qicad::Board blind = parsed("(via blind (at 5 5) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"In1.Cu\") (net \"GND\"))");
    CHECK(near(area(layer(blind, "F.Mask")), disc(0.6)));
    CHECK(layer(blind, "B.Mask").loops.empty());
}

TEST_CASE("layer shapes: tracks and graphics naming the mask show through it") {
    const std::string setup = "(pad_to_mask_clearance 0.05)";
    const auto track = [](const std::string& layers, const std::string& margin) {
        return "(segment (start 0 0) (end 4 0) (width 0.5) (" + layers + ") " + margin + " (net \"GND\"))";
    };
    const qicad::Board own = parsed(track("layers \"F.Cu\" \"F.Mask\"", "(solder_mask_margin 0.1)"), setup);
    CHECK(near(area(layer(own, "F.Mask")), 4.0 * 0.7 + disc(0.7)));
    CHECK(near(area(layer(own, "F.Cu")), 4.0 * 0.5 + disc(0.5)));
    CHECK(layer(own, "B.Mask").loops.empty());
    CHECK(near(area(layer(parsed(track("layers \"F.Cu\" \"F.Mask\"", ""), setup), "F.Mask")), 4.0 * 0.6 + disc(0.6)));
    // A masked one opens nothing.
    CHECK(layer(parsed(track("layer \"F.Cu\"", ""), setup), "F.Mask").loops.empty());
    // A graphic of a footprint's, as its child.
    const qicad::Board drawn = parsed(
        "(footprint \"L:F\" (layer \"F.Cu\") (at 10 10) (fp_rect (start 0 0) (end 2 1) (stroke (width 0) (type solid)) (fill yes) (layers \"F.Cu\" \"F.Mask\")"
        " (solder_mask_margin 0.1)))",
        setup);
    const auto parts = drawn.layerShapes(drawn.items()[0], "F.Mask", environment);
    REQUIRE(parts.has_value());
    REQUIRE(parts->size() == 1);
    CHECK(parts->front().child.has_value());
    CHECK(near(area(parts->front().shape), grownRectangle(2, 1, 0.1)));
}

TEST_CASE("layer shapes: only the whole layer takes out webs narrower than the least") {
    const auto pads = [](double gap, double web) {
        return parsed("(footprint \"L:F\" (layer \"F.Cu\") (at 0 0) (pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\" \"F.Mask\"))"
                      " (pad \"2\" smd rect (at " +
                          std::to_string(1.0 + gap) + " 0) (size 1 1) (layers \"F.Cu\" \"F.Mask\")))",
                      "(solder_mask_min_width " + std::to_string(web) + ")");
    };
    const qicad::Board narrow = pads(0.3, 0.5);
    const BRep2d healed = layer(narrow, "F.Mask");
    CHECK(healed.components().size() == 1);
    // The gap closed but for a dip at each end, where a disc as wide as the web resting on both corners
    // reaches in: a segment of it, its half angle asin(0.15 / 0.25).  Within what chamfered joins add.
    const double half = std::asin(0.15 / 0.25);
    const double dip = 0.25 * 0.25 * (half - std::sin(half) * std::cos(half));
    if (!near(area(healed), 2.3 - 2.0 * dip, 0.005)) {
        test::fail(__FILE__, __LINE__, "the healed mask is " + std::to_string(area(healed)) + " mm², not " + std::to_string(2.3 - 2.0 * dip));
    }
    CHECK(near(area(itemsOn(narrow, "F.Mask")), 2.0));
    // One as wide as the least stands.
    CHECK(layer(pads(0.5, 0.5), "F.Mask").components().size() == 2);
    CHECK(near(area(layer(pads(0.3, 0.0), "F.Mask")), 2.0));
}

TEST_CASE("layer shapes: the mask is the Gerber plot's, whatever its least web") {
    for (const double web : {0.0, 0.000001, 0.05, 0.1, 0.17, 0.2, 0.25, 0.31, 0.4, 0.6}) {
        const qicad::Board board = parsed(everyOpening, "(pad_to_mask_clearance 0.05) (solder_mask_min_width " + std::to_string(web) + ")");
        for (const char* const name : {"F.Mask", "B.Mask"}) {
            const BRep2d shape = layer(board, name);
            CHECK(area(shape) > 1.0);
            const double off = difference(shape, plotted(board, name));
            if (!(off < 1e-4)) {
                test::fail(__FILE__, __LINE__, std::string(name) + " with a web of " + std::to_string(web) + " is " + std::to_string(off) + " mm² off its plot");
            }
            if (web == 0.0) {
                CHECK(difference(shape, itemsOn(board, name)) < 1e-6);
            }
        }
    }
}

// --- apertures in the stencil -------------------------------------------------------------

TEST_CASE("layer shapes: paste takes its margins as the mask does") {
    const std::string setup = "(pad_to_paste_clearance -0.05)";
    CHECK(near(area(layer(parsed(padded(), setup), "F.Paste")), 0.9 * 1.9));
    CHECK(near(area(layer(parsed(padded("", "(solder_paste_margin -0.1)"), setup), "F.Paste")), 0.8 * 1.8));
    CHECK(near(area(layer(parsed(padded("(solder_paste_margin -0.2)", "(solder_paste_margin -0.1)"), setup), "F.Paste")), 0.6 * 1.6));
    // A ratio is of each side.
    CHECK(near(area(layer(parsed(padded("(solder_paste_margin 0) (solder_paste_margin_ratio -0.1)"), setup), "F.Paste")), 0.8 * 1.6));
    // Rules, in place of them all.
    const qicad::Board board = parsed(padded("(solder_paste_margin -0.2)"), setup);
    const qicad::CustomRules absolute = rulesOf("(rule \"r\" (constraint solder_paste_abs_margin (opt -0.15mm)))");
    CHECK(near(area(layer(board, "F.Paste", &absolute)), 0.7 * 1.7));
    const qicad::CustomRules relative = rulesOf("(rule \"r\" (constraint solder_paste_abs_margin (opt 0mm)) (constraint solder_paste_rel_margin (opt -0.1)))");
    CHECK(near(area(layer(board, "F.Paste", &relative)), 0.8 * 1.6));
    for (const qicad::CustomRules* rules : {static_cast<const qicad::CustomRules*>(nullptr), &absolute, &relative}) {
        CHECK(difference(layer(board, "F.Paste", rules), plotted(board, "F.Paste", rules)) < 1e-4);
    }
    const qicad::Board every = parsed(everyOpening, "(pad_to_paste_clearance_ratio -0.05)");
    CHECK(difference(layer(every, "F.Paste"), plotted(every, "F.Paste")) < 1e-4);
}

// --- in the exports -----------------------------------------------------------------------

TEST_CASE("layer shapes: STEP and glTF models open the mask and stencil as the rules say") {
    // The same board with its margins stored, and set by rules over other ones stored.
    const std::string edge = "(gr_rect (start 5 5) (end 15 15) (stroke (width 0.1) (type solid)) (fill no) (layer \"Edge.Cuts\"))\n";
    const qicad::Board stored = parsed(edge + padded("(solder_mask_margin 0.15) (solder_paste_margin -0.1)"));
    const qicad::Board ruled = parsed(edge + padded("(solder_mask_margin 0.3) (solder_paste_margin -0.2)"));
    const qicad::CustomRules mask = rulesOf("(rule \"m\" (constraint solder_mask_expansion (opt 0.15mm)))");
    const qicad::CustomRules both =
        rulesOf("(rule \"m\" (constraint solder_mask_expansion (opt 0.15mm)))\n(rule \"p\" (constraint solder_paste_abs_margin (opt -0.1mm)))");

    qicad::board::GltfOptions mesh;
    mesh.maxError = 0.01;
    mesh.meltSolder = false;
    qicad::board::StepOptions& step = mesh.model;
    step.pads = step.solderMask = step.copperFinish = step.solder = true;
    step.creationDate = std::chrono::system_clock::time_point{};
    const auto models = [&](const qicad::Board& board, const qicad::CustomRules* rules) {
        step.rules = rules;
        auto file = board.stepData(environment, step);
        auto scene = board.gltfData(environment, mesh);
        REQUIRE(file.has_value());
        REQUIRE(scene.has_value());
        return std::pair{std::move(*file), std::move(*scene)};
    };
    const auto wanted = models(stored, nullptr);
    const auto unruled = models(ruled, nullptr);
    const auto maskOnly = models(ruled, &mask);
    const auto all = models(ruled, &both);
    CHECK(unruled.first != wanted.first);
    CHECK(unruled.second != wanted.second);
    // The mask's rule alone leaves the paste as stored.
    CHECK(maskOnly.first != unruled.first);
    CHECK(maskOnly.first != wanted.first);
    CHECK(all.first == wanted.first);
    CHECK(all.second == wanted.second);
}

// --- the outline --------------------------------------------------------------------------

namespace {

    std::string edge(const std::string& shape, const std::string& prefix = "gr") {
        return "(" + prefix + "_" + shape + " (stroke (width 0.1) (type solid)) (layer \"Edge.Cuts\"))\n";
    }

}  // namespace

TEST_CASE("board outline: arcs, cutouts, and islands inside them") {
    // A 20 × 10 rectangle with one end round.
    const std::string rounded = edge("line (start 0 0) (end 20 0)") + edge("arc (start 20 0) (mid 25 5) (end 20 10)") + edge("line (start 0 10) (end 20 10)") +
                                edge("line (start 0 10) (end 0 0)");
    const double whole = 200.0 + 25.0 * pi / 2.0;
    const qicad::board::Outline plain = parsed(rounded).outline();
    CHECK(plain.faults.empty());
    CHECK(plain.region.loops.size() == 1);
    CHECK(near(area(plain.region), whole));
    CHECK(near(plain.region.boundingBox().end.x(), 25.0));

    const std::string cutout = edge("circle (center 10 5) (end 14 5)");
    const qicad::board::Outline cut = parsed(rounded + cutout).outline();
    CHECK(cut.faults.empty());
    CHECK(near(area(cut.region), whole - 16.0 * pi));
    CHECK(cut.region.windingAt({10, 5}) == 0);

    const qicad::board::Outline island = parsed(rounded + cutout + edge("rect (start 9 4) (end 11 6)")).outline();
    CHECK(island.faults.empty());
    CHECK(island.region.loops.size() == 3);
    CHECK(near(area(island.region), whole - 16.0 * pi + 4.0));
    CHECK(island.region.windingAt({10, 5}) != 0);
}

TEST_CASE("board outline: a footprint's edges are part of it") {
    const std::string threeSides = edge("line (start 0 0) (end 20 0)") + edge("line (start 20 0) (end 20 10)") + edge("line (start 20 10) (end 0 10)");
    // The fourth, turned: its own (-5, 0) to (5, 0) runs down the board's left.
    const std::string fourth = "(footprint \"L:Edge\" (layer \"F.Cu\") (at 0 5 90) " + edge("line (start -5 0) (end 5 0)", "fp") + ")";
    const qicad::board::Outline closed = parsed(threeSides + fourth).outline();
    CHECK(closed.faults.empty());
    CHECK(near(area(closed.region), 200.0));

    // And at fault, is named as its child.
    const qicad::board::Outline open = parsed(fourth).outline();
    REQUIRE(open.faults.size() == 1);
    CHECK((open.faults[0].items == std::vector{ItemReference{0, 0}}));
}

TEST_CASE("board outline: faults say what, where and of which items") {
    const qicad::board::Outline open =
        parsed(via(5) + edge("line (start 0 0) (end 20 0)") + edge("line (start 20 0) (end 20 10)") + edge("line (start 20 10) (end 1 9)")).outline();
    CHECK(open.region.loops.empty());
    REQUIRE(open.faults.size() == 1);
    CHECK(open.faults[0].condition == OutlineCondition::Open);
    CHECK((open.faults[0].items == std::vector{ItemReference{1, {}}, ItemReference{3, {}}}));
    REQUIRE(open.faults[0].places.size() == 2);
    const auto loose = [&](const Point2d& end) {
        return std::ranges::any_of(open.faults[0].places, [&](const Point2d& place) { return (place - end).magnitude() < 1e-9; });
    };
    CHECK(loose({0, 0}));
    CHECK(loose({1, 9}));

    const qicad::board::Outline crossing = parsed(edge("rect (start 0 0) (end 10 10)") + edge("rect (start 5 5) (end 15 15)")).outline();
    CHECK(crossing.region.loops.empty());
    REQUIRE(crossing.faults.size() == 1);
    CHECK(crossing.faults[0].condition == OutlineCondition::Crossing);
    CHECK(crossing.faults[0].places.size() == 1);
    CHECK(crossing.faults[0].items.size() == 2);

    const qicad::board::Outline missing = parsed(via(5)).outline();
    CHECK(missing.region.loops.empty());
    REQUIRE(missing.faults.size() == 1);
    CHECK(missing.faults[0].condition == OutlineCondition::Missing);
    CHECK(missing.faults[0].places.empty());
    CHECK(missing.faults[0].items.empty());
}

// --- the stackup and vias' protection -------------------------------------------------------

TEST_CASE("board stackup: the default adds up to the board's thickness, masks and all") {
    const auto board = [](int inner, const std::string& masks, const std::string& general) {
        std::string layers = "(0 \"F.Cu\" signal) (2 \"B.Cu\" signal) ";
        if (inner > 0) {
            layers = "(0 \"F.Cu\" signal) ";
            for (int i = 1; i <= inner; ++i) {
                layers += "(" + std::to_string(2 + 2 * i) + " \"In" + std::to_string(i) + ".Cu\" signal) ";
            }
            layers += "(2 \"B.Cu\" signal) ";
        }
        auto read = qicad::Board::parse("(kicad_pcb (version 20260206) " + general + " (layers " + layers + masks + "))");
        REQUIRE(read.has_value());
        return std::move(*read);
    };
    const std::string both = "(1 \"F.Mask\" user) (3 \"B.Mask\" user)";
    for (const int inner : {0, 2, 4}) {
        for (const std::string& masks : {std::string(), std::string("(1 \"F.Mask\" user)"), both}) {
            for (const double thickness : {1.6, 0.8}) {
                const auto stackup = board(inner, masks, thickness == 1.6 ? "" : "(general (thickness 0.8))").effectiveStackup();
                double sum = 0.0;
                for (const auto& entry : stackup.layers) {
                    REQUIRE(entry.properties.thickness.has_value());
                    sum += *entry.properties.thickness;
                    // Materials are for the caller to choose.
                    CHECK(!entry.properties.epsilonR.has_value());
                    CHECK(!entry.properties.lossTangent.has_value());
                }
                CHECK(near(sum, thickness, 1e-12));
                CHECK(stackup.layers.size() == static_cast<std::size_t>(3 + 2 * inner + (masks.empty() ? 0 : masks == both ? 2 : 1)));
            }
        }
    }
    const auto stackup = board(0, both, "").effectiveStackup();
    REQUIRE(stackup.layers.size() == 5);
    CHECK(stackup.layers.front().name == "F.Mask");
    CHECK(stackup.layers.front().type == std::optional<std::string>("Top Solder Mask"));
    CHECK(stackup.layers[1].name == "F.Cu");
    CHECK(stackup.layers[2].type == std::optional<std::string>("core"));
    CHECK(stackup.layers[3].name == "B.Cu");
    CHECK(stackup.layers.back().name == "B.Mask");
    CHECK(near(stackup.layers[2].properties.thickness.value_or(0.0), 1.51));
}

TEST_CASE("board stackup: a stored one is given as it is") {
    const qicad::Board board = parsed("", "(stackup (layer \"F.Cu\" (type \"copper\") (thickness 0.07)) (layer \"dielectric 1\" (type \"core\") (thickness 1) (epsilon_r 4.2))"
                                          " (layer \"B.Cu\" (type \"copper\") (thickness 0.07)) (copper_finish \"ENIG\"))");
    REQUIRE(board.setup().has_value());
    CHECK(board.effectiveStackup() == *board.setup()->stackup);
    CHECK(board.effectiveStackup().layers.size() == 3);
}

TEST_CASE("via protection: a via's own, else the board's, else none") {
    const auto of = [](const std::string& own, const std::string& board) {
        const qicad::Board b = parsed(via(5, own), board);
        return b.protection(qicad::get<qicad::board::ViaItem>(b.items()[0]));
    };
    CHECK((of("", "") == qicad::board::ResolvedViaProtection{}));
    const std::string everything =
        "(tenting (front yes) (back yes)) (covering (front yes) (back no)) (plugging (front no) (back yes)) (capping yes) (filling yes)";
    const qicad::board::ResolvedViaProtection all{.tentedFront = true, .tentedBack = true, .coveredFront = true, .pluggedBack = true, .filled = true, .capped = true};
    CHECK((of("", everything) == all));
    CHECK((of(everything, "") == all));
    // Its own no is no, and a side it leaves out is the board's.
    const auto mixed = of("(tenting (front no)) (capping no)", everything);
    CHECK(!mixed.tentedFront);
    CHECK(mixed.tentedBack);
    CHECK(!mixed.capped);
    CHECK(mixed.filled);
}
