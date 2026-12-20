/// @file
/// The shapes of items' copper, and of a board's copper layers.
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <string>
#include <variant>
#include <utility>
#include <vector>

#include "Detail/Barcodes.hpp"
#include "Detail/DataMatrix.hpp"
#include "Detail/DimensionText.hpp"
#include "Detail/QrCode.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Item.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Geometry/Arc.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Project.hpp"
#include "TestFramework.hpp"

using qicad::geo::BRep2d;
using qicad::geo::Box2d;

namespace {

    constexpr double pi = std::numbers::pi;

    bool near(double a, double b, double tolerance = 1e-6) {
        return std::abs(a - b) < tolerance;
    }

    bool near(const Box2d& box, double x0, double y0, double x1, double y1) {
        return near(box.start.x(), x0) && near(box.start.y(), y0) && near(box.end.x(), x1) && near(box.end.y(), y1);
    }

    const qicad::Environment environment;

    /// A board with three copper layers (front, one inner, back), a silk
    /// layer and the net GND, holding `body`.
    qicad::Board board(const std::string& body) {
        auto parsed = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (4 \"In1.Cu\" signal) (2 \"B.Cu\" signal) (5 \"F.SilkS\" user))\n"
            "  (net 0 \"\") (net 1 \"GND\")\n" +
            body + ")");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsed.error().message);
            return qicad::Board{};
        }
        return std::move(*parsed);
    }

    /// The copper of the board's only item on `layer`, which must have some.
    BRep2d copper(const qicad::Board& b, const std::string& layer, const qicad::Environment& env = environment) {
        auto shape = b.copperShape(b.items().front(), layer, env);
        if (!shape) {
            test::fail(__FILE__, __LINE__, "no copper: " + shape.error().message);
            return {};
        }
        return *shape;
    }

    /// Whether every edge of `shape` is a line or a circular arc.
    bool linesAndArcs(const BRep2d& shape) {
        for (const auto& loop : shape.loops) {
            for (const auto& edge : loop.edges) {
                if (!std::holds_alternative<qicad::geo::Line2d>(edge) && !std::holds_alternative<qicad::geo::Arc2d>(edge)) {
                    return false;
                }
            }
        }
        return true;
    }

    /// The copper area of a single pad of `pad` (a pad form's members after
    /// its type and shape) on F.Cu.
    double padArea(const std::string& pad) {
        const auto b = board("(footprint \"L:F\" (layer \"F.Cu\") (at 0 0) (pad \"1\" smd " + pad + " (at 0 0) (layers \"F.Cu\")))");
        return copper(b, "F.Cu").signedArea();
    }

}  // namespace

TEST_CASE("copper: a drill offset moves a pad's land, not its hole") {
    const auto b = board("(footprint \"L:F\" (layer \"F.Cu\") (at 10 0)\n"
                         "  (pad \"1\" thru_hole rect (at 1 0) (size 2 1) (drill 0.4 (offset 0.5 0)) (layers \"*.Cu\")))");
    const BRep2d land = copper(b, "F.Cu");
    CHECK(near(land.boundingBox(), 10.5, -0.5, 12.5, 0.5));
    CHECK(near(land.signedArea(), 2.0 - pi * 0.04));
    CHECK(near(copper(b, "B.Cu").boundingBox(), 10.5, -0.5, 12.5, 0.5));
    // The hole stays on the pad's position.
    const auto hole = b.holeShape(b.items().front(), "F.Cu");
    REQUIRE_OK(hole);
    CHECK(near(hole->boundingBox(), 10.8, -0.2, 11.2, 0.2));
}

TEST_CASE("copper: tracks are their round-ended stroke on their layer") {
    const auto segment = board("(segment (start 0 0) (end 10 0) (width 0.2) (layer \"F.Cu\") (net \"GND\"))");
    const auto shapes = segment.copperShapes(segment.items().front(), "F.Cu", environment);
    REQUIRE_OK(shapes);
    REQUIRE(shapes->size() == 1u);
    CHECK(!(*shapes)[0].child);
    CHECK((*shapes)[0].net && (*shapes)[0].net->name == "GND");
    CHECK(near((*shapes)[0].shape.signedArea(), 10 * 0.2 + pi * 0.01));
    CHECK(near((*shapes)[0].shape.boundingBox(), -0.1, -0.1, 10.1, 0.1));
    const auto elsewhere = segment.copperShapes(segment.items().front(), "B.Cu", environment);
    REQUIRE_OK(elsewhere);
    CHECK(elsewhere->empty());

    // A quarter of a circle of radius 5, its arcs kept circular.
    const auto arc = board("(arc (start 5 0) (mid 3.5355339059327378 3.5355339059327378) (end 0 5) (width 0.2) (layer \"B.Cu\") (net \"GND\"))");
    const BRep2d swept = copper(arc, "B.Cu");
    CHECK(near(swept.signedArea(), pi / 2 * 5 * 0.2 + pi * 0.01));
    CHECK(linesAndArcs(swept));
}

TEST_CASE("copper: vias are rings on the layers they span") {
    const auto through = board("(via (at 1 2) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))");
    for (const char* layer : {"F.Cu", "In1.Cu", "B.Cu"}) {
        CHECK(near(copper(through, layer).signedArea(), pi * 0.0675));
        CHECK(near(through.holeShape(through.items().front(), layer).value().signedArea(), pi * 0.0225));
    }
    CHECK(near(copper(through, "F.Cu").boundingBox(), 0.7, 1.7, 1.3, 2.3));

    const auto blind = board("(via blind (at 0 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"In1.Cu\") (net \"GND\"))");
    CHECK(near(copper(blind, "In1.Cu").signedArea(), pi * 0.0675));
    CHECK(copper(blind, "B.Cu").loops.empty());
    CHECK(blind.holeShape(blind.items().front(), "B.Cu").value().loops.empty());
}

TEST_CASE("copper: via padstacks size each layer") {
    // The top-level size is the front diameter.
    const auto fib = board("(via (at 0 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\")"
                           " (padstack (mode front_inner_back) (layer \"Inner\" (size 0.4)) (layer \"B.Cu\" (size 0.8))))");
    CHECK(near(copper(fib, "F.Cu").signedArea(), pi * 0.0675));
    CHECK(near(copper(fib, "In1.Cu").signedArea(), pi * 0.0175));
    CHECK(near(copper(fib, "B.Cu").signedArea(), pi * 0.1375));
    CHECK(near(qicad::get<qicad::board::ViaItem>(fib.items().front()).boundingBox(environment).value(), -0.4, -0.4, 0.4, 0.4));

    // A custom layer with no record takes the front diameter, which an F.Cu
    // record overrides.
    const auto custom = board("(via (at 0 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\")"
                              " (padstack (mode custom) (layer \"F.Cu\" (size 0.5)) (layer \"In1.Cu\" (size 0.4))))");
    CHECK(near(copper(custom, "F.Cu").signedArea(), pi * 0.04));
    CHECK(near(copper(custom, "In1.Cu").signedArea(), pi * 0.0175));
    CHECK(near(copper(custom, "B.Cu").signedArea(), pi * 0.04));

    // start_end_only keeps only the end lands.
    const auto ends = board("(via (at 0 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (start_end_only yes))");
    CHECK(near(copper(ends, "B.Cu").signedArea(), pi * 0.0675));
    CHECK(ends.copperShape(ends.items().front(), "In1.Cu", environment).value().loops.empty());
}

TEST_CASE("copper: remove_unused_layers drops lands nothing connects to") {
    const std::string via = "(via (at 0 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\") (remove_unused_layers yes) (keep_end_layers no)";
    const auto empty = [](const qicad::Board& b, const std::string& layer) {
        return b.copperShape(b.items().front(), layer, environment).value().loops.empty();
    };

    // Alone, it has no land anywhere.
    const auto alone = board(via + ")");
    for (const char* layer : {"F.Cu", "In1.Cu", "B.Cu"}) {
        CHECK(empty(alone, layer));
    }

    // A track on its net keeps the land on its own layer only.
    const auto routed = board(via + ")\n(segment (start 0 0) (end 5 0) (width 0.2) (layer \"In1.Cu\") (net \"GND\"))");
    CHECK(near(copper(routed, "In1.Cu").signedArea(), pi * 0.0675));
    CHECK(empty(routed, "F.Cu"));
    CHECK(empty(routed, "B.Cu"));

    // A track on another net, or none, connects nothing; but the unconnected
    // net connects to itself.
    CHECK(empty(board(via + ")\n(segment (start 0 0) (end 5 0) (width 0.2) (layer \"In1.Cu\") (net \"VCC\"))"), "In1.Cu"));
    CHECK(empty(board(via + ")\n(segment (start 0 0) (end 5 0) (width 0.2) (layer \"In1.Cu\"))"), "In1.Cu"));
    CHECK(!empty(board("(via (at 0 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (remove_unused_layers yes) (keep_end_layers no))\n"
                      "(segment (start 0 0) (end 5 0) (width 0.2) (layer \"In1.Cu\"))"),
                "In1.Cu"));

    // keep_end_layers keeps the span's ends; zone_layer_connections its listed layers.
    const auto ends = board("(via (at 0 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (remove_unused_layers yes) (keep_end_layers yes))");
    CHECK(!empty(ends, "F.Cu"));
    CHECK(!empty(ends, "B.Cu"));
    CHECK(empty(ends, "In1.Cu"));
    const auto zoned = board(via + " (zone_layer_connections \"In1.Cu\"))");
    CHECK(!empty(zoned, "In1.Cu"));
    CHECK(empty(zoned, "F.Cu"));

    // A zone alone connects nothing.
    const auto zone = board(via + ")\n(zone (net \"GND\") (layer \"F.Cu\") (uuid \"00000000-0000-0000-0000-000000000001\") (hatch edge 0.5)"
                                  " (polygon (pts (xy -5 -5) (xy 5 -5) (xy 5 5) (xy -5 5)))"
                                  " (filled_polygon (layer \"F.Cu\") (pts (xy -5 -5) (xy 5 -5) (xy 5 5) (xy -5 5))))");
    CHECK(empty(zone, "F.Cu"));

    // Another via's land connects; a track that misses it does not.
    const auto vias = board(via + ")\n(via (at 0.4 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))");
    CHECK(!empty(vias, "In1.Cu"));
    const auto missed = board(via + ")\n(segment (start 2 0) (end 5 0) (width 0.2) (layer \"F.Cu\") (net \"GND\"))");
    CHECK(empty(missed, "F.Cu"));

    // Two removable vias whose lands overlap but whose holes do not keep
    // neither; where one's hole reaches the other's land, that one stays.
    const auto removableAt = [](const std::string& x) {
        return "(via (at " + x + " 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\") (remove_unused_layers yes) (keep_end_layers no))\n";
    };
    const auto apart = board(removableAt("0") + removableAt("0.5"));
    CHECK(empty(apart, "In1.Cu"));
    const auto reaching = board(removableAt("0") + removableAt("0.4"));
    CHECK(!empty(reaching, "In1.Cu"));

    // Kept ends offer their whole land; intermediate layers of a
    // keep_end_layers or start_end_only via, and layers kept for a zone,
    // offer only the hole.
    const auto ended = [](const std::string& flags, const std::string& x = "0.5") {
        return "(via (at " + x + " 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\") " + flags + ")\n";
    };
    const auto keptEnd = board(removableAt("0") + ended("(remove_unused_layers yes) (keep_end_layers yes)"));
    CHECK(!empty(keptEnd, "F.Cu"));
    CHECK(empty(keptEnd, "In1.Cu"));
    CHECK(empty(board(removableAt("0") + ended("(remove_unused_layers yes) (keep_end_layers no) (zone_layer_connections \"In1.Cu\")")), "In1.Cu"));
    CHECK(empty(board(removableAt("0") + ended("(start_end_only yes)")), "In1.Cu"));
    CHECK(!empty(board(removableAt("0") + ended("(start_end_only yes)", "0.4")), "In1.Cu"));

    // A removable pad's hole stays centred on it whatever the drill's
    // offset: moved by it, the hole would reach this via's land.
    const auto offset = board(removableAt("0.45") +
                              "(footprint \"L:F\" (layer \"F.Cu\") (at 0 0)\n"
                              "  (pad \"1\" thru_hole circle (at 1 0) (size 1 1) (drill 0.4 (offset -0.3 0)) (layers \"*.Cu\") (net \"GND\")"
                              " (remove_unused_layers yes) (keep_end_layers no)))");
    CHECK(empty(offset, "In1.Cu"));
    const auto centred = board(removableAt("0.55") +
                               "(footprint \"L:F\" (layer \"F.Cu\") (at 0 0)\n"
                               "  (pad \"1\" thru_hole circle (at 1 0) (size 1 1) (drill 0.4) (layers \"*.Cu\") (net \"GND\")"
                               " (remove_unused_layers yes) (keep_end_layers no)))");
    CHECK(!empty(centred, "In1.Cu"));

    // A through-hole pad keeps lands where a track or another pad on its net meets it.
    const auto pads = board(
        "(footprint \"L:F\" (layer \"F.Cu\") (at 10 0)\n"
        "  (pad \"1\" thru_hole circle (at 0 0) (size 1 1) (drill 0.5) (layers \"*.Cu\") (net \"GND\") (remove_unused_layers yes) (keep_end_layers no))\n"
        "  (pad \"2\" thru_hole circle (at 3 0) (size 1 1) (drill 0.5) (layers \"*.Cu\") (net \"GND\") (remove_unused_layers yes) (keep_end_layers yes)))\n"
        "(segment (start 10 0) (end 10 5) (width 0.2) (layer \"B.Cu\") (net \"GND\"))");
    const auto shapes = [&](const std::string& layer) { return pads.copperShapes(pads.items().front(), layer, environment).value(); };
    REQUIRE(shapes("F.Cu").size() == 1u);
    CHECK(shapes("F.Cu")[0].child == 1u);
    CHECK(shapes("In1.Cu").empty());
    REQUIRE(shapes("B.Cu").size() == 2u);
}

