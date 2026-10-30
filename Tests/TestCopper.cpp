#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <numbers>
#include <string>
#include <variant>
#include <utility>
#include <vector>

#include "Detail/Barcodes.hpp"
#include "Detail/DataMatrix.hpp"
#include "Detail/DimensionText.hpp"
#include "Detail/QrCode.hpp"
#include "KiCad/Board.hpp"
#include "KiCad/Board/Item.hpp"
#include "KiCad/Board/Items.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Geometry/Arc.hpp"
#include "KiCad/Geometry/BRep.hpp"
#include "KiCad/Geometry/Box.hpp"
#include "KiCad/Indirect.hpp"
#include "TestFramework.hpp"

using kicad::geo::BRep2d;
using kicad::geo::Box2d;

namespace {

    constexpr double pi = std::numbers::pi;

    bool near(double a, double b, double tolerance = 1e-6) {
        return std::abs(a - b) < tolerance;
    }

    bool near(const Box2d& box, double x0, double y0, double x1, double y1) {
        return near(box.start.x(), x0) && near(box.start.y(), y0) && near(box.end.x(), x1) && near(box.end.y(), y1);
    }

    const kicad::Environment environment;

    /// A board with three copper layers (front, one inner, back), a silk
    /// layer and the net GND, holding `body`.
    kicad::Board board(const std::string& body) {
        auto parsed = kicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (4 \"In1.Cu\" signal) (2 \"B.Cu\" signal) (5 \"F.SilkS\" user))\n"
            "  (net 0 \"\") (net 1 \"GND\")\n" +
            body + ")");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsed.error().message);
            return kicad::Board{};
        }
        return std::move(*parsed);
    }

    /// The copper of the board's only item on `layer`, which must have some.
    BRep2d copper(const kicad::Board& b, const std::string& layer, const kicad::Environment& env = environment) {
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
                if (!std::holds_alternative<kicad::geo::Line2d>(edge) && !std::holds_alternative<kicad::geo::Arc2d>(edge)) {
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

TEST_CASE("copper: vias are discs on the layers they span") {
    const auto through = board("(via (at 1 2) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))");
    for (const char* layer : {"F.Cu", "In1.Cu", "B.Cu"}) {
        CHECK(near(copper(through, layer).signedArea(), pi * 0.09));
    }
    CHECK(near(copper(through, "F.Cu").boundingBox(), 0.7, 1.7, 1.3, 2.3));

    const auto blind = board("(via blind (at 0 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"In1.Cu\") (net \"GND\"))");
    CHECK(near(copper(blind, "In1.Cu").signedArea(), pi * 0.09));
    CHECK(copper(blind, "B.Cu").loops.empty());
}

TEST_CASE("copper: via padstacks size each layer") {
    // The top-level size is the front diameter.
    const auto fib = board("(via (at 0 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\")"
                           " (padstack (mode front_inner_back) (layer \"Inner\" (size 0.4)) (layer \"B.Cu\" (size 0.8))))");
    CHECK(near(copper(fib, "F.Cu").signedArea(), pi * 0.09));
    CHECK(near(copper(fib, "In1.Cu").signedArea(), pi * 0.04));
    CHECK(near(copper(fib, "B.Cu").signedArea(), pi * 0.16));
    CHECK(near(kicad::get<kicad::board::ViaItem>(fib.items().front()).boundingBox(environment).value(), -0.4, -0.4, 0.4, 0.4));

    // A custom layer with no record takes the front diameter, which an F.Cu
    // record overrides.
    const auto custom = board("(via (at 0 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\")"
                              " (padstack (mode custom) (layer \"F.Cu\" (size 0.5)) (layer \"In1.Cu\" (size 0.4))))");
    CHECK(near(copper(custom, "F.Cu").signedArea(), pi * 0.0625));
    CHECK(near(copper(custom, "In1.Cu").signedArea(), pi * 0.04));
    CHECK(near(copper(custom, "B.Cu").signedArea(), pi * 0.0625));

    // start_end_only keeps only the end lands.
    const auto ends = board("(via (at 0 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (start_end_only yes))");
    CHECK(near(copper(ends, "B.Cu").signedArea(), pi * 0.09));
    CHECK(ends.copperShape(ends.items().front(), "In1.Cu", environment).value().loops.empty());
}

TEST_CASE("copper: remove_unused_layers drops lands nothing connects to") {
    const std::string via = "(via (at 0 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\") (remove_unused_layers yes) (keep_end_layers no)";
    const auto empty = [](const kicad::Board& b, const std::string& layer) {
        return b.copperShape(b.items().front(), layer, environment).value().loops.empty();
    };

    // Alone, it has no land anywhere.
    const auto alone = board(via + ")");
    for (const char* layer : {"F.Cu", "In1.Cu", "B.Cu"}) {
        CHECK(empty(alone, layer));
    }

    // A track on its net keeps the land on its own layer only.
    const auto routed = board(via + ")\n(segment (start 0 0) (end 5 0) (width 0.2) (layer \"In1.Cu\") (net \"GND\"))");
    CHECK(near(copper(routed, "In1.Cu").signedArea(), pi * 0.09));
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
    const auto empty = [](const kicad::Board& b, const std::string& layer) {
        return b.copperShape(b.items().front(), layer, environment).value().loops.empty();
    };
    auto b = board(via + "(segment (start 3 0) (end 5 0) (width 0.2) (layer \"In1.Cu\") (net \"GND\"))");
    CHECK(empty(b, "In1.Cu"));

    // A track added to reach the via keeps its land, until it is undone.
    const kicad::board::Item reaching = board("(segment (start 0 0) (end 0 5) (width 0.2) (layer \"In1.Cu\") (net \"GND\"))").items().front();
    REQUIRE_OK(b.transaction("Route", [&](auto& m) { (void)m.addItem(reaching); }));
    CHECK(!empty(b, "In1.Cu"));
    CHECK(b.undo());
    CHECK(empty(b, "In1.Cu"));
    CHECK(b.redo());
    CHECK(!empty(b, "In1.Cu"));

    // A copy answers as the board does, and changing it changes only its
    // own answer.
    kicad::Board copy{b};
    CHECK(!empty(copy, "In1.Cu"));
    const kicad::ItemId added = copy.itemIds().back();
    REQUIRE_OK(copy.transaction("Unroute", [&](auto& m) { return m.removeItem(added); }));
    CHECK(empty(copy, "In1.Cu"));
    CHECK(!empty(b, "In1.Cu"));

    // The item asked about may be a copy of the board's: it still does not
    // connect to itself.
    const auto alone = board(via);
    const kicad::board::Item self = alone.items().front();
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

TEST_CASE("copper: pads on the layers they list, shaped by their padstack") {
    const auto b = board(
        "(footprint \"L:F\" (layer \"F.Cu\") (at 10 10 90)\n"
        "  (pad \"1\" thru_hole rect (at 3 0) (size 2 1) (drill 0.5) (layers \"*.Cu\") (net \"GND\")\n"
        "    (padstack (mode front_inner_back) (layer \"Inner\" (shape circle) (size 0.5 0.5))))\n"
        "  (pad \"2\" smd circle (at -3 0) (size 1 1) (layers \"F&B.Cu\")))");
    const auto front = b.copperShapes(b.items().front(), "F.Cu", environment);
    REQUIRE_OK(front);
    REQUIRE(front->size() == 2u);
    CHECK((*front)[0].child == 0u && (*front)[1].child == 1u);
    CHECK((*front)[0].net && (*front)[0].net->name == "GND");
    CHECK(!(*front)[1].net);
    // Turned with the footprint: the pad at (3, 0) lands at (10, 13), upright.
    CHECK(near((*front)[0].shape.boundingBox(), 9.5, 12.0, 10.5, 14.0));
    CHECK(linesAndArcs((*front)[1].shape));

    // The inner layer has the padstack's circle, and no outer-only pad.
    const auto inner = b.copperShapes(b.items().front(), "In1.Cu", environment);
    REQUIRE_OK(inner);
    REQUIRE(inner->size() == 1u);
    CHECK(near((*inner)[0].shape.signedArea(), pi / 16));
    CHECK(near(copper(b, "B.Cu").signedArea(), 2.0 + pi / 4));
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

TEST_CASE("copper: items with no copper, and layers and items that have none modelled") {
    const auto target = board("(target plus (at 0 0) (size 5) (width 0.1) (layer \"F.Cu\"))");
    CHECK(copper(target, "F.Cu").loops.empty());

    const auto segment = board("(segment (start 0 0) (end 10 0) (width 0.2) (layer \"F.Cu\"))");
    const auto silk = segment.copperShapes(segment.items().front(), "F.SilkS", environment);
    CHECK(!silk && silk.error().code == kicad::ErrorCode::InvalidArgument);
}

namespace {

    /// A dimension of `type` on F.Cu from (0, 0) to `to`, with `members` and
    /// no text.
    kicad::Board dimension(const std::string& type, const std::string& to, const std::string& members) {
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

#if KICAD_RW_TEST_FONTS

TEST_CASE("copper: text is its glyphs, or its box less them when knocked out") {
    const kicad::Environment fonts{{std::filesystem::path(KICAD_RW_TEST_DATA_DIR) / "fonts"}, false};
    const std::string effects = "(effects (font (face \"KiCad RW Test\") (size 2 2)) (justify left top))";
    const auto text = board("(gr_text \"A\" (at 10 20) (layer \"F.Cu\") " + effects + ")");
    const BRep2d glyphs = copper(text, "F.Cu", fonts);
    REQUIRE(!glyphs.loops.empty());
    CHECK(glyphs.signedArea() > 0.0);
    // A's box runs 0.1 to 1.1 across and is 1.4 high on a baseline 1.6 below the top.
    CHECK(near(glyphs.boundingBox(), 10.1, 20.2, 11.1, 21.6));

    const auto knockout = board("(gr_text \"A\" (at 10 20) (layer \"F.Cu\" knockout) " + effects + ")");
    const auto& item = kicad::get<kicad::board::TextItem>(knockout.items().front());
    const auto box = item.boundingBox(fonts);
    REQUIRE_OK(box);
    const kicad::Vector2d size = box->size();
    CHECK(near(copper(knockout, "F.Cu", fonts).signedArea(), size.x() * size.y() - glyphs.signedArea()));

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
}

#endif

TEST_CASE("copper: Code 39 characters are three wide elements of nine") {
    for (const auto& [character, elements] : kicad::detail::code39Characters) {
        int wideBars = 0;
        int wideSpaces = 0;
        for (int element = 0; element < 9; ++element) {
            if ((elements >> (8 - element)) & 1) {
                ++(element % 2 == 0 ? wideBars : wideSpaces);
            }
        }
        // Two wide bars and a wide space, or three wide spaces.
        CHECK((wideBars == 2 && wideSpaces == 1) || (wideBars == 0 && wideSpaces == 3));
        CHECK(std::ranges::count(kicad::detail::code39Characters, elements, &kicad::detail::Code39Character::elements) == 1);
    }

    // Annex A.1's example: "CODE 39" sums to 113, and 113 mod 43 is 27, R.
    CHECK(kicad::detail::code39Check("CODE 39") == 'R');
    CHECK(kicad::detail::code39Check("1A") == 'B');
    CHECK(kicad::detail::code39Check("%") == '%');

    // The width ISO/IEC 16388 gives, C counting the check character:
    // (C + 2)(3N + 6)X + (C + 1)I, with no quiet zones.
    const auto symbol = kicad::detail::code39("1A", 2.5);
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
    using kicad::detail::code39FullAscii;
    const std::array<std::pair<unsigned char, const char*>, 18> fullAscii{{
        {0, "%U"},   {1, "$A"},   {26, "$Z"},   {27, "%A"},  {31, "%E"},  {'!', "/A"},  {',', "/L"},  {'/', "/O"},  {':', "/Z"},
        {';', "%F"}, {'?', "%J"}, {'@', "%V"},  {'[', "%K"}, {'_', "%O"}, {'`', "%W"},  {'a', "+A"},  {'{', "%P"},  {127, "%T"},
    }};
    for (const auto& [c, code] : fullAscii) {
        CHECK_EQ(code39FullAscii(c), std::string(code));
    }
    for (const char c : std::string("09AZ -.")) {
        CHECK_EQ(code39FullAscii(static_cast<unsigned char>(c)), std::string(1, c));
    }
    // "a*" is +A /J: four characters between start and stop, so as wide as "1AB2".
    const auto lower = kicad::detail::code39("a*", 2.5);
    REQUIRE(lower);
    CHECK(near(lower->width, kicad::detail::code39("1AB2", 2.5)->width));
    CHECK(!kicad::detail::code39("\xC1", 3.0));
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
        const auto& w = kicad::detail::code128Characters[v];
        const std::array<int, 5> derived{w[0] + w[1], w[1] + w[2], w[2] + w[3], w[3] + w[4], w[0] + w[2] + w[4]};
        CHECK(derived == table2[v]);
        CHECK(w[0] + w[1] + w[2] + w[3] + w[4] + w[5] == 11);
    }
    // StopA, the Stop's first six elements read forward.
    const auto& stop = kicad::detail::code128Stop;
    CHECK((std::array<int, 5>{stop[0] + stop[1], stop[1] + stop[2], stop[2] + stop[3], stop[3] + stop[4], stop[0] + stop[2] + stop[4]} ==
           std::array<int, 5>{5, 6, 4, 2, 6}));
}

TEST_CASE("copper: Code 128 code sets and check character") {
    using kicad::detail::code128Values;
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
    const auto symbol = kicad::detail::code128("AIM1234");
    REQUIRE(symbol);
    CHECK(near(symbol->width, 11 * 8 + 13));
    CHECK(!kicad::detail::code128(""));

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
    const auto darkModules = [](const std::string& text, kicad::detail::qr::Level level, bool micro) {
        const auto symbol = kicad::detail::qr::encode(text, level, micro);
        return symbol ? static_cast<double>(std::ranges::count(symbol->modules, true)) : -1.0;
    };
    // Version 1-M: 21 modules, each 1 mm square.
    const auto plain = board("(barcode (at 0 0) (layer \"F.Cu\") (size 21 21) (text \"01234567\") (text_height 1) (type qr) (ecc_level M) (hide yes) "
                             "(knockout no))");
    const BRep2d drawn = copper(plain, "F.Cu");
    const double area = darkModules("01234567", kicad::detail::qr::Level::M, false);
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
    CHECK(near(copper(micro, "F.Cu").signedArea(), darkModules("01234567", kicad::detail::qr::Level::L, true) * 0.25));

    // Text no version holds is taken as the symbol rectangle.
    const auto tooLong = board("(barcode (at 0 0) (layer \"F.Cu\") (size 21 21) (text \"" + std::string(5000, '1') +
                               "\") (text_height 1) (type qr) (ecc_level H) (hide yes) (knockout no))");
    CHECK(near(copper(tooLong, "F.Cu").signedArea(), 21.0 * 21.0));
}

TEST_CASE("copper: Data Matrix barcodes are their dark modules") {
    const auto symbol = kicad::detail::datamatrix::encode("123456");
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
    const auto b = kicad::Board::read(std::filesystem::path(KICAD_RW_TEST_DATA_DIR) / "full.kicad_pcb");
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

#if KICAD_RW_TEST_FONTS

namespace {

    /// A two-by-two table on F.Cu of columns 10 and 20 and rows 5 and 5,
    /// with `border` and `separators`, its first cell spanning `span`.
    kicad::Board table(const std::string& border, const std::string& separators, const std::string& span = "1 1", const std::string& second = "1 1") {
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
    const kicad::Environment fonts{{std::filesystem::path(KICAD_RW_TEST_DATA_DIR) / "fonts"}, false};
    const auto body = [](const std::string& knockout) {
        return "(table (column_count 1) (layer \"F.Cu\") (border (external no) (header no)) (separators (rows no) (cols no))"
               " (column_widths 10) (row_heights 5) (cells (table_cell \"A\" (start 0 0) (end 10 5) (span 1 1) " +
               knockout + " (layer \"F.Cu\") (effects (font (face \"KiCad RW Test\") (size 2 2))))))";
    };
    const BRep2d text = copper(board(body("")), "F.Cu", fonts);
    // A is 1 across and 1.4 high in 2 mm text, centred in the cell.
    CHECK(near(text.signedArea(), 1.4, 1e-9));
    CHECK(near((text.boundingBox().min().x() + text.boundingBox().max().x()) / 2.0, 5.0, 1e-9));
    const BRep2d knocked = copper(board(body("(knockout yes)")), "F.Cu", fonts);
    // The text's box (1.2 by 2) less its glyph, not the whole cell.
    CHECK(near(knocked.signedArea(), 1.2 * 2.0 - 1.4, 1e-9));

    // Words wrap to the cell's width less the pen: "AB AB AB" is 2.6 a word
    // and 5.7 for two, so three lines in a 5 mm cell, and one in a 30 mm one.
    const auto cell = [](const char* width) {
        return "(table (column_count 1) (layer \"F.Cu\") (border (external no) (header no)) (separators (rows no) (cols no))"
               " (column_widths " + std::string(width) + ") (row_heights 20) (cells (table_cell \"AB AB AB\" (start 0 0) (end 5 20) (span 1 1)"
               " (layer \"F.Cu\") (effects (font (face \"KiCad RW Test\") (size 2 2) (thickness 0.2))))))";
    };
    CHECK(near(copper(board(cell("5")), "F.Cu", fonts).boundingBox().size().y(), 2 * 2.4 + 1.4, 1e-9));
    CHECK(near(copper(board(cell("30")), "F.Cu", fonts).boundingBox().size().y(), 1.4, 1e-9));
}

TEST_CASE("copper: dimension text is drawn with its lines") {
    const kicad::Environment fonts{{std::filesystem::path(KICAD_RW_TEST_DATA_DIR) / "fonts"}, false};
    // The text shows the override, placed outside the crossbar (above it,
    // clear of every line) whatever its stored position.
    const std::string text = "(format (override_value \"A\") (units_format 0)) (gr_text \"A\" (at 50 30) (layer \"F.Cu\") (effects (font (face \"KiCad RW Test\") (size 2 2) (thickness 0.2))))";
    const double bare = copper(dimension("aligned", "10 0", "(height 2) " + linearStyle + ")"), "F.Cu").simplified().signedArea();
    const auto withText = board("(dimension (type aligned) (layer \"F.Cu\") (pts (xy 0 0) (xy 10 0)) (height 2) " + linearStyle + ") " + text + ")");
    const BRep2d drawn = copper(withText, "F.Cu", fonts);
    CHECK(near(drawn.simplified().signedArea(), bare + 1.4, 1e-6));
    // Centred one text height and pen (2.2) above the crossbar at y 2: the
    // glyph's top, 1.4 above a baseline 0.6 below that centre, is at -1.
    CHECK(near(drawn.boundingBox().min().y(), -1.0, 1e-9));
    CHECK(near(drawn.boundingBox().max().x(), 10.1, 1e-9));

    // Inline, the crossbar is broken around the text.
    const auto inlined = board("(dimension (type aligned) (layer \"F.Cu\") (pts (xy 0 0) (xy 10 0)) (height 2) " + linearStyle +
                               " (text_position_mode 1)) (format (override_value \"A\")) (gr_text \"A\" (at 50 20) (layer \"F.Cu\") (effects (font (face \"KiCad RW Test\") (size 2 2) (thickness 0.2)))))");
    CHECK(copper(inlined, "F.Cu", fonts).simplified().signedArea() < bare + 1.4 - 0.1);
}

#endif

#if KICAD_RW_TEST_FONTS

TEST_CASE("copper: leader text is its override, by default Leader") {
    const kicad::Environment fonts{{std::filesystem::path(KICAD_RW_TEST_DATA_DIR) / "fonts"}, false};
    const auto leader = [](const std::string& format, const std::string& face) {
        return board("(dimension (type leader) (layer \"F.Cu\") (pts (xy 0 0) (xy 5 0)) " + format +
                     " (style (thickness 0.2) (arrow_length 1) (text_frame 0)) (gr_text \"stale\" (at 20 0) (layer \"F.Cu\") (effects (font " + face +
                     " (size 2 2) (thickness 0.2)))))");
    };
    // The override, not the stored literal (which the test font cannot draw).
    const BRep2d override = copper(leader("(format (override_value \"AB\") (units_format 0))", "(face \"KiCad RW Test\")"), "F.Cu", fonts);
    CHECK(override.simplified().signedArea() > 1.4 + 1.4);
    // With none, "Leader", in the default font.
    const auto plain = leader("", "");
    REQUIRE_OK(plain.copperShape(plain.items().front(), "F.Cu", environment));
}

#endif

TEST_CASE("copper: dimension text shows the measured value by its format") {
    using kicad::board::DimensionFormat;
    const auto shown = [](DimensionFormat format, double measured) {
        return kicad::detail::dimensionValue(format, measured);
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
    kicad::Text text;
    text.font.height = 2.0;
    text.font.width = 1.6;
    CHECK(near(kicad::detail::textPen(text), 0.2, 1e-12));  // an eighth of the width
    text.font.bold = true;
    CHECK(near(kicad::detail::textPen(text), 0.32, 1e-12));  // a fifth, bold
    text.font.thickness = 0.24;
    CHECK(near(kicad::detail::textPen(text), 0.24, 1e-12));  // as held, not multiplied again
    text.font.thickness = 1e-6;
    CHECK(near(kicad::detail::textPen(text), 0.32, 1e-12));  // one nanometre counts as none
    text.font.thickness = 1.0;
    CHECK(near(kicad::detail::textPen(text), 0.4, 1e-12));  // at most a quarter of 1.6
}

#if KICAD_RW_TEST_FONTS

TEST_CASE("copper: barcode text is its glyphs below the symbol") {
    const auto qr = [](const std::string& rest) {
        return board("(barcode (at 0 0) (layer \"F.Cu\") (size 21 21) (text \"01234567\") (text_height 1) (type qr) (ecc_level M) " + rest + ")");
    };
    const double modules = copper(qr("(hide yes) (knockout no)"), "F.Cu").signedArea();

    // The text in the default font, 1 mm tall and wide with a 0.125 pen.
    kicad::Text text;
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