TEST_CASE("copper: layer removal follows changes to the board") {
    const std::string via = "(via (at 0 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\") (remove_unused_layers yes) (keep_end_layers no))\n";
    const auto empty = [](const qicad::Board& b, const std::string& layer) {
        return b.copperShape(b.items().front(), layer, environment).value().loops.empty();
    };
    auto b = board(via + "(segment (start 3 0) (end 5 0) (width 0.2) (layer \"In1.Cu\") (net \"GND\"))");
    CHECK(empty(b, "In1.Cu"));

    // A track added to reach the via keeps its land, until it is undone.
    const qicad::board::Item reaching = board("(segment (start 0 0) (end 0 5) (width 0.2) (layer \"In1.Cu\") (net \"GND\"))").items().front();
    REQUIRE_OK(b.transaction("Route", [&](auto& m) { (void)m.addItem(reaching); }));
    CHECK(!empty(b, "In1.Cu"));
    CHECK(b.undo());
    CHECK(empty(b, "In1.Cu"));
    CHECK(b.redo());
    CHECK(!empty(b, "In1.Cu"));

    // A copy answers as the board does, and changing it changes only its
    // own answer.
    qicad::Board copy{b};
    CHECK(!empty(copy, "In1.Cu"));
    const qicad::ItemId added = copy.itemIds().back();
    REQUIRE_OK(copy.transaction("Unroute", [&](auto& m) { return m.removeItem(added); }));
    CHECK(empty(copy, "In1.Cu"));
    CHECK(!empty(b, "In1.Cu"));

    // The item asked about may be a copy of the board's: it still does not
    // connect to itself.
    const auto alone = board(via);
    const qicad::board::Item self = alone.items().front();
    CHECK(alone.copperShape(self, "In1.Cu", environment).value().loops.empty());

    // A custom pad's primitives connect as far as their strokes reach: here
    // a curve's end, 5 mm from the pad, meets the via.
    const auto curved = board(
        "(via (at 5 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\") (remove_unused_layers yes) (keep_end_layers no))\n"
        "(footprint \"L:F\" (layer \"F.Cu\") (at 0 0)\n"
        "  (pad \"1\" smd custom (at 0 0) (size 0.5 0.5) (layers \"F.Cu\") (net \"GND\")\n"
        "    (primitives (gr_curve (pts (xy 0 0) (xy 2 2) (xy 3 2) (xy 5 0)) (width 0.2)))))");
    CHECK(!empty(curved, "F.Cu"));
    CHECK(empty(curved, "In1.Cu"));
}

TEST_CASE("copper: pad shapes") {
    CHECK(near(padArea("rect (size 2 1)"), 2.0));
    CHECK(near(padArea("circle (size 1 1)"), pi / 4));
    CHECK(near(padArea("oval (size 2 1)"), 1.0 + pi / 4));
    CHECK(near(padArea("roundrect (size 2 1) (roundrect_rratio 0.25)"), 2.0 - (4 - pi) * 0.0625));
    // A trapezoid as wide on average as its size.
    CHECK(near(padArea("trapezoid (size 2 1) (rect_delta 0 0.4)"), 2.0));
    // A chamfer cuts 0.2 along both sides of its corner.
    CHECK(near(padArea("roundrect (size 2 1) (roundrect_rratio 0) (chamfer_ratio 0.2) (chamfer top_left)"), 2.0 - 0.02));
    // Chamfers on rounded corners take the rounding with them.
    const double rounded = 2.0 - (4 - pi) * 0.0625;
    const double cutAway = 0.125 - (1 - pi / 4) * 0.0625;
    CHECK(near(padArea("roundrect (size 2 1) (roundrect_rratio 0.25) (chamfer_ratio 0.5) (chamfer top_left top_right)"), rounded - 2 * cutAway));
    // Custom pads are their anchor and their primitives.
    const std::string primitive = "(primitives (gr_rect (start 1 -0.25) (end 2 0.25) (width 0) (fill yes)))";
    CHECK(near(padArea("custom (size 1 1) " + primitive), 1.0 + 0.5));
    CHECK(near(padArea("custom (size 1 1) (options (clearance outline) (anchor circle)) " + primitive), pi / 4 + 0.5));
}

TEST_CASE("copper: lands left undrilled are whole") {
    using qicad::board::LandHoles;
    const auto land = [](const qicad::Board& b, LandHoles holes) {
        const auto parts = b.copperShapes(b.items().front(), "F.Cu", environment, holes);
        const auto joined = b.copperShape(b.items().front(), "F.Cu", environment, holes);
        if (!parts || !joined || parts->size() != 1 || std::abs(joined->signedArea() - parts->front().shape.signedArea()) > 1e-9) {
            test::fail(__FILE__, __LINE__, "no single land");
            return BRep2d{};
        }
        return parts->front().shape;
    };
    const auto pad = [](const std::string& body) { return board("(footprint \"L:F\" (layer \"F.Cu\") (at 5 5 30) (pad \"1\" " + body + "))"); };
    struct Case {
        qicad::Board board;
        double whole;
        double drilled;  ///< The area the hole takes out.
    };
    const double half = pi * 0.25 * 0.25;
    const std::vector<Case> cases = {
        {pad("thru_hole circle (at 0 0) (size 1 1) (drill 0.5) (layers \"*.Cu\")"), pi / 4, half},
        {pad("thru_hole oval (at 0 0) (size 3 2) (drill oval 1.5 0.5) (layers \"*.Cu\")"), 2 + pi, 0.5 + half},
        {pad("thru_hole rect (at 0 0) (size 3 2) (drill 0.5 (offset 0.75 0)) (layers \"*.Cu\")"), 6, half},
        // Castellated: the land's edge runs through the middle of the hole.
        {pad("thru_hole rect (at 0 0) (size 2 2) (drill 0.5 (offset 1 0)) (layers \"*.Cu\")"), 4, half / 2},
        {board("(via (at 1 2) (size 0.8) (drill 0.5) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))"), pi * 0.16, half},
    };
    for (const auto& [b, whole, drilled] : cases) {
        const BRep2d undrilled = land(b, LandHoles::Undrilled);
        CHECK(undrilled.loops.size() == 1);
        CHECK(near(undrilled.signedArea(), whole));
        CHECK(near(land(b, LandHoles::Drilled).signedArea(), whole - drilled));
        // Left out, it is drilled, as it ever was.
        CHECK(b.copperShapes(b.items().front(), "F.Cu", environment).value() ==
              b.copperShapes(b.items().front(), "F.Cu", environment, LandHoles::Drilled).value());
        CHECK(b.copperShapes(b.items().front(), "F.Cu", environment, b.zoneFills(), LandHoles::Undrilled).value() ==
              b.copperShapes(b.items().front(), "F.Cu", environment, LandHoles::Undrilled).value());
    }

    // A custom pad's own opening, here inside a ring round a small drilled anchor, is no drilled hole.
    const auto custom = pad(
        "thru_hole custom (at 0 0) (size 1 1) (drill 0.5) (layers \"*.Cu\") (options (clearance outline) (anchor circle))\n"
        "  (primitives (gr_circle (center 0 0) (end 2 0) (width 0.5) (fill no)) (gr_line (start 0 0) (end 2 0) (width 0.2)))");
    const BRep2d opened = land(custom, LandHoles::Undrilled);
    const BRep2d drilled = land(custom, LandHoles::Drilled);
    CHECK(opened.loops.size() == 2);
    CHECK(drilled.loops.size() == 3);
    CHECK(near(opened.signedArea() - drilled.signedArea(), half));

    // Layers a via is not connected on lose its land all the same, and a layer must be copper.
    const auto removed = board("(via (at 0 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\") (remove_unused_layers yes) (keep_end_layers yes))");
    CHECK(removed.copperShapes(removed.items().front(), "In1.Cu", environment, LandHoles::Undrilled).value().empty());
    CHECK(removed.copperShapes(removed.items().front(), "F.Cu", environment, LandHoles::Undrilled).value().size() == 1);
    CHECK(!removed.copperShapes(removed.items().front(), "F.SilkS", environment, LandHoles::Undrilled));
}

TEST_CASE("copper: pads on the layers they list, shaped by their padstack") {
    const auto b = board(
        "(footprint \"L:F\" (layer \"F.Cu\") (at 10 10 90)\n"
        "  (pad \"1\" thru_hole rect (at 3 0 90) (size 2 1) (drill 0.5) (layers \"*.Cu\") (net \"GND\")\n"
        "    (padstack (mode front_inner_back) (layer \"Inner\" (shape circle) (size 0.7 0.7))))\n"
        "  (pad \"2\" smd circle (at -3 0) (size 1 1) (layers \"F&B.Cu\")))");
    const auto front = b.copperShapes(b.items().front(), "F.Cu", environment);
    REQUIRE_OK(front);
    REQUIRE(front->size() == 2u);
    CHECK((*front)[0].child == 0u && (*front)[1].child == 1u);
    CHECK((*front)[0].net && (*front)[0].net->name == "GND");
    CHECK(!(*front)[1].net);
    // A pad's angle is absolute: the pad at (3, 0) lands at (10, 7),
    // turned 90° by its own angle and not again by the footprint's.
    CHECK(near((*front)[0].shape.boundingBox(), 9.5, 6.0, 10.5, 8.0));
    CHECK(linesAndArcs((*front)[1].shape));

    // The inner layer has the padstack's circle, and no outer-only pad.
    const auto inner = b.copperShapes(b.items().front(), "In1.Cu", environment);
    REQUIRE_OK(inner);
    REQUIRE(inner->size() == 1u);
    CHECK(near((*inner)[0].shape.signedArea(), pi * 0.06));
    CHECK(near(copper(b, "B.Cu").signedArea(), 2.0 - pi / 16 + pi / 4));
    // The footprint's holes are its pads' drills, placed on the board.
    const auto holes = b.holeShape(b.items().front(), "B.Cu");
    REQUIRE_OK(holes);
    CHECK(near(holes->boundingBox(), 9.75, 6.75, 10.25, 7.25));
    CHECK(!b.holeShape(b.items().front(), "Dwgs.User"));
}

TEST_CASE("copper: graphics are their stroke, and what they enclose when filled") {
    const auto filled = board("(gr_rect (start 0 0) (end 4 2) (stroke (width 0.2)) (fill yes) (layer \"F.Cu\"))");
    CHECK(near(copper(filled, "F.Cu").signedArea(), 8.0 + 12 * 0.1 + pi * 0.01));

    const auto outlined = board("(gr_rect (start 0 0) (end 4 2) (stroke (width 0.2)) (fill no) (layer \"F.Cu\"))");
    CHECK(near(copper(outlined, "F.Cu").signedArea(), 4.2 * 2.2 - (4 - pi) * 0.01 - 3.8 * 1.8));

    const auto disc = board("(gr_circle (center 0 0) (end 1 0) (stroke (width 0.2)) (fill yes) (layer \"F.Cu\"))");
    CHECK(near(copper(disc, "F.Cu").signedArea(), pi * 1.1 * 1.1));

    // A bow tie encloses its two triangles, its loop left open.
    const auto bowTie = board("(gr_poly (pts (xy 0 0) (xy 2 2) (xy 2 0) (xy 0 2)) (stroke (width 0)) (fill yes) (layer \"F.Cu\"))");
    CHECK(near(copper(bowTie, "F.Cu").signedArea(), 2.0));

    // A filled half circle encloses what its chord cuts off.
    const auto half = board("(gr_arc (start 1 0) (mid 0 1) (end -1 0) (stroke (width 0)) (fill yes) (layer \"F.Cu\"))");
    CHECK(near(copper(half, "F.Cu").signedArea(), pi / 2));

    const auto silk = board("(gr_line (start 0 0) (end 1 0) (stroke (width 0.2)) (layer \"F.SilkS\"))");
    CHECK(copper(silk, "F.Cu").loops.empty());
}

TEST_CASE("copper: dashed strokes are their marks, from each edge's start") {
    // Dashes 11 widths long and gaps 4 widths long: 1.1 and 0.4, twenty
    // whole dashes along 30.
    const double mark = 1.1 * 0.1 + pi * 0.05 * 0.05;
    const auto dashed = board("(gr_line (start 0 0) (end 30 0) (stroke (width 0.1) (type dash)) (layer \"F.Cu\"))");
    const BRep2d line = copper(dashed, "F.Cu");
    CHECK(line.loops.size() == 20u);
    CHECK(near(line.signedArea(), 20 * mark));
    CHECK(near(line.boundingBox(), -0.05, -0.05, 29.65, 0.05));

    // The plot settings' ratios: dashes of 4 widths and gaps of 2.
    const auto ratios = board("(setup (pcbplotparams (dashed_line_dash_ratio 5) (dashed_line_gap_ratio 1)))\n"
                              "(gr_line (start 0 0) (end 3 0) (stroke (width 0.1) (type dash)) (layer \"F.Cu\"))");
    CHECK(near(copper(ratios, "F.Cu").signedArea(), 5 * (0.4 * 0.1 + pi * 0.0025)));

    // Dots a fifth of the width long.
    const auto dotted = board("(gr_line (start 0 0) (end 1 0) (stroke (width 0.1) (type dot)) (layer \"F.Cu\"))");
    CHECK(near(copper(dotted, "F.Cu").signedArea(), 3 * (0.02 * 0.1 + pi * 0.0025)));

    // A dashed outline does not change a solid fill.
    const auto filled = board("(gr_rect (start 0 0) (end 4 2) (stroke (width 0.2) (type dash)) (fill yes) (layer \"F.Cu\"))");
    const double area = copper(filled, "F.Cu").signedArea();
    CHECK(area > 8.0);
    CHECK(area < 8.0 + 12 * 0.1 + pi * 0.01 - 1e-3);

    // A rectangle's sides run from its stored start through (end.x, start.y):
    // from (2, 0) its first side is dashed over 2..0.9 and 0.5..0.
    const auto onAxis = [](const BRep2d& shape, double x) {
        return shape.intersected(Box2d{{x - 0.01, -0.01}, {x + 0.01, 0.01}}.brep()).signedArea() > 1e-6;
    };
    const BRep2d fromRight = copper(board("(gr_rect (start 2 0) (end 0 2) (stroke (width 0.1) (type dash)) (fill no) (layer \"F.Cu\"))"), "F.Cu");
    CHECK(onAxis(fromRight, 0.3));
    CHECK(!onAxis(fromRight, 0.7));
    CHECK(onAxis(fromRight, 1.3));
    const BRep2d fromLeft = copper(board("(gr_rect (start 0 0) (end 2 2) (stroke (width 0.1) (type dash)) (fill no) (layer \"F.Cu\"))"), "F.Cu");
    CHECK(!onAxis(fromLeft, 1.3));

    // A Bézier is measured along its length.
    const auto curve = board("(gr_curve (pts (xy 0 0) (xy 1 0) (xy 2 0) (xy 3 0)) (stroke (width 0.1) (type dash)) (layer \"F.Cu\"))");
    CHECK(near(copper(curve, "F.Cu").signedArea(), 2 * mark, 1e-4));

    // A circle's pattern starts at its end: here straight below its centre,
    // the first dash running from there toward -x (y down).
    const auto circle = board("(gr_circle (center 0 0) (end 0 10) (stroke (width 0.1) (type dash)) (fill no) (layer \"F.Cu\"))");
    const BRep2d ring = copper(circle, "F.Cu");
    const auto at = [&](double angle) {
        const qicad::Point2d p{10 * std::cos(angle), 10 * std::sin(angle)};
        return ring.intersected(Box2d{{p.x() - 0.01, p.y() - 0.01}, {p.x() + 0.01, p.y() + 0.01}}.brep()).signedArea() > 1e-6;
    };
    CHECK(at(pi / 2 + 0.05));
    CHECK(!at(pi / 2 + 0.13));
    CHECK(!at(pi / 2 - 0.012));
    const auto bounds = qicad::get<qicad::board::ShapeItem>(circle.items().front()).boundingBox(environment);
    REQUIRE_OK(bounds);
    CHECK(near(*bounds, -10.05, -10.05, 10.05, 10.05));
    const auto written = circle.serialize();
    REQUIRE_OK(written);
    CHECK(written->find("(center 0 0)") != std::string::npos);
    CHECK(written->find("(end 0 10)") != std::string::npos);

    // Default is solid.
    const auto plain = board("(gr_line (start 0 0) (end 30 0) (stroke (width 0.1) (type default)) (layer \"F.Cu\"))");
    CHECK(near(copper(plain, "F.Cu").signedArea(), 30 * 0.1 + pi * 0.0025));
}

TEST_CASE("copper: hatched fills are marks ten widths apart, phased from the board origin") {
    const auto outlined = [](const std::string& corners) {
        return copper(board("(gr_rect " + corners + " (stroke (width 0.1)) (fill no) (layer \"F.Cu\"))"), "F.Cu").signedArea();
    };
    const auto hatched = [](const std::string& corners, const std::string& fill) {
        return copper(board("(gr_rect " + corners + " (stroke (width 0.1)) (fill " + fill + ") (layer \"F.Cu\"))"), "F.Cu").signedArea();
    };

    // The lines x + y = 1, 2, ... 19 cross a 10 square; each mark 0.1 wide
    // runs to the outline, its ends under the stroke's inner half.
    const std::string square = "(start 0 0) (end 10 10)";
    const double marks = hatched(square, "hatch") - outlined(square);
    CHECK(near(marks, 0.1 * std::numbers::sqrt2 * 100 - 19 * 2 * 0.05 * 0.1 * std::numbers::sqrt2, 0.02));
    CHECK(near(hatched(square, "reverse_hatch") - outlined(square), marks, 0.02));
    const double crossed = hatched(square, "cross_hatch") - outlined(square);
    CHECK(crossed > marks * 1.5);
    CHECK(crossed < marks * 2.0);

    // Only x + y = 1 crosses a small square at the board's (0.5, 0.5); one at
    // the origin holds only the corner of x + y = 0, under its stroke.
    CHECK(hatched("(start 0.25 0.25) (end 0.75 0.75)", "hatch") > outlined("(start 0.25 0.25) (end 0.75 0.75)") + 0.01);
    CHECK(near(hatched("(start 0 0) (end 0.5 0.5)", "hatch"), outlined("(start 0 0) (end 0.5 0.5)")));

    // The phase is the board's, not a footprint's.
    const auto footprint = board("(footprint \"X\" (layer \"F.Cu\") (at 0.25 0.25 90)\n"
                                 "  (fp_rect (start -0.25 -0.25) (end 0.25 0.25) (stroke (width 0.1)) (fill hatch) (layer \"F.Cu\")))");
    CHECK(near(copper(footprint, "F.Cu").signedArea(), hatched("(start 0 0) (end 0.5 0.5)", "hatch")));

    // A circle's marks run chord to chord: about the disc's area over the
    // lines' distance apart (k steps by 1, so 1/√2) in length, less what
    // lies under the stroke.
    const auto disc = [](const std::string& fill) {
        return copper(board("(gr_circle (center 0.3 0.2) (end 5.3 0.2) (stroke (width 0.1)) (fill " + fill + ") (layer \"F.Cu\"))"), "F.Cu").signedArea();
    };
    const double chords = disc("hatch") - disc("no");
    CHECK(chords > 0.1 * std::numbers::sqrt2 * 25 * pi - 0.5);
    CHECK(chords < 0.1 * std::numbers::sqrt2 * 25 * pi);

    // Arcs hatch nothing, not even what their chord cuts off; a zero width
    // has no marks.
    const auto arc = board("(gr_arc (start 10 0) (mid 0 10) (end -10 0) (stroke (width 0.1)) (fill hatch) (layer \"F.Cu\"))");
    CHECK(near(copper(arc, "F.Cu").signedArea(), 10 * pi * 0.1 + pi * 0.0025));
    const auto thin = board("(gr_rect (start 0 0) (end 10 10) (stroke (width 0)) (fill hatch) (layer \"F.Cu\"))");
    CHECK(copper(thin, "F.Cu").loops.empty());
}

TEST_CASE("copper: line endings cut back their line and add their own copper") {
    const auto line = [](const std::string& members) {
        return copper(board("(gr_line (start 0 0) (end 10 0) (stroke (width 0.2)) " + members + " (layer \"F.Cu\"))"), "F.Cu");
    };
    // A filled arrow, its tip at the end, its base its length back: the
    // line stops at the base, its round end inside the arrow.
    const BRep2d arrow = line("(end_shape arrow (length 1) (width 1))");
    CHECK(near(arrow.boundingBox(), -0.1, -0.5, 10, 0.5));
    CHECK(near(arrow.signedArea(), 9 * 0.2 + pi * 0.01 / 2 + 0.5));

    // Without sizes, both are five widths: a disc of diameter 1 centred on
    // the end, the line stopping half that short.
    const BRep2d circle = line("(end_shape circle)");
    CHECK(near(circle.boundingBox(), -0.1, -0.5, 10.5, 0.5));

    // One size stands for both.  An explicit stroke draws no outline (as
    // Gerber output has none), only cutting the line back half its width less.
    const BRep2d square = line("(start_shape square (width 2) (stroke (width 0.4)))");
    CHECK(near(square.boundingBox(), -1, -1, 10.1, 1));
    const BRep2d bare = line("(start_shape square (width 2))");
    CHECK(near(bare.boundingBox(), -1, -1, 10.1, 1));

    // A line of no length faces along x, its endings at its one point; the
    // cut back leaves no body.  Its start's arrow points back along -x.
    const BRep2d point = copper(board("(gr_line (start 3 3) (end 3 3) (stroke (width 0.2)) (start_shape arrow (length 1) (width 1)) (layer \"F.Cu\"))"), "F.Cu");
    CHECK(near(point.boundingBox(), 3, 2.5, 4, 3.5));
    CHECK(near(point.signedArea(), 0.5));

    // An open arrow is two strokes, and does not cut the line back.
    const BRep2d open = line("(end_shape arrow_open (length 1) (width 1))");
    CHECK(open.boundingBox().max().x() > 10.05);
    CHECK(open.signedArea() < 10 * 0.2 + pi * 0.01 + 2 * std::hypot(1.0, 0.5) * 0.2);
    CHECK(open.signedArea() > 10 * 0.2 + pi * 0.01);

    // A zero-width line's endings have no size unless given one.
    CHECK(copper(board("(gr_line (start 0 0) (end 10 0) (stroke (width 0)) (end_shape circle) (layer \"F.Cu\"))"), "F.Cu").loops.empty());

    // An arc's ending faces along it at its end: here at (-10, 0), heading -y.
    const BRep2d arc = copper(board("(gr_arc (start 10 0) (mid 0 10) (end -10 0) (stroke (width 0.2)) (end_shape square (length 2) (width 4)) (layer \"F.Cu\"))"), "F.Cu");
    CHECK(near(arc.boundingBox().min().x(), -12));
    CHECK(near(arc.boundingBox().min().y(), -1));
}

TEST_CASE("copper: a scaled footprint's strokes are its mean scale wider, its endings unscaled") {
    // Scaled 2 by 4, the stroke is 0.1 * 3 wide and round; its 2-long line
    // 4 long on the board.
    const auto scaled = board("(footprint \"X\" (layer \"F.Cu\") (transform (translate 0 0) (rotate 0) (scale 2 4))\n"
                              "  (fp_line (start 0 0) (end 2 0) (stroke (width 0.1)) (layer \"F.Cu\")))");
    const BRep2d line = copper(scaled, "F.Cu");
    CHECK(near(line.boundingBox(), -0.15, -0.15, 4.15, 0.15));
    CHECK(near(line.signedArea(), 4 * 0.3 + pi * 0.15 * 0.15));

    // An ending keeps its own size.
    const auto ended = board("(footprint \"X\" (layer \"F.Cu\") (transform (translate 0 0) (rotate 0) (scale 2 4))\n"
                             "  (fp_line (start 0 0) (end 2 0) (stroke (width 0.1)) (end_shape square (length 1) (width 1)) (layer \"F.Cu\")))");
    CHECK(near(copper(ended, "F.Cu").boundingBox(), -0.15, -0.5, 4.5, 0.5));
}

namespace {

    /// A footprint at the origin scaled `scale` (as "SX SY") holding `body`.
    qicad::Board scaledFootprint(const std::string& scale, const std::string& body) {
        return board("(footprint \"X\" (layer \"F.Cu\") (transform (translate 0 0) (rotate 0) (scale " + scale + "))\n  " + body + ")");
    }

}  // namespace

TEST_CASE("copper: a scaled footprint's other items keep their own metrics") {
    // A pad primitive's geometry stretches, but its stroke stays as stored.
    const BRep2d pad = copper(scaledFootprint("2 4", "(pad \"1\" smd custom (at 0 0) (size 0.01 0.01) (layers \"F.Cu\")"
                                                     " (options (clearance outline) (anchor rect))"
                                                     " (primitives (gr_line (start 0 0) (end 1 0) (width 0.1))))"),
                              "F.Cu");
    CHECK(near(pad.boundingBox(), -0.05, -0.05, 2.05, 0.05));

    // A dimension's points move; its lines, offsets and arrows do not scale.
    const std::string style = "(style (thickness 0.2) (arrow_length 1) (extension_offset 0.5) (extension_height 0.5) (arrow_direction outward))";
    const BRep2d dimension = copper(scaledFootprint("2 3", "(dimension (type aligned) (layer \"F.Cu\") (pts (xy 0 0) (xy 5 0)) (height 2) " + style + ")"),
                                    "F.Cu");
    CHECK(near(dimension.boundingBox(), -0.1, 0.4, 10.1, 2.6));

    // A barcode moves, but its symbol keeps its size.
    const std::string code = "(barcode (at 1 1) (layer \"F.Cu\") (size 10.1 5) (text \"AIM1234\") (text_height 1) (type code128) (hide yes) (knockout no))";
    const Box2d plain = copper(scaledFootprint("1 1", code), "F.Cu").boundingBox();
    const Box2d moved = copper(scaledFootprint("2 3", code), "F.Cu").boundingBox();
    CHECK(near(moved.size().x(), plain.size().x()));
    CHECK(near(moved.size().y(), plain.size().y()));
    CHECK(near(moved.min().x() - plain.min().x(), 1.0));
    CHECK(near(moved.min().y() - plain.min().y(), 2.0));

    // A table's grid stretches; its border keeps its width.
    const std::string table = "(table (column_count 1) (layer \"F.Cu\") (border (external yes) (header no) (stroke (width 0.2))) (separators (rows no) (cols no))"
                              " (column_widths 10) (row_heights 5) (cells (table_cell \"\" (start 0 0) (end 10 5) (span 1 1) (layer \"F.Cu\") (effects (font (size 1 1))))))";
    CHECK(near(copper(scaledFootprint("2 3", table), "F.Cu").boundingBox(), -0.1, -0.1, 20.1, 15.1));

    // A text box's border is the mean scale times as wide.
    const std::string box = "(fp_text_box \"\" (start 0 0) (end 10 5) (stroke (width 0.2)) (layer \"F.Cu\") (effects (font (size 1 1))))";
    CHECK(near(copper(scaledFootprint("2 4", box), "F.Cu").boundingBox(), -0.3, -0.3, 20.3, 20.3));

    // A box turned in the footprint stays a rectangle: its own extents are
    // scaled (10 by 2, 5 by 1), and then it is turned, standing 5 across and
    // 20 down rather than stretched as the footprint's axes are.
    const std::string turned = "(fp_text_box \"\" (start 0 0) (end -5 10) (angle 90) (stroke (width 0.2)) (layer \"F.Cu\") (effects (font (size 1 1))))";
    const Box2d standing = copper(scaledFootprint("2 1", turned), "F.Cu").boundingBox();
    CHECK(near(standing.size().x(), 5.3));
    CHECK(near(standing.size().y(), 20.3));

    // Text stretches with the footprint, its pen the mean scale times as
    // wide: scaled 2 by 1, a 0.125 pen becomes 0.1875, so the glyphs' strokes
    // stand 0.0625 taller.
    const auto text = [](const std::string& scale) {
        return copper(scaledFootprint(scale, "(fp_text user \"HH\" (at 0 0) (layer \"F.Cu\") (effects (font (size 1 1) (thickness 0.125))))"), "F.Cu")
            .boundingBox();
    };
    const Box2d upright = text("1 1");
    const Box2d wide = text("2 1");
    CHECK(near(wide.size().x(), 2 * upright.size().x(), 0.1));
    CHECK(near(wide.size().y(), upright.size().y() + 0.0625, 1e-3));
}

TEST_CASE("copper: a scaled footprint's pads scale in their own axes") {
    const auto pad = [](const std::string& scale, const std::string& members) {
        return copper(scaledFootprint(scale, "(pad \"1\" smd " + members + " (layers \"F.Cu\"))"), "F.Cu");
    };
    CHECK(near(pad("2 3", "rect (at 0 0) (size 1 1)").boundingBox(), -1, -1.5, 1, 1.5));
    // Turned 45° in the footprint, both sides scale by the mean: a square,
    // not the parallelogram a stretch would give.
    CHECK(near(pad("2 3", "rect (at 0 0 45) (size 1 1)").signedArea(), 2.5 * 2.5));
    // A circle stays round, by the mean scale.
    CHECK(near(pad("2 4", "circle (at 0 0) (size 1 1)").signedArea(), pi * 1.5 * 1.5));
    // A rounded rectangle's corner keeps its stored radius.
    CHECK(near(pad("2 2", "roundrect (at 0 0) (size 2 2) (roundrect_rratio 0.25)").signedArea(), 16 - (4 - pi) * 0.25));

    // A trapezoid's deltas keep their stored lengths.
    CHECK(near(pad("2 2", "trapezoid (at 0 0) (size 1 1) (rect_delta 0 0.5)").boundingBox(), -1.25, -1, 1.25, 1));

    // A plated hole is scaled with its pad: here by the mean, to a radius
    // of 0.5, which an unused via's land at 0.55 reaches, keeping it.
    const std::string via = "(via (at 0.55 0) (size 0.2) (drill 0.1) (layers \"F.Cu\" \"B.Cu\") (net \"GND\") (remove_unused_layers yes) (keep_end_layers no))";
    const auto drilled = [&](const std::string& scale) {
        const auto b = board(via + "\n(footprint \"X\" (layer \"F.Cu\") (transform (translate 0 0) (rotate 0) (scale " + scale + "))"
                                   " (pad \"1\" thru_hole circle (at 0 0) (size 0.6 0.6) (drill 0.4) (layers \"*.Cu\") (net \"GND\") (remove_unused_layers yes)))");
        return b.copperShape(b.items().front(), "In1.Cu", environment).value();
    };
    CHECK(drilled("1 1").loops.empty());
    CHECK(!drilled("2 3").loops.empty());

    // A scale that is not positive stands as 1.
    const BRep2d line = copper(scaledFootprint("-1 2", "(fp_line (start 0 0) (end 2 0) (stroke (width 0.1)) (layer \"F.Cu\"))"), "F.Cu");
    CHECK(near(line.boundingBox(), -0.075, -0.075, 2.075, 0.075));
}

TEST_CASE("copper: marks along a curve are measured along the curve itself") {
    const std::string curve = "(gr_curve (pts (xy 0 0) (xy 0 10) (xy 10 10) (xy 10 0)) (stroke (width 0.1) (type dash)) (layer \"F.Cu\"))";
    const auto b = board(curve);
    const auto directory = std::filesystem::temp_directory_path() / "qicad_max_error";
    std::filesystem::create_directories(directory);
    const auto project = directory / "coarse.kicad_pro";
    {
        std::ofstream file(project);
        file << R"({"board": {"design_settings": {"rules": {"max_error": 1}}}, "meta": {"filename": "coarse.kicad_pro", "version": 3}})";
    }
    qicad::Environment coarse;
    coarse.projectPath = project;
    // However coarse the board's error, which flattens nothing here.
    CHECK(copper(b, "F.Cu", coarse) == copper(b, "F.Cu"));
    std::filesystem::remove_all(directory);

    // A round ellipse is the same length as the circle it is, measured as an ellipse is: its
    // marks' last ends would be a tenth of a micrometre out, measured along lines through it.
    const std::string stroke = " (stroke (width 0.1) (type dash)) (fill no) (layer \"F.Cu\"))";
    const BRep2d circle = copper(board("(gr_circle (center 0 0) (end 10 0)" + stroke), "F.Cu");
    const BRep2d ellipse = copper(board("(gr_ellipse (center 0 0) (major_radius 10) (minor_radius 10) (rotation_angle 0)" + stroke), "F.Cu");
    CHECK(near(ellipse.signedArea(), circle.signedArea(), 1e-7));
}

TEST_CASE("copper: a non-plated hole as wide as its round or oval land has no copper") {
    const auto pad = [](const std::string& members) {
        return copper(board("(footprint \"X\" (layer \"F.Cu\") (at 0 0) (pad \"\" np_thru_hole " + members + " (layers \"*.Cu\")))"), "F.Cu");
    };
    CHECK(pad("circle (at 0 0) (size 1 1) (drill 1)").loops.empty());
    CHECK(pad("circle (at 0 0) (size 1 1) (drill 1.2)").loops.empty());
    CHECK(!pad("circle (at 0 0) (size 1 1) (drill 0.9)").loops.empty());
    CHECK(pad("oval (at 0 0) (size 2 1) (drill oval 2 1)").loops.empty());
    CHECK(!pad("oval (at 0 0) (size 2 1) (drill oval 2 0.9)").loops.empty());
    // A drill wider than any land cuts it all away.
    CHECK(pad("oval (at 0 0) (size 1 1) (drill 2)").loops.empty());
    CHECK(pad("rect (at 0 0) (size 1 1) (drill 2)").loops.empty());
    // A narrower one leaves a ring.
    CHECK(near(pad("rect (at 0 0) (size 1 1) (drill 0.5)").signedArea(), 1.0 - pi / 16));
    // An offset land is never covered.
    CHECK(!pad("circle (at 0 0) (size 1 1) (drill 1 (offset 0.1 0))").loops.empty());
}

TEST_CASE("copper: a footprint zone's cached fill is read from board coordinates") {
    // In the current format the fill is stored on the board, and kept in
    // the footprint's frame; its copper is back where it was stored.
    const auto parsed = qicad::Board::parse(
        "(kicad_pcb (version 20260616)\n"
        "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal))\n"
        "  (footprint \"X\" (layer \"F.Cu\") (transform (translate 5 0) (rotate 90) (scale 1 1))\n"
        "    (zone (layer \"F.Cu\") (polygon (pts (xy 0 0) (xy 1 0) (xy 1 1) (xy 0 1)))\n"
        "      (filled_polygon (layer \"F.Cu\") (pts (xy 5 0) (xy 6 0) (xy 6 1) (xy 5 1))))))");
    REQUIRE_OK(parsed);
    CHECK(near(copper(*parsed, "F.Cu").boundingBox(), 5, 0, 6, 1));
    // In the footprint's frame, turned back 90° about (5, 0).
    const auto& footprint = qicad::get<qicad::board::FootprintInstanceItem>(parsed->items().front());
    const auto& zone = qicad::get<qicad::board::ZoneItem>(footprint.footprint.items.front());
    CHECK(near(parsed->filledPolygons(zone).front().shape.boundingBox(), -1, 0, 0, 1));
}

TEST_CASE("copper: zones are their cached fill") {
    const auto filled = board(
        "(zone (net \"GND\") (layers \"F.Cu\" \"B.Cu\") (polygon (pts (xy 0 0) (xy 10 0) (xy 10 10) (xy 0 10)))\n"
        "  (filled_polygon (layer \"F.Cu\") (pts (xy 1 1) (xy 9 1) (xy 9 9) (xy 1 9))))");
    const auto shapes = filled.copperShapes(filled.items().front(), "F.Cu", environment);
    REQUIRE_OK(shapes);
    REQUIRE(shapes->size() == 1u);
    CHECK((*shapes)[0].net && (*shapes)[0].net->name == "GND");
    CHECK(near((*shapes)[0].shape.signedArea(), 64.0));
    CHECK(copper(filled, "B.Cu").loops.empty());
}

TEST_CASE("copper: a zone's exact fill is joined where its arcs meet a few nanometres apart") {
    // A refilled zone's parts, held exactly: one whose rounded end is two
    // arcs meeting 3 nm apart, as simplifying a fill at its tolerance may
    // leave arcs (neither can move to meet the other), and a square apart.
    const auto rounded = [](double gap) {
        BRep2d shape;
        shape.loops.push_back(BRep2d::Loop{{qicad::geo::Line2d{{100, 50}, {110, 50}},
                                            qicad::geo::Arc2d{{110, 51}, 1, qicad::geo::Angled::degrees(-90), qicad::geo::Angled::degrees(90)},
                                            qicad::geo::Arc2d{{109 + gap, 51}, 2, qicad::geo::Angled::degrees(0), qicad::geo::Angled::degrees(90)},
                                            qicad::geo::Line2d{{109 + gap, 53}, {100, 53}}, qicad::geo::Line2d{{100, 53}, {100, 50}}}});
        return shape;
    };
    const BRep2d square = Box2d{{120, 50}, {123, 53}}.brep();
    qicad::board::ZoneItem zone;
    zone.layers = {"F.Cu"};
    zone.net = qicad::NetName{"GND"};
    zone.polygons.push_back({Box2d{{90, 40}, {130, 60}}.brep(), {}});
    qicad::Board b;
    REQUIRE_OK(b.transaction("Fill", [&](auto& m) {
        m.setLayers({{0, "F.Cu", qicad::board::LayerType::Signal, false, std::nullopt}, {2, "B.Cu", qicad::board::LayerType::Signal, false, std::nullopt}});
        m.addItem(zone);
    }));
    REQUIRE_OK(b.setZoneFill(*b.zones(), {{"F.Cu", false, rounded(3e-6), {}}, {"F.Cu", false, square, {}}}));
    // Joined at the tolerance the parts were simplified at, the loop is
    // closed to within it, not left open from the arcs back to the start.
    const BRep2d shape = copper(b, "F.Cu");
    REQUIRE(shape.loops.size() == 2u);
    CHECK(shape.closed(5e-6));
    CHECK(near(shape.signedArea(), rounded(0).signedArea() + 9.0, 1e-4));
}

TEST_CASE("copper: items with no copper, and layers and items that have none modelled") {
    const auto target = board("(target plus (at 0 0) (size 5) (width 0.1) (layer \"F.Cu\"))");
    CHECK(copper(target, "F.Cu").loops.empty());

    const auto segment = board("(segment (start 0 0) (end 10 0) (width 0.2) (layer \"F.Cu\"))");
    const auto silk = segment.copperShapes(segment.items().front(), "F.SilkS", environment);
    CHECK(!silk && silk.error().code == qicad::ErrorCode::InvalidArgument);
}

namespace {

    /// A dimension of `type` on F.Cu from (0, 0) to `to`, with `members` and
    /// no text.
    qicad::Board dimension(const std::string& type, const std::string& to, const std::string& members) {
        return board("(dimension (type " + type + ") (layer \"F.Cu\") (pts (xy 0 0) (xy " + to + ")) " + members + ")");
    }

    const std::string linearStyle = "(style (thickness 0.2) (arrow_length 1) (extension_offset 0.5) (extension_height 0.5)";

}  // namespace

TEST_CASE("copper: linear dimensions are their extension lines, crossbar and arrows") {
    // A positive height puts the crossbar on the left normal, (-d.y, d.x):
    // here +y.  Extension lines run from 0.5 off each point to 0.5 past it.
    const auto aligned = dimension("aligned", "10 0", "(height 2) " + linearStyle + " (arrow_direction outward))");
    CHECK(near(copper(aligned, "F.Cu").boundingBox(), -0.1, 0.4, 10.1, 2.6));
    const auto behind = aligned.copperShapes(aligned.items().front(), "B.Cu", environment);
    REQUIRE_OK(behind);
    CHECK(behind->empty());

    const auto negative = dimension("aligned", "10 0", "(height -2) " + linearStyle + " (arrow_direction outward))");
    CHECK(near(copper(negative, "F.Cu").boundingBox(), -0.1, -2.6, 10.1, -0.4));

    // Inward arrows add shafts of twice the arrow length beyond each tip.
    const auto inward = dimension("aligned", "10 0", "(height 2) " + linearStyle + " (arrow_direction inward))");
    CHECK(near(copper(inward, "F.Cu").boundingBox(), -2.1, 0.4, 12.1, 2.6));

    // Orthogonal crossbars are placed from the first point; the second
    // point's extension line has the same gap and overshoot.
    const auto vertical = dimension("orthogonal", "3 10", "(height 2) (orientation 1) " + linearStyle + ")");
    CHECK(near(copper(vertical, "F.Cu").boundingBox(), 0.4, -0.1, 2.6, 10.1));
    const auto horizontal = dimension("orthogonal", "10 -3", "(height 2) (orientation 0) " + linearStyle + ")");
    const BRep2d drawn = copper(horizontal, "F.Cu");
    CHECK(near(drawn.boundingBox(), -0.1, -2.6, 10.1, 2.6));
    CHECK(drawn.closed(1e-9));
    CHECK(drawn.signedArea() > 0.0);

    // An arrowhead's strokes are 27.5 degrees off the crossbar, so the arrows
    // reach sin(27.5 degrees) across it.
    const double reach = std::sin(27.5 * pi / 180.0) + 0.1;
    const auto bare = dimension("aligned", "10 0", "(height 0) (style (thickness 0.2) (arrow_length 1) (extension_height 0))");
    CHECK(near(copper(bare, "F.Cu").boundingBox(), -0.1, -reach, 10.1, reach));
}

TEST_CASE("copper: centre marks, radial dimensions and leaders") {
    // A centre mark: two strokes across the centre, each the arm both ways.
    const BRep2d mark = copper(dimension("center", "1 0", "(style (thickness 0.2))"), "F.Cu");
    CHECK(near(mark.boundingBox(), -1.1, -1.1, 1.1, 1.1));
    CHECK(near(mark.simplified().signedArea(), 2 * (2 * 0.2 + pi * 0.01) - 0.04, 1e-6));

    // A radial dimension: a centre cross of the arrow length, and a leader
    // from the circle outward for the leader length, with its arrow at the
    // circle.
    const BRep2d radial = copper(dimension("radial", "5 0", "(leader_length 3) (style (thickness 0.2) (arrow_length 1))"), "F.Cu");
    CHECK(near(radial.boundingBox(), -1.1, -1.1, 8.1, 1.1));

    // A leader starts the extension offset from its tip, where its arrow is.
    const double reach = std::sin(27.5 * pi / 180.0) + 0.1;
    const BRep2d leader = copper(dimension("leader", "5 0", "(style (thickness 0.2) (arrow_length 1) (extension_offset 1))"), "F.Cu");
    CHECK(near(leader.boundingBox(), 0.9, -reach, 5.1, reach));

    // Without a style, the construction defaults apply: a 0.2 pen.
    const BRep2d plain = copper(dimension("center", "1 0", ""), "F.Cu");
    CHECK(near(plain.boundingBox(), -1.1, -1.1, 1.1, 1.1));
}

#if QICAD_TEST_FONTS

TEST_CASE("copper: text is its glyphs, or its box less them when knocked out") {
    const qicad::Environment fonts{{std::filesystem::path(QICAD_TEST_DATA_DIR) / "fonts"}, false};
    const std::string effects = "(effects (font (face \"QiCad Test\") (size 2 2)) (justify left top))";
    const auto text = board("(gr_text \"A\" (at 10 20) (layer \"F.Cu\") " + effects + ")");
    const BRep2d glyphs = copper(text, "F.Cu", fonts);
    REQUIRE(!glyphs.loops.empty());
    CHECK(glyphs.signedArea() > 0.0);
    // An outline face's em is 1.4 times the size, 2.8 mm: A's box runs 0.14 to 1.54 across and is 1.96 high
    // on a baseline the size, 2, below the position.
    CHECK(near(glyphs.boundingBox(), 10.14, 20.04, 11.54, 22.0));

    // Knocked out, the glyphs' box grows by the larger of half the pen (an
    // eighth of the width: 0.125) and a ninth of the height (0.222222, to
    // the nanometre).
    const auto knockout = board("(gr_text \"A\" (at 10 20) (layer \"F.Cu\" knockout) " + effects + ")");
    const BRep2d knocked = copper(knockout, "F.Cu", fonts);
    const double margin = 0.222222;
    CHECK(near(knocked.boundingBox(), 10.14 - margin, 20.04 - margin, 11.54 + margin, 22.0 + margin));
    CHECK(near(knocked.signedArea(), (1.4 + 2 * margin) * (1.96 + 2 * margin) - glyphs.signedArea()));

    // The box is square to the text, turned with it.
    const auto turned = board("(gr_text \"A\" (at 10 20 90) (layer \"F.Cu\" knockout) " + effects + ")");
    CHECK(near(copper(turned, "F.Cu", fonts).signedArea(), knocked.signedArea()));

    // Hidden footprint text has no copper.
    const auto footprint = board(
        "(footprint \"L:F\" (layer \"F.Cu\") (at 0 0)\n"
        "  (property \"Reference\" \"A\" (at 0 0) (layer \"F.Cu\") (hide yes) " + effects + ")\n"
        "  (fp_text user \"A\" (at 10 20) (layer \"F.Cu\") " + effects + "))");
    const auto parts = footprint.copperShapes(footprint.items().front(), "F.Cu", fonts);
    REQUIRE_OK(parts);
    REQUIRE(parts->size() == 1u);
    CHECK((*parts)[0].child == 1u);
    CHECK(near((*parts)[0].shape.signedArea(), glyphs.signedArea()));

    // Knocked-out footprint text is the same box less its glyphs.
    const auto knockedFootprint = board(
        "(footprint \"L:F\" (layer \"F.Cu\") (at 0 0)\n"
        "  (fp_text user \"A\" (at 10 20) (layer \"F.Cu\" knockout) " + effects + "))");
    const BRep2d fpKnocked = copper(knockedFootprint, "F.Cu", fonts);
    CHECK(near(fpKnocked.boundingBox(), 10.14 - margin, 20.04 - margin, 11.54 + margin, 22.0 + margin));
    CHECK(near(fpKnocked.signedArea(), knocked.signedArea()));
    const auto written = knockedFootprint.serialize();
    REQUIRE_OK(written);
    CHECK(test::flat(*written).find("(layer \"F.Cu\" knockout)") != std::string::npos);
}

TEST_CASE("copper: footprint text keeps upright unless unlocked") {
    const qicad::Environment fonts{{std::filesystem::path(QICAD_TEST_DATA_DIR) / "fonts"}, false};
    const std::string effects = "(effects (font (face \"QiCad Test\") (size 2 2)) (justify left top))";
    // The written angle is the board's: 180 here, the text level with its
    // footprint, so it would read upside down.
    const auto turned = [&](const std::string& unlocked) {
        return board("(footprint \"L:F\" (layer \"F.Cu\") (at 0 0 180)\n"
                     "  (fp_text user \"A\" (at 10 20 180) (layer \"F.Cu\") " + unlocked + effects + "))");
    };
    const auto bounds = [&](const qicad::Board& b) {
        return qicad::get<qicad::board::FootprintInstanceItemPtr>(b.items().front())->boundingBox(fonts);
    };
    const auto hits = [&](const qicad::Board& b, double x, double y) {
        return qicad::get<qicad::board::FootprintInstanceItemPtr>(b.items().front())->hitTest(fonts, qicad::Point3d{x, y, 1.0});
    };

    // Kept upright, it is drawn as board text at its anchor, (-10, -20).
    const auto upright = board("(gr_text \"A\" (at -10 -20) (layer \"F.Cu\") " + effects + ")");
    for (const std::string unlocked : {"", "(unlocked no) "}) {
        const auto kept = turned(unlocked);
        CHECK(near(copper(kept, "F.Cu", fonts).boundingBox(), -9.86, -19.96, -8.46, -18.0));
        const auto box = bounds(kept);
        const auto plain = upright.items().front();
        const auto expected = qicad::get<qicad::board::TextItemPtr>(plain)->boundingBox(fonts);
        REQUIRE_OK(box);
        REQUIRE_OK(expected);
        CHECK(near(*box, expected->start.x(), expected->start.y(), expected->end.x(), expected->end.y()));
        CHECK(hits(kept, -9.5, -18.5));
        CHECK(!hits(kept, -10.5, -21.5));
    }

    // Unlocked, it is drawn upside down, turned with the footprint.
    const auto unlocked = turned("(unlocked yes) ");
    CHECK(near(copper(unlocked, "F.Cu", fonts).boundingBox(), -11.54, -22.0, -10.14, -20.04));
    CHECK(hits(unlocked, -10.5, -21.5));
    CHECK(!hits(unlocked, -9.5, -18.5));

    // At 90 it stays as it is; at 270 it turns to 90.
    const auto quarter = [&](const std::string& at) {
        return board("(footprint \"L:F\" (layer \"F.Cu\") (at 0 0 90)\n"
                     "  (fp_text user \"A\" (at 0 0 " + at + ") (layer \"F.Cu\") " + effects + "))");
    };
    const auto ninety = copper(quarter("90"), "F.Cu", fonts).boundingBox();
    const auto twoSeventy = copper(quarter("270"), "F.Cu", fonts).boundingBox();
    CHECK(near(twoSeventy, ninety.start.x(), ninety.start.y(), ninety.end.x(), ninety.end.y()));
}

TEST_CASE("copper: text is drawn with its text variables expanded, and stored with them") {
    const std::string effects = "(effects (font (size 1 1)) (justify left top))";
    const auto area = [&](const qicad::Board& b) { return copper(b, "F.Cu").signedArea(); };
    const auto footprint = [&](const std::string& text) {
        return board("(footprint \"L:F\" (layer \"F.Cu\") (at 5 5)\n"
                     "  (property \"Reference\" \"R7\" (at 0 0) (layer \"F.SilkS\") " + effects + ")\n"
                     "  (property \"Value\" \"10k\" (at 0 0) (layer \"F.SilkS\") " + effects + ")\n"
                     "  (property \"Tol\" \"1%\" (at 0 0) (layer \"F.SilkS\") " + effects + ")\n"
                     "  (fp_text user \"" + text + "\" (at 1 2) (layer \"F.Cu\") " + effects + "))");
    };

    // A footprint's text takes its fields, REFERENCE and VALUE among them.
    const auto expanded = footprint("${REFERENCE} ${VALUE} ${Tol}");
    CHECK(near(area(expanded), area(footprint("R7 10k 1%"))));
    // The stored text keeps the variables, so it follows later changes.
    const auto written = expanded.serialize();
    REQUIRE_OK(written);
    CHECK(written->find("${REFERENCE} ${VALUE} ${Tol}") != std::string::npos);

    // Board text takes the title block; an unknown variable stays as written,
    // and an escaped one is drawn without its backslash.
    const auto text = [&](const std::string& value) {
        return board("(title_block (rev \"B2\"))\n"
                     "(gr_text \"" + value + "\" (at 1 2) (layer \"F.Cu\") " + effects + ")");
    };
    CHECK(near(area(text("Rev ${REVISION}")), area(text("Rev B2"))));
    CHECK(near(area(text("${NOPE}")), area(board("(gr_text \"${NOPE}\" (at 1 2) (layer \"F.Cu\") " + effects + ")"))));
    CHECK(near(area(text("\\\\${REVISION}")), area(board("(gr_text \"${REVISION}\" (at 1 2) (layer \"F.Cu\") " + effects + ")"))));

    // The environment's variables come first.
    qicad::Environment withVariables;
    withVariables.textVariables.push_back({{"REVISION", "C3"}});
    CHECK(near(copper(text("Rev ${REVISION}"), "F.Cu", withVariables).signedArea(), area(text("Rev C3"))));

    // Text boxes and table cells are expanded too.
    const auto box = [&](const std::string& value) {
        return board("(title_block (rev \"B2\"))\n"
                     "(gr_text_box \"" + value + "\" (start 0 0) (end 20 5) (layer \"F.Cu\") (border no) " + effects + ")");
    };
    CHECK(near(area(box("Rev ${REVISION}")), area(box("Rev B2"))));
    CHECK(near(area(box("${LAYER}")), area(box("F.Cu"))));
}

TEST_CASE("copper: footprint text variables name the footprint, its pads and its variant") {
    const std::string effects = "(effects (font (size 1 1)) (justify left top))";
    const auto area = [&](const qicad::Board& b, const qicad::Environment& env = environment) { return copper(b, "F.Cu", env).signedArea(); };
    const auto footprint = [&](const std::string& text, const std::string& id = "Lib:Part") {
        return board("(footprint \"" + id + "\" (layer \"F.Cu\") (at 5 5 90) (attr smd dnp) (clearance 0.25)\n"
                     "  (component_classes (class \"Power\") (class \"Analog\"))\n"
                     "  (property \"Reference\" \"R7\" (at 0 0) (layer \"F.SilkS\") " + effects + ")\n"
                     "  (property \"Value\" \"10k\" (at 0 0) (layer \"F.SilkS\") " + effects + ")\n"
                     "  (property \"Part Code\" \"PC-${VALUE}\" (at 0 0) (layer \"F.SilkS\") " + effects + ")\n"
                     "  (variant (name \"Lite\") (dnp no) (exclude_from_bom yes) (exclude_from_sim yes) (field (name \"Value\") (value \"22k\")))\n"
                     "  (pad \"1\" smd rect (at 0 0) (size 0.1 0.1) (layers \"B.Cu\") (net \"GND\") (pinfunction \"K\"))\n"
                     "  (pad \"2\" smd rect (at 0 0) (size 0.1 0.1) (layers \"B.Cu\"))\n"
                     "  (pad \"3\" smd rect (at 0 0) (size 0.1 0.1) (layers \"B.Cu\") (net \"/sub/SIG\"))\n"
                     "  (fp_text user \"" + text + "\" (at 1 2) (layer \"F.Cu\") " + effects + "))");
    };
    const auto same = [&](const std::string& variables, const std::string& literal, const qicad::Environment& env = environment) {
        return near(area(footprint(variables), env), area(footprint(literal), env));
    };
    CHECK(same("${FOOTPRINT_LIBRARY} ${FOOTPRINT_NAME} ${LAYER}", "Lib Part F.Cu"));
    CHECK(near(area(footprint("${FOOTPRINT_LIBRARY}x${FOOTPRINT_NAME}", "Part")), area(footprint("xPart"))));
    CHECK(same("${NET_NAME(1)} ${PIN_NAME(1)} ${NET_NAME(9)} ${PIN_NAME(9)}", "GND K ${NET_NAME(9)} ${PIN_NAME(9)}"));
    // A pad with no net or pin function gives empty values; a short net name
    // is what follows the last slash.
    CHECK(same("x${NET_NAME(2)}${SHORT_NET_NAME(2)}${PIN_NAME(2)}x", "xx"));
    CHECK(same("${SHORT_NET_NAME(3)} ${SHORT_NET_NAME(1)}", "SIG GND"));
    CHECK(same("${DNP}x${EXCLUDE_FROM_BOM}x${EXCLUDE_FROM_BOARD}", "DNPxx"));

    // A variant overrides fields and attributes.
    qicad::Environment lite;
    lite.variant = "Lite";
    CHECK(same("${VALUE} ${Value}x${DNP}x${EXCLUDE_FROM_BOM}", "22k 22kxxExcluded from BOM", lite));
    CHECK(same("${EXCLUDE_FROM_SIM}", "Excluded from simulation", lite));
    CHECK(same("x${EXCLUDE_FROM_SIM}", "x"));
    const auto read = footprint("");
    const auto& items = qicad::get<qicad::board::FootprintInstanceItemPtr>(read.items().front())->footprint.items;
    const auto variant = std::ranges::find_if(items, [](const auto& item) { return qicad::getIf<qicad::board::FootprintVariant>(&item) != nullptr; });
    REQUIRE(variant != items.end());
    CHECK(qicad::get<qicad::board::FootprintVariant>(*variant).excludeFromSimulation == std::optional<bool>(true));

    // Display properties, by name without regard to case, underscores for
    // spaces; fields give their stored text, field tokens their shown text.
    CHECK(same("${PROPERTY.Position_X} ${PROPERTY.SCALE_X} ${PROPERTY.locked}", "5 mm 1 false"));
    CHECK(same("${PROPERTY.Clearance_Override} ${PROPERTY.Footprint_Type} ${PROPERTY.Do_not_Populate}", "0.25 mm SMD true"));
    CHECK(same("${PROPERTY.Zone_Connection_Style} ${PROPERTY.Library_Link}", "Inherited Lib:Part"));
    CHECK(same("${PROPERTY.Part_Code} ${Part Code}", "PC-${VALUE} PC-10k"));
    CHECK(same("${PROPERTY.Height} ${PROPERTY.Nope}", "${PROPERTY.Height} ${PROPERTY.Nope}"));
    CHECK(same("${PROPERTY.Component_Class}", "Analog,Power"));
    CHECK(same("${PROPERTY.Do_not_Populate}", "false", lite));
    CHECK(same("${VALUE}", "10k"));

    // A net class needs the project.
    auto project = qicad::Project::parse(R"({"net_settings": {"classes": [{"name": "Default"}, {"name": "Power"}],
                                              "netclass_assignments": {"GND": ["Power"]}}})");
    REQUIRE_OK(project);
    qicad::Environment withProject;
    withProject.project = &*project;
    CHECK(same("${NET_CLASS(1)}", "Power", withProject));
    CHECK(same("${NET_CLASS(1)}", "${NET_CLASS(1)}"));
}

TEST_CASE("copper: table cells, barcodes and dimensions are drawn with their text variables expanded") {
    const std::string effects = "(effects (font (size 1 1)))";
    const auto area = [&](const qicad::Board& b) { return copper(b, "F.Cu").signedArea(); };
    const auto table = [&](const std::string& first, const std::string& second) {
        return board("(table (column_count 2) (layer \"F.Cu\") (border (external no) (header no)) (separators (rows no) (cols no))"
                     " (column_widths 10 10) (row_heights 5) (cells"
                     " (table_cell \"" + first + "\" (start 0 0) (end 10 5) (span 1 1) (layer \"F.Cu\") " + effects + ")"
                     " (table_cell \"" + second + "\" (start 10 0) (end 20 5) (span 1 1) (layer \"F.Cu\") " + effects + ")))");
    };
    CHECK(near(area(table("${ROW}.${COL}", "${ROW}.${COL}")), area(table("1.1", "1.2"))));
    CHECK(near(area(table("${ADDR} ${LAYER}", "${ADDR}")), area(table("A1 F.Cu", "B1"))));

    const auto barcode = [&](const std::string& text) {
        return board("(title_block (rev \"B2\"))\n(barcode (at 1 1) (layer \"F.Cu\") (size 10.1 5) (text \"" + text +
                     "\") (text_height 1) (type code128) (hide no) (knockout no))");
    };
    CHECK(near(area(barcode("REV ${REVISION}")), area(barcode("REV B2"))));
    CHECK(!near(area(barcode("REV ${REVISION}")), area(board("(barcode (at 1 1) (layer \"F.Cu\") (size 10.1 5) (text \"REV ${REVISION}\")"
                                                            " (text_height 1) (type code128) (hide no) (knockout no))"))));

    const auto dimension = [&](const std::string& prefix) {
        return board("(dimension (type aligned) (layer \"F.Cu\") (pts (xy 0 0) (xy 10 0)) (height 2)"
                     " (format (prefix \"" + prefix + "\") (units 2) (units_format 0) (precision 2))"
                     " (style (thickness 0.1) (arrow_length 1) (text_position_mode 0))"
                     " (gr_text \"\" (at 5 2) (layer \"F.Cu\") " + effects + "))");
    };
    CHECK(near(area(dimension("${LAYER} ")), area(dimension("F.Cu "))));
}

#endif

TEST_CASE("copper: Code 39 characters are three wide elements of nine") {
    for (const auto& [character, elements] : qicad::detail::code39Characters) {
        int wideBars = 0;
        int wideSpaces = 0;
        for (int element = 0; element < 9; ++element) {
            if ((elements >> (8 - element)) & 1) {
                ++(element % 2 == 0 ? wideBars : wideSpaces);
            }
        }
        // Two wide bars and a wide space, or three wide spaces.
        CHECK((wideBars == 2 && wideSpaces == 1) || (wideBars == 0 && wideSpaces == 3));
        CHECK(std::ranges::count(qicad::detail::code39Characters, elements, &qicad::detail::Code39Character::elements) == 1);
    }

    // Annex A.1's example: "CODE 39" sums to 113, and 113 mod 43 is 27, R.
    CHECK(qicad::detail::code39Check("CODE 39") == 'R');
    CHECK(qicad::detail::code39Check("1A") == 'B');
    CHECK(qicad::detail::code39Check("%") == '%');

    // The width ISO/IEC 16388 gives, C counting the check character:
    // (C + 2)(3N + 6)X + (C + 1)I, with no quiet zones.
    const auto symbol = qicad::detail::code39("1A", 2.5);
    REQUIRE(symbol);
    CHECK(near(symbol->width, 5 * (3 * 2.5 + 6) + 4));
    REQUIRE(symbol->bars.size() == 25u);
    // The start character: bars narrow, narrow, wide, wide, narrow, after spaces wide, narrow, narrow, narrow.
    CHECK(near(symbol->bars[0].start, 0.0) && near(symbol->bars[0].end, 1.0));
    CHECK(near(symbol->bars[1].start, 3.5) && near(symbol->bars[1].end, 4.5));
    CHECK(near(symbol->bars[2].start, 5.5) && near(symbol->bars[2].end, 8.0));
    CHECK(near(symbol->bars[3].start, 9.0) && near(symbol->bars[3].end, 11.5));
    CHECK(near(symbol->bars[4].start, 12.5) && near(symbol->bars[4].end, 13.5));
    // The first bar of "1" follows a gap.
    CHECK(near(symbol->bars[5].start, 14.5));

    // Text beyond the basic set is encoded in the full ASCII mode (Table A.2).
    using qicad::detail::code39FullAscii;
    const std::array<std::pair<int, const char*>, 18> fullAscii{{
        {0, "%U"},   {1, "$A"},   {26, "$Z"},   {27, "%A"},  {31, "%E"},  {'!', "/A"},  {',', "/L"},  {'/', "/O"},  {':', "/Z"},
        {';', "%F"}, {'?', "%J"}, {'@', "%V"},  {'[', "%K"}, {'_', "%O"}, {'`', "%W"},  {'a', "+A"},  {'{', "%P"},  {127, "%T"},
    }};
    for (const auto& [c, code] : fullAscii) {
        CHECK_EQ(code39FullAscii(static_cast<unsigned char>(c)), std::string(code));
    }
    for (const char c : std::string("09AZ -.")) {
        CHECK_EQ(code39FullAscii(static_cast<unsigned char>(c)), std::string(1, c));
    }
    // "a*" is +A /J: four characters between start and stop, so as wide as "1AB2".
    const auto lower = qicad::detail::code39("a*", 2.5);
    REQUIRE(lower);
    CHECK(near(lower->width, qicad::detail::code39("1AB2", 2.5)->width));
    CHECK(!qicad::detail::code39("\xC1", 3.0));
}

TEST_CASE("copper: Code 128 characters agree with the decoding table") {
    // ISO/IEC 15417, Table 2: for each character value, the four
    // edge-to-similar-edge widths and the sum of its bars.
    constexpr std::array<std::array<int, 5>, 106> table2{{
        {3, 3, 4, 4, 6}, {4, 4, 3, 3, 6}, {4, 4, 4, 4, 6}, {3, 3, 3, 4, 4}, {3, 3, 4, 5, 4}, {4, 4, 3, 4, 4}, {3, 4, 4, 3, 4}, {3, 4, 5, 4, 4},
        {4, 5, 4, 3, 4}, {4, 3, 3, 3, 4}, {4, 3, 4, 4, 4}, {5, 4, 3, 3, 4}, {2, 3, 4, 5, 6}, {3, 4, 3, 4, 6}, {3, 4, 4, 5, 6}, {2, 4, 5, 4, 6},
        {3, 5, 4, 3, 6}, {3, 5, 5, 4, 6}, {4, 5, 5, 3, 6}, {4, 3, 2, 4, 6}, {4, 3, 3, 5, 6}, {3, 4, 5, 3, 6}, {4, 5, 4, 2, 6}, {4, 3, 3, 4, 8},
        {4, 2, 3, 4, 6}, {5, 3, 2, 3, 6}, {5, 3, 3, 4, 6}, {4, 3, 4, 3, 6}, {5, 4, 3, 2, 6}, {5, 4, 4, 3, 6}, {3, 3, 3, 3, 6}, {3, 3, 5, 5, 6},
        {5, 5, 3, 3, 6}, {2, 2, 4, 5, 4}, {4, 4, 2, 3, 4}, {4, 4, 4, 5, 4}, {2, 3, 5, 4, 4}, {4, 5, 3, 2, 4}, {4, 5, 5, 4, 4}, {3, 2, 4, 4, 4},
        {5, 4, 2, 2, 4}, {5, 4, 4, 4, 4}, {2, 3, 3, 4, 6}, {2, 3, 5, 6, 6}, {4, 5, 3, 4, 6}, {2, 4, 4, 3, 6}, {2, 4, 6, 5, 6}, {4, 6, 4, 3, 6},
        {4, 4, 4, 3, 8}, {3, 2, 4, 6, 6}, {5, 4, 2, 4, 6}, {3, 4, 4, 2, 6}, {3, 4, 6, 4, 6}, {3, 4, 4, 4, 8}, {4, 2, 2, 3, 6}, {4, 2, 4, 5, 6},
        {6, 4, 2, 3, 6}, {4, 3, 3, 2, 6}, {4, 3, 5, 4, 6}, {6, 5, 3, 2, 6}, {4, 5, 5, 2, 8}, {4, 3, 5, 5, 4}, {7, 4, 2, 2, 6}, {2, 2, 3, 4, 4},
        {2, 2, 5, 6, 4}, {3, 3, 2, 3, 4}, {3, 3, 5, 6, 4}, {5, 5, 2, 3, 4}, {5, 5, 3, 4, 4}, {2, 3, 4, 3, 4}, {2, 3, 6, 5, 4}, {3, 4, 3, 2, 4},
        {3, 4, 6, 5, 4}, {5, 6, 3, 2, 4}, {5, 6, 4, 3, 4}, {6, 5, 3, 3, 4}, {4, 3, 2, 2, 4}, {5, 4, 4, 2, 8}, {6, 5, 2, 2, 4}, {4, 7, 5, 2, 6},
        {2, 2, 3, 6, 6}, {3, 3, 2, 5, 6}, {3, 3, 3, 6, 6}, {2, 5, 6, 3, 6}, {3, 6, 5, 2, 6}, {3, 6, 6, 3, 6}, {5, 2, 3, 3, 6}, {6, 3, 2, 2, 6},
        {6, 3, 3, 3, 6}, {3, 3, 3, 5, 8}, {3, 5, 5, 3, 8}, {5, 3, 3, 3, 8}, {2, 2, 2, 5, 6}, {2, 2, 4, 7, 6}, {4, 4, 2, 5, 6}, {2, 5, 5, 2, 6},
        {2, 5, 7, 4, 6}, {5, 2, 2, 2, 6}, {5, 2, 4, 4, 6}, {2, 4, 4, 5, 8}, {2, 5, 5, 4, 8}, {4, 2, 2, 5, 8}, {5, 2, 2, 4, 8}, {3, 2, 5, 5, 4},
        {3, 2, 3, 3, 4}, {3, 2, 3, 5, 6},
    }};
    for (std::size_t v = 0; v < table2.size(); ++v) {
        const auto& w = qicad::detail::code128Characters[v];
        const std::array<int, 5> derived{w[0] + w[1], w[1] + w[2], w[2] + w[3], w[3] + w[4], w[0] + w[2] + w[4]};
        CHECK(derived == table2[v]);
        CHECK(w[0] + w[1] + w[2] + w[3] + w[4] + w[5] == 11);
    }
    // StopA, the Stop's first six elements read forward.
    const auto& stop = qicad::detail::code128Stop;
    CHECK((std::array<int, 5>{stop[0] + stop[1], stop[1] + stop[2], stop[2] + stop[3], stop[3] + stop[4], stop[0] + stop[2] + stop[4]} ==
           std::array<int, 5>{5, 6, 4, 2, 6}));
}

TEST_CASE("copper: Code 128 code sets and check character") {
    using qicad::detail::code128Values;
    // Annex A.1: "AIM1234" is Start B, A, I, M, Code C, 12, 34, and check 87.
    CHECK((code128Values("AIM1234") == std::vector<int>{104, 33, 41, 45, 99, 12, 34, 87}));
    // Rule 1a: two digits start in C; rule 2: an odd run leaves its last digit to B.
    CHECK(code128Values("42").front() == 105);
    CHECK((code128Values("12345") == std::vector<int>{105, 12, 34, 100, 21, (105 + 12 + 34 * 2 + 100 * 3 + 21 * 4) % 103}));
    // Rule 1c: a control character before any lower case starts in A.
    CHECK(code128Values("A\tb").front() == 103);
    // Rule 4a: in B, a lone control character among lower case is shifted.
    CHECK((code128Values("a\tb") == std::vector<int>{104, 65, 98, 73, 66, (104 + 65 + 98 * 2 + 73 * 3 + 66 * 4) % 103}));
    // Rule 3b: an odd run of digits in B puts its first digit in B.
    CHECK((code128Values("x12345") == std::vector<int>{104, 88, 17, 99, 23, 45, (104 + 88 + 17 * 2 + 99 * 3 + 23 * 4 + 45 * 5) % 103}));
    // A byte from 128 is an FNC4 and the byte less 128.
    CHECK((code128Values("\xC1") == std::vector<int>{104, 100, 33, (104 + 100 + 33 * 2) % 103}));

    // The symbol is 11 modules a character and 13 for the Stop.
    const auto symbol = qicad::detail::code128("AIM1234");
    REQUIRE(symbol);
    CHECK(near(symbol->width, 11 * 8 + 13));
    CHECK(!qicad::detail::code128(""));

    // On copper, the bars span the symbol rectangle's width and height:
    // 101 modules across 10.1 mm here, 5 mm tall.
    double barModules = 0.0;
    for (const auto& bar : symbol->bars) {
        barModules += bar.end - bar.start;
    }
    const auto b = board("(barcode (at 0 0) (layer \"F.Cu\") (size 10.1 5) (text \"AIM1234\") (text_height 1) (type code128) (hide yes) "
                         "(knockout no))");
    const BRep2d drawn = copper(b, "F.Cu");
    CHECK(drawn.loops.size() == symbol->bars.size());
    CHECK(near(drawn.signedArea(), barModules * 0.1 * 5.0));
    CHECK(near(drawn.boundingBox(), -5.05, -2.5, 5.05, 2.5));
}

TEST_CASE("copper: Code 39 barcodes are their bars") {
    const std::string common = "(at 10 20 90) (layer \"F.Cu\") (size 15.8 5) (text \"1A\") (text_height 1) (type code39) (hide yes)";
    // Every character of "*1AB*" (B the check character) has two wide bars:
    // 9 of its 15 modules are bar, and the symbol is 79 modules wide.
    const double bars = 5.0 * 15.8 * 45.0 / 79.0;
    const auto plain = board("(barcode " + common + " (knockout no))");
    const BRep2d drawn = copper(plain, "F.Cu");
    CHECK(drawn.loops.size() == 25u);
    CHECK(near(drawn.signedArea(), bars));
    // Turned with the barcode about its centre.
    CHECK(near(drawn.boundingBox(), 7.5, 12.1, 12.5, 27.9));

    // Knocked out: the widened box (by a tenth of the smaller side) less the bars.
    const auto knockout = board("(barcode " + common + " (knockout yes))");
    CHECK(near(copper(knockout, "F.Cu").signedArea(), 16.8 * 6.0 - bars));

    // Text Code 39 cannot encode is taken as the symbol rectangle.
    const auto extended = board("(barcode (at 0 0) (layer \"F.Cu\") (size 12.6 5) (text \"1\xC3\xA9\") (text_height 1) (type code39) (hide yes) "
                                "(knockout no))");
    CHECK(near(copper(extended, "F.Cu").signedArea(), 12.6 * 5.0));
}

TEST_CASE("copper: QR and Micro QR barcodes are their dark modules") {
    const auto darkModules = [](const std::string& text, qicad::detail::qr::Level level, bool micro) {
        const auto symbol = qicad::detail::qr::encode(text, level, micro);
        return symbol ? static_cast<double>(std::ranges::count(symbol->modules, true)) : -1.0;
    };
    // Version 1-M: 21 modules, each 1 mm square.
    const auto plain = board("(barcode (at 0 0) (layer \"F.Cu\") (size 21 21) (text \"01234567\") (text_height 1) (type qr) (ecc_level M) (hide yes) "
                             "(knockout no))");
    const BRep2d drawn = copper(plain, "F.Cu");
    const double area = darkModules("01234567", qicad::detail::qr::Level::M, false);
    CHECK(near(drawn.signedArea(), area));
    CHECK(near(drawn.boundingBox(), -10.5, -10.5, 10.5, 10.5));
    CHECK(drawn.closed());
    // The loops neither cross nor overlap, so resolving crossings changes nothing.
    CHECK(near(drawn.simplified().signedArea(), area));

    // Knocked out: the box widened by a tenth of the side (2.1 mm), less the modules.
    const auto knockout = board("(barcode (at 0 0) (layer \"F.Cu\") (size 21 21) (text \"01234567\") (text_height 1) (type qr) (ecc_level M) "
                                "(hide yes) (knockout yes))");
    CHECK(near(copper(knockout, "F.Cu").signedArea(), 25.2 * 25.2 - area));

    // Micro QR, version M2-L: 13 modules across a 6.5 mm square.
    const auto micro = board("(barcode (at 0 0) (layer \"F.Cu\") (size 6.5 6.5) (text \"01234567\") (text_height 1) (type microqr) (ecc_level L) "
                             "(hide yes) (knockout no))");
    CHECK(near(copper(micro, "F.Cu").signedArea(), darkModules("01234567", qicad::detail::qr::Level::L, true) * 0.25));

    // Text no version holds is taken as the symbol rectangle.
    const auto tooLong = board("(barcode (at 0 0) (layer \"F.Cu\") (size 21 21) (text \"" + std::string(5000, '1') +
                               "\") (text_height 1) (type qr) (ecc_level H) (hide yes) (knockout no))");
    CHECK(near(copper(tooLong, "F.Cu").signedArea(), 21.0 * 21.0));
}

TEST_CASE("copper: Data Matrix barcodes are their dark modules") {
    const auto symbol = qicad::detail::datamatrix::encode("123456");
    REQUIRE(symbol);
    const double dark = static_cast<double>(std::ranges::count(symbol->modules, true));
    // The 10 x 10 symbol of Annex O, its modules 0.5 mm square.
    const auto plain = board("(barcode (at 0 0) (layer \"F.Cu\") (size 5 5) (text \"123456\") (text_height 1) (type datamatrix) (hide yes) "
                             "(knockout no))");
    const BRep2d drawn = copper(plain, "F.Cu");
    CHECK(near(drawn.signedArea(), dark * 0.25));
    CHECK(near(drawn.boundingBox(), -2.5, -2.5, 2.5, 2.5));
    CHECK(near(drawn.simplified().signedArea(), dark * 0.25));
}

TEST_CASE("copper: every item of the full fixture") {
    const auto b = qicad::Board::read(std::filesystem::path(QICAD_TEST_DATA_DIR) / "full.kicad_pcb");
    REQUIRE_OK(b);
    std::size_t parts = 0;
    for (const auto& item : b->items()) {
        for (const auto& layer : b->layers()) {
            if (!layer.name.ends_with(".Cu")) {
                continue;
            }
            const auto shapes = b->copperShapes(item, layer.name, environment);
            REQUIRE_OK(shapes);
            for (const auto& part : *shapes) {
                CHECK(part.shape.closed(1e-6));
                CHECK(part.shape.signedArea() > 0.0);
                ++parts;
            }
        }
    }
    CHECK(parts > 0u);
}

#if QICAD_TEST_FONTS

namespace {

    /// A two-by-two table on F.Cu of columns 10 and 20 and rows 5 and 5,
    /// with `border` and `separators`, its first cell spanning `span`.
    qicad::Board table(const std::string& border, const std::string& separators, const std::string& span = "1 1", const std::string& second = "1 1") {
        const auto cell = [](const char* at, const char* end, const std::string& cellSpan) {
            return std::string("(table_cell \"\" (start ") + at + ") (end " + end + ") (span " + cellSpan + ") (layer \"F.Cu\") (effects (font (size 1 1))))";
        };
        return board("(table (column_count 2) (layer \"F.Cu\") " + border + " " + separators + " (column_widths 10 20) (row_heights 5 5) (cells " +
                     cell("0 0", "10 5", span) + cell("10 0", "30 5", second) + cell("0 5", "10 10", "1 1") + cell("10 5", "30 10", "1 1") + "))");
    }

}  // namespace

TEST_CASE("copper: tables are their border and separators") {
    // A square-cornered frame 0.2 wide, and 0.1 separators between rows and
    // columns, the parts inside the frame adding to it.
    const double frame = 30.2 * 10.2 - 29.8 * 9.8;
    const auto plain = table("(border (external yes) (header no) (stroke (width 0.2)))", "(separators (rows yes) (cols yes) (stroke (width 0.1)))");
    const BRep2d grid = copper(plain, "F.Cu");
    CHECK(near(grid.boundingBox(), -0.1, -0.1, 30.1, 10.1));
    CHECK(near(grid.simplified().signedArea(), frame + 29.8 * 0.1 + 9.8 * 0.1 - 0.01, 1e-6));

    // The header rule and the first row's column boundary take the border's
    // stroke.
    const auto header = table("(border (external yes) (header yes) (stroke (width 0.2)))", "(separators (rows yes) (cols yes) (stroke (width 0.1)))");
    CHECK(near(copper(header, "F.Cu").simplified().signedArea(), frame + 29.8 * 0.2 + 4.8 * 0.2 + 4.8 * 0.1, 1e-6));

    // Separators do not run through a merged cell.
    const auto merged =
        table("(border (external yes) (header no) (stroke (width 0.2)))", "(separators (rows yes) (cols yes) (stroke (width 0.1)))", "2 1", "0 0");
    CHECK(near(copper(merged, "F.Cu").simplified().signedArea(), frame + 29.8 * 0.1 + 4.85 * 0.1, 1e-6));

    // The grid is anchored at cell zero's centre, so a first cell stored
    // from its far corner gives the same table.
    const auto reversed = board(
        "(table (column_count 1) (layer \"F.Cu\") (border (external yes) (header no) (stroke (width 0.2))) (separators (rows no) (cols no))"
        " (column_widths 10) (row_heights 5) (cells (table_cell \"\" (start 10 5) (end 0 0) (span 1 1) (layer \"F.Cu\") (effects (font (size 1 1))))))");
    CHECK(near(copper(reversed, "F.Cu").boundingBox(), -0.1, -0.1, 10.1, 5.1));

    // A zero-width stroke is the renderer's outline width, a nanometre.
    const auto hairline = table("(border (external yes) (header no) (stroke (width 0)))", "(separators (rows no) (cols no))");
    CHECK(near(copper(hairline, "F.Cu").boundingBox(), -0.5e-6, -0.5e-6, 30 + 0.5e-6, 10 + 0.5e-6));

    // No external border, and default strokes of 0.1.
    const auto open = table("(border (external no) (header no))", "(separators (rows yes) (cols no))");
    CHECK(near(copper(open, "F.Cu").boundingBox(), -0.05, 4.95, 30.05, 5.05));
}

TEST_CASE("copper: table cells' text, knocked out alone") {
    const qicad::Environment fonts{{std::filesystem::path(QICAD_TEST_DATA_DIR) / "fonts"}, false};
    const auto body = [](const std::string& knockout) {
        return "(table (column_count 1) (layer \"F.Cu\") (border (external no) (header no)) (separators (rows no) (cols no))"
               " (column_widths 10) (row_heights 5) (cells (table_cell \"A\" (start 0 0) (end 10 5) (span 1 1) " +
               knockout + " (layer \"F.Cu\") (effects (font (face \"QiCad Test\") (size 2 2))))))";
    };
    const BRep2d text = copper(board(body("")), "F.Cu", fonts);
    // A is 1.4 across and 1.96 high in 2 mm text, its em 2.8 mm, centred in the cell.
    CHECK(near(text.signedArea(), 1.4 * 1.96, 1e-9));
    CHECK(near((text.boundingBox().min().x() + text.boundingBox().max().x()) / 2.0, 5.0, 1e-9));
    const BRep2d knocked = copper(board(body("(knockout yes)")), "F.Cu", fonts);
    // The text's box (1.68 by 2.8) less its glyph, not the whole cell.
    CHECK(near(knocked.signedArea(), 1.68 * 2.8 - 1.4 * 1.96, 1e-9));

    // Words wrap to the cell's width less the pen: "AB AB AB" is 3.64 a word
    // and 7.98 for two, so three lines 3.36 apart in a 5 mm cell, and one in a 30 mm one.
    const auto cell = [](const char* width) {
        return "(table (column_count 1) (layer \"F.Cu\") (border (external no) (header no)) (separators (rows no) (cols no))"
               " (column_widths " + std::string(width) + ") (row_heights 20) (cells (table_cell \"AB AB AB\" (start 0 0) (end 5 20) (span 1 1)"
               " (layer \"F.Cu\") (effects (font (face \"QiCad Test\") (size 2 2) (thickness 0.2))))))";
    };
    CHECK(near(copper(board(cell("5")), "F.Cu", fonts).boundingBox().size().y(), 2 * 3.36 + 1.96, 1e-9));
    CHECK(near(copper(board(cell("30")), "F.Cu", fonts).boundingBox().size().y(), 1.96, 1e-9));
}

TEST_CASE("copper: dimension text is drawn with its lines") {
    const qicad::Environment fonts{{std::filesystem::path(QICAD_TEST_DATA_DIR) / "fonts"}, false};
    // The text shows the override, placed outside the crossbar (above it,
    // clear of every line) whatever its stored position.
    const std::string text = "(format (override_value \"A\") (units_format 0)) (gr_text \"A\" (at 50 30) (layer \"F.Cu\") (effects (font (face \"QiCad Test\") (size 2 2) (thickness 0.2))))";
    const double bare = copper(dimension("aligned", "10 0", "(height 2) " + linearStyle + ")"), "F.Cu").simplified().signedArea();
    const auto withText = board("(dimension (type aligned) (layer \"F.Cu\") (pts (xy 0 0) (xy 10 0)) (height 2) " + linearStyle + ") " + text + ")");
    const BRep2d drawn = copper(withText, "F.Cu", fonts);
    CHECK(near(drawn.simplified().signedArea(), bare + 1.4 * 1.96, 1e-6));
    // Centred one text height and pen (2.2) above the crossbar at y 2: the
    // glyph's top, 1.96 above a baseline 0.83 (the size less half of 1.17 times it) below that
    // centre, is at -1.33.
    CHECK(near(drawn.boundingBox().min().y(), -1.33, 1e-9));
    CHECK(near(drawn.boundingBox().max().x(), 10.1, 1e-9));

    // Inline, the crossbar is broken around the text.
    const auto inlined = board("(dimension (type aligned) (layer \"F.Cu\") (pts (xy 0 0) (xy 10 0)) (height 2) " + linearStyle +
                               " (text_position_mode 1)) (format (override_value \"A\")) (gr_text \"A\" (at 50 20) (layer \"F.Cu\") (effects (font (face \"QiCad Test\") (size 2 2) (thickness 0.2)))))");
    CHECK(copper(inlined, "F.Cu", fonts).simplified().signedArea() < bare + 1.4 * 1.96 - 0.1);
}

#endif

#if QICAD_TEST_FONTS

TEST_CASE("copper: leader text is its override, by default Leader") {
    const qicad::Environment fonts{{std::filesystem::path(QICAD_TEST_DATA_DIR) / "fonts"}, false};
    const auto leader = [](const std::string& format, const std::string& face) {
        return board("(dimension (type leader) (layer \"F.Cu\") (pts (xy 0 0) (xy 5 0)) " + format +
                     " (style (thickness 0.2) (arrow_length 1) (text_frame 0)) (gr_text \"stale\" (at 20 0) (layer \"F.Cu\") (effects (font " + face +
                     " (size 2 2) (thickness 0.2)))))");
    };
    // The override, not the stored literal (which the test font cannot draw).
    const BRep2d override = copper(leader("(format (override_value \"AB\") (units_format 0))", "(face \"QiCad Test\")"), "F.Cu", fonts);
    CHECK(override.simplified().signedArea() > 1.4 + 1.4);
    // With none, "Leader", in the default font.
    const auto plain = leader("", "");
    REQUIRE_OK(plain.copperShape(plain.items().front(), "F.Cu", environment));
}

#endif

TEST_CASE("copper: dimension text shows the measured value by its format") {
    using qicad::board::DimensionFormat;
    const auto shown = [](DimensionFormat format, double measured) {
        return qicad::detail::dimensionValue(format, measured);
    };
    DimensionFormat mm;
    mm.units = 2;
    mm.precision = 4;
    CHECK_EQ(shown(mm, 12.7), std::string("12.7000"));
    mm.suppressZeroes = true;
    CHECK_EQ(shown(mm, 12.7), std::string("12.7"));
    CHECK_EQ(shown(mm, 10.0), std::string("10"));
    mm.unitsFormat = 1;
    CHECK_EQ(shown(mm, 10.0), std::string("10 mm"));
    mm.unitsFormat = 2;
    mm.prefix = "R";
    mm.suffix = "!";
    CHECK_EQ(shown(mm, 10.0), std::string("R10 (mm)!"));

    // Codes 6 to 9 depend on the units; values round to whole nanometres.
    DimensionFormat inches;
    inches.units = 0;
    inches.precision = 7;
    CHECK_EQ(shown(inches, 25.4), std::string("1.000"));
    DimensionFormat mils;
    mils.units = 1;
    mils.precision = 6;
    CHECK_EQ(shown(mils, 2.54), std::string("100"));
    mm = DimensionFormat{};
    mm.units = 2;
    mm.precision = 9;
    CHECK_EQ(shown(mm, 1.23456789), std::string("1.2346"));

    // An override replaces the number alone.
    DimensionFormat over;
    over.overrideValue = "max";
    over.unitsFormat = 1;
    CHECK_EQ(shown(over, 3.0), std::string("max mm"));
}

TEST_CASE("copper: dimension text's effective pen width") {
    qicad::Text text;
    text.font.height = 2.0;
    text.font.width = 1.6;
    CHECK(near(qicad::detail::textPen(text), 0.2, 1e-12));  // an eighth of the width
    text.font.bold = true;
    CHECK(near(qicad::detail::textPen(text), 0.32, 1e-12));  // a fifth, bold
    text.font.thickness = 0.24;
    CHECK(near(qicad::detail::textPen(text), 0.24, 1e-12));  // as held, not multiplied again
    text.font.thickness = 1e-6;
    CHECK(near(qicad::detail::textPen(text), 0.32, 1e-12));  // one nanometre counts as none
    text.font.thickness = 1.0;
    CHECK(near(qicad::detail::textPen(text), 0.4, 1e-12));  // at most a quarter of 1.6
}

#if QICAD_TEST_FONTS

TEST_CASE("copper: barcode text is its glyphs below the symbol") {
    const auto qr = [](const std::string& rest) {
        return board("(barcode (at 0 0) (layer \"F.Cu\") (size 21 21) (text \"01234567\") (text_height 1) (type qr) (ecc_level M) " + rest + ")");
    };
    const double modules = copper(qr("(hide yes) (knockout no)"), "F.Cu").signedArea();

    // The text in the default font, 1 mm tall and wide with a 0.125 pen.
    qicad::Text text;
    text.text = "01234567";
    text.font.height = 1.0;
    text.font.width = 1.0;
    text.font.thickness = 0.125;
    const auto glyphs = text.brep({}, false);
    REQUIRE_OK(glyphs);
    const BRep2d letters = glyphs->simplified();
    const Box2d box = letters.boundingBox();

    const BRep2d shown = copper(qr("(hide no) (knockout no)"), "F.Cu");
    CHECK(near(shown.signedArea(), modules + letters.signedArea(), 1e-6));
    // Centred under the symbol, its top 1 mm below it.
    const Box2d all = shown.boundingBox();
    CHECK(near(all.max().y(), 11.5 + box.size().y(), 1e-9));
    CHECK(near(all.min().x(), -10.5));

    // Knocked out: the box around both, grown by 2.1 (a tenth of 21), less
    // the modules and the glyphs.
    const BRep2d knocked = copper(qr("(hide no) (knockout yes)"), "F.Cu");
    const double width = 21 + 2 * 2.1;
    const double height = 21 + 1 + box.size().y() + 2 * 2.1;
    CHECK(near(knocked.signedArea(), width * height - modules - letters.signedArea(), 1e-6));
}

#endif
