/// @file
/// Refilling zones: which zones are filled and in what order, writing the
/// results back, abandoning a refill when the board changes, and the fills
/// themselves.
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <numbers>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "Detail/EmbeddedData.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Board/Item.hpp"
#include "QiCad/Board/ZoneItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Footprint.hpp"
#include "QiCad/CustomRules.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Geometry/Arc.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/Circle.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/ZoneIterator.hpp"
#include "TestFramework.hpp"

using qicad::geo::BRep2d;

namespace {

    /// Zones named for their priority, the "fp" one inside a footprint.
    constexpr const char* zonedBoard = R"((kicad_pcb (version 20260206) (generator "test")
        (zone (net "A") (layer "F.Cu") (name "p1") (priority 1) (polygon (pts (xy 0 0) (xy 1 0) (xy 1 1))))
        (zone (net "B") (layer "F.Cu") (name "p0") (polygon (pts (xy 0 0) (xy 1 0) (xy 1 1))))
        (footprint "Zoned" (layer "F.Cu") (at 0 0)
            (zone (layer "F.Cu") (name "fp") (priority 2) (polygon (pts (xy 0 0) (xy 1 0) (xy 1 1)))))
        (zone (net "C") (layer "F.Cu") (name "p3") (priority 3) (polygon (pts (xy 0 0) (xy 1 0) (xy 1 1))))
        (zone (net "D") (layer "F.Cu") (name "p1b") (priority 1) (polygon (pts (xy 0 0) (xy 1 0) (xy 1 1))))))";

    const qicad::Environment environment;

    /// Collects a refill's completions, for waiting on from the test's thread.
    struct Collector {
        std::mutex mutex;
        std::condition_variable changed;
        std::vector<qicad::board::ZoneFillResult> results;
        std::vector<qicad::Error> errors;

        qicad::board::ZoneFillCompletion completion() {
            return [this](qicad::Result<qicad::board::ZoneFillResult> result) {
                const std::lock_guard lock(mutex);
                if (result) {
                    results.push_back(std::move(*result));
                } else {
                    errors.push_back(std::move(result.error()));
                }
                changed.notify_all();
            };
        }

        /// Wait until `count` results or an error have arrived.
        bool waitFor(std::size_t count) {
            std::unique_lock lock(mutex);
            return changed.wait_for(lock, std::chrono::seconds(60), [&] { return results.size() >= count || !errors.empty(); });
        }
    };

    std::vector<std::string> namesOf(qicad::Board& board, const std::vector<qicad::board::ZoneFillResult>& results) {
        std::vector<std::string> names;
        for (const auto& result : results) {
            const auto zone = board.applyZoneFill(result);
            names.push_back(zone ? (*zone)->name : "error");
        }
        return names;
    }

    const qicad::board::ZoneItem& zoneNamed(const qicad::Board& board, const std::string& name) {
        for (const auto& zone : board.zones()) {
            if (zone.name == name) {
                return zone;
            }
        }
        throw std::logic_error("no zone named " + name);
    }

    /// A board with two copper layers, Edge.Cuts and the nets GND and VCC,
    /// holding `body`.
    qicad::Board board(const std::string& body, const std::string& version = "20260206") {
        auto parsed = qicad::Board::parse(
            "(kicad_pcb (version " + version + ")\n"
            "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (25 \"Edge.Cuts\" user))\n"
            "  (net 0 \"\") (net 1 \"GND\") (net 2 \"VCC\")\n" +
            body + ")");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsed.error().message);
            return qicad::Board{};
        }
        return std::move(*parsed);
    }

    /// `b` with every zone refilled and the results written back.
    void refill(qicad::Board& b, const qicad::Environment& under = environment, const qicad::CustomRules* rules = nullptr) {
        Collector collector;
        b.refillZones(under, rules, collector.completion());
        const std::size_t count = static_cast<std::size_t>(std::ranges::count_if(b.zones(), [](const qicad::board::ZoneItem& zone) {
            return !zone.keepout && !(zone.placement && zone.placement->enabled);
        }));
        REQUIRE(collector.waitFor(count));
        REQUIRE(collector.errors.empty());
        for (const auto& result : collector.results) {
            REQUIRE_OK(b.applyZoneFill(result));
        }
    }

    /// The fill of the top-level zone `name` on `layer`, in board coordinates.
    BRep2d fillOf(const qicad::Board& b, const std::string& name, const std::string& layer = "F.Cu") {
        for (const auto& item : b.items()) {
            if (const auto* zone = qicad::getIf<qicad::board::ZoneItem>(&item); zone && zone->name == name) {
                auto shape = b.copperShape(item, layer, environment);
                REQUIRE_OK(shape);
                return *shape;
            }
        }
        throw std::logic_error("no zone named " + name);
    }

    bool near(double a, double b, double tolerance = 1e-6) {
        return std::abs(a - b) < tolerance;
    }

    /// The metadata of the zone whose UUID is "z", `settings`, as a board's file embeds it.
    std::string zoneSettings(const std::string& settings) {
        const auto file = qicad::detail::embeddedFile("qicad_metadata.json", qicad::EmbeddedFileType::Other, "{\"zone_settings\": {\"z\": " + settings + "}}");
        std::string text = "(embedded_files (file (name \"" + file.name + "\") (type other) (data |";
        for (const auto& chunk : *file.data) {
            text += chunk + " ";
        }
        return text + "|) (checksum \"" + *file.checksum + "\")))";
    }

    /// A zone on F.Cu over the rectangle (x0, y0)-(x1, y1).
    std::string zone(const std::string& net, const std::string& name, double x0, double y0, double x1, double y1, const std::string& more = "") {
        const auto n = [](double v) { return std::to_string(v); };
        return "(zone (net \"" + net + "\") (layer \"F.Cu\") (name \"" + name + "\") " + more + " (polygon (pts (xy " + n(x0) + " " + n(y0) + ") (xy " +
               n(x1) + " " + n(y0) + ") (xy " + n(x1) + " " + n(y1) + ") (xy " + n(x0) + " " + n(y1) + "))))\n";
    }

    qicad::Project project(const std::string& json) {
        auto parsed = qicad::Project::parse(json);
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the project does not parse: " + parsed.error().message);
            return qicad::Project{};
        }
        return std::move(*parsed);
    }

    qicad::CustomRules rules(const std::string& text) {
        auto parsed = qicad::CustomRules::parse("(version 1)\n" + text);
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the rules do not parse: " + parsed.error().message);
            return qicad::CustomRules{};
        }
        return std::move(*parsed);
    }

    bool hasArc(const BRep2d& shape) {
        return std::ranges::any_of(shape.loops, [](const BRep2d::Loop& loop) {
            return std::ranges::any_of(loop.edges, [](const BRep2d::Edge& edge) { return std::holds_alternative<qicad::geo::Arc2d>(edge); });
        });
    }

}  // namespace

TEST_CASE("zone filling: every zone is filled, highest priority first, ties in item order") {
    auto board = qicad::Board::parse(zonedBoard);
    REQUIRE_OK(board);
    Collector collector;
    board->refillZones(environment, nullptr, collector.completion());
    REQUIRE(collector.waitFor(5));
    CHECK(collector.errors.empty());
    CHECK(namesOf(*board, collector.results) == (std::vector<std::string>{"p3", "fp", "p1", "p1b", "p0"}));
}

TEST_CASE("zone filling: one zone brings the zones of lower priority with it, unless asked not to") {
    auto board = qicad::Board::parse(zonedBoard);
    REQUIRE_OK(board);
    {
        Collector collector;
        board->refillZone(zoneNamed(*board, "fp"), environment, nullptr, collector.completion());
        REQUIRE(collector.waitFor(4));
        CHECK(namesOf(*board, collector.results) == (std::vector<std::string>{"fp", "p1", "p1b", "p0"}));
    }
    {
        Collector collector;
        board->refillZone(zoneNamed(*board, "p1"), environment, nullptr, collector.completion(), false);
        REQUIRE(collector.waitFor(1));
        CHECK(namesOf(*board, collector.results) == (std::vector<std::string>{"p1"}));
    }
}

TEST_CASE("zone filling: a list of zones brings those below the highest of them") {
    auto board = qicad::Board::parse(zonedBoard);
    REQUIRE_OK(board);
    Collector collector;
    auto named = board->zones();
    // The zones from "p0" (item 1) on: p0, fp, p3, p1b.
    ++named;
    board->refillZones(named, environment, nullptr, collector.completion());
    REQUIRE(collector.waitFor(5));
    CHECK(namesOf(*board, collector.results) == (std::vector<std::string>{"p3", "fp", "p1", "p1b", "p0"}));
}

TEST_CASE("zone filling: teardrops first, then priority, then the later UUID") {
    auto b = qicad::Board::parse(R"((kicad_pcb (version 20260206) (generator "test")
        (zone (net "A") (layer "F.Cu") (uuid "00000000-0000-0000-0000-000000000001") (name "early") (priority 1) (polygon (pts (xy 0 0) (xy 1 0) (xy 1 1))))
        (zone (net "B") (layer "F.Cu") (uuid "00000000-0000-0000-0000-000000000002") (name "late") (priority 1) (polygon (pts (xy 0 0) (xy 1 0) (xy 1 1))))
        (zone (net "C") (layer "F.Cu") (uuid "00000000-0000-0000-0000-000000000003") (name "teardrop") (attr (teardrop (type padvia)))
            (polygon (pts (xy 0 0) (xy 1 0) (xy 1 1))))
        (zone (layer "F.Cu") (name "keepout") (keepout (tracks allowed) (vias allowed) (pads allowed) (copperpour not_allowed) (footprints allowed))
            (polygon (pts (xy 0 0) (xy 1 0) (xy 1 1))))))");
    REQUIRE_OK(b);
    Collector collector;
    b->refillZones(environment, nullptr, collector.completion());
    REQUIRE(collector.waitFor(3));
    CHECK(namesOf(*b, collector.results) == (std::vector<std::string>{"teardrop", "late", "early"}));
}

TEST_CASE("zone filling: a zone not on the board fails at once") {
    auto board = qicad::Board::parse(zonedBoard);
    REQUIRE_OK(board);
    const qicad::board::ZoneItem stranger;
    Collector collector;
    board->refillZone(stranger, environment, nullptr, collector.completion());
    REQUIRE(collector.errors.size() == 1);
    CHECK(collector.errors[0].code == qicad::ErrorCode::InvalidArgument);
}

TEST_CASE("zone filling: results replace the fills of top-level and footprint zones, which is no edit") {
    auto board = qicad::Board::parse(zonedBoard);
    REQUIRE_OK(board);
    Collector collector;
    board->refillZones(environment, nullptr, collector.completion());
    REQUIRE(collector.waitFor(5));
    for (auto result : collector.results) {
        qicad::board::FilledPolygon fill;
        fill.layer = "F.Cu";
        result.filledPolygons = {fill};
        REQUIRE_OK(board->applyZoneFill(result));
    }
    for (const auto& zone : board->zones()) {
        REQUIRE(board->filledPolygons(zone).size() == 1);
        CHECK_EQ(board->filledPolygons(zone)[0].layer, std::string("F.Cu"));
    }
    // Nothing to undo, and the board has not moved on, though it would now
    // write something else.
    CHECK(!board->canUndo());
    CHECK(board->documentModificationState());
    CHECK(board->filledPolygons(zoneNamed(*board, "p0")).size() == 1);
}

TEST_CASE("zone filling: a fill stays through an undo of an edit, as it stays through the edit") {
    auto board = qicad::Board::parse(zonedBoard);
    REQUIRE_OK(board);
    REQUIRE_OK(board->transaction("Edit", [](qicad::Mutable<qicad::Board>& change) { change.setVersion(1); }));
    Collector collector;
    board->refillZones(environment, nullptr, collector.completion());
    REQUIRE(collector.waitFor(5));
    for (auto result : collector.results) {
        qicad::board::FilledPolygon fill;
        fill.layer = "F.Cu";
        result.filledPolygons = {fill};
        REQUIRE_OK(board->applyZoneFill(result));
    }
    CHECK(board->undo());
    CHECK(board->filledPolygons(zoneNamed(*board, "p0")).size() == 1);
}

TEST_CASE("zone filling: a change to the board refuses the remaining results") {
    auto board = qicad::Board::parse(zonedBoard);
    REQUIRE_OK(board);
    Collector collector;
    board->refillZones(environment, nullptr, collector.completion());
    REQUIRE(collector.waitFor(5));
    REQUIRE_OK(board->applyZoneFill(collector.results[0]));
    REQUIRE_OK(board->transaction("Edit", [](qicad::Mutable<qicad::Board>& change) { change.setVersion(1); }));
    const auto refused = board->applyZoneFill(collector.results[1]);
    REQUIRE(!refused);
    CHECK(refused.error().code == qicad::ErrorCode::DocumentChanged);
    // Once refused, the refill stays abandoned.
    CHECK(!board->applyZoneFill(collector.results[2]));
}

TEST_CASE("zone filling: the outline, smoothed, and clipped to the board edge") {
    // Alone, a zone fills its outline exactly (with no minimum width to
    // round its corners).
    auto plain = board(zone("GND", "z", 0, 0, 10, 10, "(min_thickness 0)"));
    refill(plain);
    CHECK(near(fillOf(plain, "z").signedArea(), 100));
    CHECK(fillOf(plain, "z", "B.Cu").loops.empty());

    // Chamfered corners lose a triangle each; filleted ones keep their arcs.
    auto chamfered = board(zone("GND", "z", 0, 0, 10, 10, "(min_thickness 0) (fill yes (smoothing chamfer) (radius 1))"));
    refill(chamfered);
    CHECK(near(fillOf(chamfered, "z").signedArea(), 100 - 4 * 0.5));
    auto filleted = board(zone("GND", "z", 0, 0, 10, 10, "(min_thickness 0) (fill yes (smoothing fillet) (radius 1))"));
    refill(filleted);
    CHECK(near(fillOf(filleted, "z").signedArea(), 100 - 4 + std::numbers::pi));
    CHECK(hasArc(filleted.filledPolygons(zoneNamed(filleted, "z")).at(0).shape));

    // Clipped to the board, and kept the edge clearance from its Edge.Cuts
    // shapes: 0.5 built in, else the project's, and half their stroke for
    // the legacy -0.01.
    const std::string edge = "(gr_rect (start 0 0) (end 20 10) (layer \"Edge.Cuts\") (stroke (width 0.1)))\n";
    auto edged = board(edge + zone("GND", "z", -5, -5, 25, 15, "(min_thickness 0)"));
    refill(edged);
    CHECK(near(fillOf(edged, "z").signedArea(), 19 * 9));
    const auto withEdge = [&](const std::string& clearance) {
        const qicad::Project p = project(R"({"board": {"design_settings": {"rules": {"min_copper_edge_clearance": )" + clearance + "}}}}");
        qicad::Environment under;
        under.project = &p;
        auto b = board(edge + zone("GND", "z", -5, -5, 25, 15, "(min_thickness 0)"));
        refill(b, under);
        return fillOf(b, "z").signedArea();
    };
    CHECK(near(withEdge("1"), 18 * 8));
    CHECK(near(withEdge("-0.01"), 19.9 * 9.9));
    // Open Edge.Cuts lines meeting within 0.01 mm close the outline.
    auto lines = board("(gr_line (start 0 0) (end 20 0) (layer \"Edge.Cuts\") (stroke (width 0)))\n"
                       "(gr_line (start 20.005 0) (end 20 10) (layer \"Edge.Cuts\") (stroke (width 0)))\n"
                       "(gr_line (start 20 10) (end 0 10) (layer \"Edge.Cuts\") (stroke (width 0)))\n"
                       "(gr_line (start 0 10.005) (end 0 0) (layer \"Edge.Cuts\") (stroke (width 0)))\n" +
                       zone("GND", "z", -5, -5, 25, 15, "(min_thickness 0)"));
    refill(lines);
    CHECK(fillOf(lines, "z").boundingBox().max().x() < 20);
}

TEST_CASE("zone filling: other nets' copper and holes are cleared, curves kept") {
    // A VCC track across a GND zone, and a non-plated hole.
    const std::string items = "(segment (start 2 5) (end 18 5) (width 0.5) (layer \"F.Cu\") (net \"VCC\"))\n"
                              "(footprint \"H\" (layer \"F.Cu\") (at 10 8) (pad \"\" np_thru_hole circle (at 0 0) (size 1 1) (drill 1) (layers \"*.Cu\")))\n";
    auto b = board(items + zone("GND", "z", 0, 0, 20, 10, "(min_thickness 0)"));
    refill(b);
    const BRep2d fill = fillOf(b, "z");
    const BRep2d track = qicad::geo::Line2d{{2, 5}, {18, 5}}.strokeBrep(0.5);
    CHECK(fill.intersected(track.expanded(0.499)).loops.empty());
    CHECK(fill.intersected(qicad::geo::Circle2d{{10, 8}, 0.749}.brep()).loops.empty());
    // The track's stroke grown by the built-in zone clearance of 0.5 (a 16
    // by 1.5 band with round ends), and the hole by the built-in hole
    // clearance of 0.25.
    const double cleared = 16 * 1.5 + std::numbers::pi * 0.75 * 0.75 + std::numbers::pi * 0.75 * 0.75;
    CHECK(near(fill.signedArea(), 200 - cleared, 1e-5));
    CHECK(hasArc(b.filledPolygons(zoneNamed(b, "z")).at(0).shape));

    // The project's hole clearance.
    const qicad::Project holes = project(R"({"board": {"design_settings": {"rules": {"min_hole_clearance": 1}}}})");
    qicad::Environment under;
    under.project = &holes;
    auto drilled = board(items + zone("GND", "z", 0, 0, 20, 10, "(min_thickness 0)"));
    refill(drilled, under);
    CHECK(near(fillOf(drilled, "z").signedArea(), 200 - 16 * 1.5 - std::numbers::pi * 0.75 * 0.75 - std::numbers::pi * 1.5 * 1.5, 1e-5));
}

TEST_CASE("zone filling: copper graphics are cleared only by a rule") {
    const std::string line = "(gr_line (start 2 5) (end 18 5) (layer \"F.Cu\") (stroke (width 0.5)))\n";
    auto plain = board(line + zone("GND", "z", 0, 0, 20, 10, "(min_thickness 0)"));
    refill(plain);
    CHECK(near(fillOf(plain, "z").signedArea(), 200));
    const qicad::CustomRules r = rules("(rule \"graphics\" (constraint clearance (min 0.5mm)) (condition \"A.Type == 'Graphic'\"))");
    auto ruled = board(line + zone("GND", "z", 0, 0, 20, 10, "(min_thickness 0)"));
    refill(ruled, environment, &r);
    CHECK(near(fillOf(ruled, "z").signedArea(), 200 - 16 * 1.5 - std::numbers::pi * 0.75 * 0.75, 1e-5));
}

TEST_CASE("zone filling: pads of the zone's net connect solidly, not at all, or by thermal reliefs") {
    const auto withPad = [](const std::string& connection) {
        return board("(footprint \"P\" (layer \"F.Cu\") (at 10 5) (pad \"1\" smd rect (at 0 0) (size 2 2) (layers \"F.Cu\") (net \"GND\") " + connection +
                     "))\n" + zone("GND", "z", 0, 0, 20, 10, "(connect_pads (clearance 0.5)) (min_thickness 0.25) (fill yes (thermal_gap 0.5) (thermal_bridge_width 0.5))"));
    };
    const BRep2d land = qicad::geo::Box2d{{9, 4}, {11, 6}}.brep();

    auto solid = withPad("(zone_connect 2)");
    refill(solid);
    CHECK(land.subtracted(fillOf(solid, "z")).loops.empty());

    auto none = withPad("(zone_connect 0)");
    refill(none);
    CHECK(fillOf(none, "z").intersected(land.expanded(0.499)).loops.empty());

    // Thermal reliefs: four spokes 0.5 wide cross the 0.5 gap round the land.
    // With no settings, a zone's are the built-in 0.5 gap, 0.5 spokes and
    // 0.25 minimum width.
    auto thermal = withPad("");
    refill(thermal);
    const BRep2d fill = fillOf(thermal, "z");
    const BRep2d ring = land.expanded(0.5).subtracted(land);
    CHECK(near(fill.intersected(ring).signedArea(), 4 * 0.5 * 0.5, 1e-6));
    CHECK(!fill.intersected(land).loops.empty());
    // Turned by its own angle, the spokes cross the corners instead.
    auto turned = withPad("(thermal_bridge_angle 45)");
    refill(turned);
    const BRep2d diagonal = fillOf(turned, "z");
    CHECK(diagonal.intersected(ring).intersected(qicad::geo::Box2d{{11.05, 4.9}, {11.45, 5.1}}.brep()).loops.empty());
    CHECK(!diagonal.intersected(ring).intersected(qicad::geo::Circle2d{{11.3, 6.3}, 0.2}.brep()).loops.empty());
    // Spokes narrower than the minimum width are filtered away like any other
    // copper (but for a sliver where each met the fill), leaving the pad
    // unreached.
    auto thin = board("(footprint \"P\" (layer \"F.Cu\") (at 10 5) (pad \"1\" smd rect (at 0 0) (size 2 2) (layers \"F.Cu\") (net \"GND\")))\n" +
                      zone("GND", "z", 0, 0, 20, 10, "(min_thickness 0.25) (fill yes (thermal_gap 0.5) (thermal_bridge_width 0.1))"));
    refill(thin);
    CHECK(fillOf(thin, "z").intersected(land.expanded(0.45)).loops.empty());
    auto defaults = board("(footprint \"P\" (layer \"F.Cu\") (at 10 5) (pad \"1\" smd rect (at 0 0) (size 2 2) (layers \"F.Cu\") (net \"GND\")))\n" +
                          zone("GND", "z", 0, 0, 20, 10));
    refill(defaults);
    CHECK(near(fillOf(defaults, "z").intersected(ring).signedArea(), 4 * 0.5 * 0.5, 1e-6));
}

TEST_CASE("zone filling: thermal reliefs have as many spokes as the zone asks for") {
    const BRep2d ring = qicad::geo::Box2d{{9, 4}, {11, 6}}.brep().expanded(0.5).subtracted(qicad::geo::Box2d{{9, 4}, {11, 6}}.brep());
    const auto filled = [](const std::string& count) {
        auto b = board("(footprint \"P\" (layer \"F.Cu\") (at 10 5) (pad \"1\" smd rect (at 0 0) (size 2 2) (layers \"F.Cu\") (net \"GND\")))\n" +
                       zone("GND", "z", 0, 0, 20, 10, "(uuid \"z\") (min_thickness 0.25)") + zoneSettings("{\"thermal_spoke_count\": " + count + "}"));
        refill(b);
        return fillOf(b, "z");
    };
    for (const int count : {1, 2, 4}) {
        CHECK(near(filled(std::to_string(count)).intersected(ring).signedArea(), count * 0.5 * 0.5, 1e-6));
    }
    // Two are opposite each other, at the pad's own angle.
    const BRep2d two = filled("2");
    CHECK(two.windingAt({10, 3.75}) != 0);
    CHECK(two.windingAt({10, 6.25}) != 0);
    CHECK(two.windingAt({8.75, 5}) == 0);
    CHECK(filled("3").intersected(ring).components().size() == 3);
}

TEST_CASE("zone filling: settings the format has no member for are kept in the board's metadata") {
    auto b = board(zone("GND", "z", 0, 0, 10, 10, "(uuid \"z\") (fill yes (hatch_gap 1.5))") + "(property \"NAME\" \"value\")" +
                   zoneSettings("{\"thermal_spoke_count\": 3, \"further_hatch_gaps\": [2, 0.75]}"));
    REQUIRE(zoneNamed(b, "z").fill.has_value());
    CHECK(zoneNamed(b, "z").fill->thermalSpokeCount == 3);
    CHECK((zoneNamed(b, "z").fill->furtherHatchGaps == std::vector<double>{2, 0.75}));
    CHECK(b.embeddedFiles().empty());
    const auto text = b.serialize();
    REQUIRE_OK(text);
    auto again = qicad::Board::parse(*text);
    REQUIRE_OK(again);
    CHECK((zoneNamed(*again, "z").fill == zoneNamed(b, "z").fill));
    CHECK(again->properties().size() == 1);
    CHECK(again->embeddedFiles().empty());
    // What cannot be one is left out, and the other kept.
    for (const std::string count : {"0", "-2", "2.5", "\"3\"", "null", "18446744073709551615"}) {
        auto bad = board(zone("GND", "z", 0, 0, 10, 10, "(uuid \"z\")") + zoneSettings("{\"thermal_spoke_count\": " + count + ", \"further_hatch_gaps\": [2]}"));
        REQUIRE(zoneNamed(bad, "z").fill.has_value());
        CHECK(!zoneNamed(bad, "z").fill->thermalSpokeCount);
        CHECK_EQ(zoneNamed(bad, "z").fill->furtherHatchGaps.size(), 1U);
    }
    for (const std::string gaps : {"[]", "2", "[2, -1]", "[2, \"1\"]"}) {
        auto bad = board(zone("GND", "z", 0, 0, 10, 10, "(uuid \"z\")") + zoneSettings("{\"further_hatch_gaps\": " + gaps + "}"));
        CHECK(!zoneNamed(bad, "z").fill.has_value());
    }
    CHECK(!zoneNamed(board(zone("GND", "z", 0, 0, 10, 10, "(uuid \"z\")") + zoneSettings("[1]")), "z").fill.has_value());
}

TEST_CASE("zone filling: a zone is filled to its outline's curves") {
    auto b = board(zone("GND", "z", 0, 0, 10, 10, "(min_thickness 0)"));
    auto curved = zoneNamed(b, "z");
    BRep2d shape;
    shape.loops.emplace_back().edges = {qicad::geo::Line2d{{0, 0}, {10, 0}}, qicad::geo::Bezier2d{{10, 0}, {16, 4}, {14, 9}, {10, 10}},
                                        qicad::geo::Line2d{{10, 10}, {0, 0}}};
    curved.polygons.front().shape = shape;
    REQUIRE_OK(b.transaction("Edit", [&](auto& m) { return m.replaceItem(b.itemIds().front(), curved); }));
    refill(b);
    CHECK(near(fillOf(b, "z").signedArea(), shape.signedArea(), 1e-6));
}

TEST_CASE("zone filling: islands are removed, kept, or all kept when nothing connects") {
    // A VCC track cuts the zone in two; a GND via is in the left half.
    const std::string track = "(segment (start 10 -1) (end 10 11) (width 0.5) (layer \"F.Cu\") (net \"VCC\"))\n";
    const std::string via = "(via (at 5 5) (size 0.8) (drill 0.4) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))\n";
    auto removed = board(track + via + zone("GND", "z", 0, 0, 20, 10, "(connect_pads (clearance 0.5)) (fill yes (island_removal_mode 0))"));
    refill(removed);
    REQUIRE(removed.filledPolygons(zoneNamed(removed, "z")).size() == 1);
    CHECK(fillOf(removed, "z").boundingBox().max().x() < 10);

    auto kept = board(track + via + zone("GND", "z", 0, 0, 20, 10, "(connect_pads (clearance 0.5)) (fill yes (island_removal_mode 1))"));
    refill(kept);
    const auto& fills = kept.filledPolygons(zoneNamed(kept, "z"));
    REQUIRE(fills.size() == 2);
    CHECK(fills[0].island != fills[1].island);

    auto unconnected = board(track + zone("GND", "z", 0, 0, 20, 10, "(connect_pads (clearance 0.5))"));
    refill(unconnected);
    const auto& pour = unconnected.filledPolygons(zoneNamed(unconnected, "z"));
    REQUIRE(pour.size() == 2);
    CHECK((!pour[0].island && !pour[1].island));
}

TEST_CASE("zone filling: higher zones and keepouts take their area") {
    auto b = board(zone("VCC", "high", 0, 0, 10, 10, "(priority 1) (min_thickness 0)") + zone("GND", "low", 0, 0, 20, 10, "(min_thickness 0)") +
                   "(zone (layer \"F.Cu\") (name \"keepout\") (keepout (tracks allowed) (vias allowed) (pads allowed) (copperpour not_allowed) "
                   "(footprints allowed)) (polygon (pts (xy 18 0) (xy 20 0) (xy 20 10) (xy 18 10))))\n");
    refill(b);
    CHECK(near(fillOf(b, "high").signedArea(), 100));
    // The high zone's fill grown by 0.5, and the keepout, are taken away.
    CHECK(near(fillOf(b, "low").signedArea(), 200 - 10 * 10.5 - 20));
    CHECK(fillOf(b, "low").intersected(fillOf(b, "high").expanded(0.499)).loops.empty());

    // A higher zone of the same net takes what it covers, with no clearance.
    auto same = board(zone("GND", "high", 0, 0, 10, 10, "(priority 1) (min_thickness 0)") + zone("GND", "low", 0, 0, 20, 10, "(min_thickness 0)"));
    refill(same);
    CHECK(near(fillOf(same, "high").signedArea(), 100));
    CHECK(near(fillOf(same, "low").signedArea(), 100));
}

TEST_CASE("zone filling: each layer's fill gives way only to the zones above it there") {
    // The layers are filled at once, each zone after those above it on the
    // layer: a zone on both layers is cut on each by the zone above it there
    // alone, the same however often it is refilled.  A rule on a
    // footprint's component class clears its pad on both layers, both
    // asking for the class at once.
    const std::string zones =
        "(zone (net \"GND\") (layers \"F.Cu\" \"B.Cu\") (name \"low\") (min_thickness 0) (polygon (pts (xy 0 0) (xy 20 0) (xy 20 10) (xy 0 10))))\n" +
        zone("VCC", "front", 15, 0, 20, 10, "(priority 2) (min_thickness 0)") +
        "(zone (net \"VCC\") (layer \"B.Cu\") (name \"back\") (priority 1) (min_thickness 0) (polygon (pts (xy 0 0) (xy 10 0) (xy 10 10) (xy 0 10))))\n"
        "(footprint \"P\" (layer \"F.Cu\") (at 12.5 5) (component_classes (class \"HV\"))\n"
        "  (pad \"1\" thru_hole circle (at 0 0) (size 1 1) (drill 0.5) (layers \"*.Cu\") (net \"VCC\")))\n";
    const qicad::CustomRules r = rules("(rule \"hv\" (constraint clearance (min 1mm)) (condition \"A.hasComponentClass('HV')\"))");
    auto b = board(zones);
    refill(b, environment, &r);
    CHECK(near(fillOf(b, "front").signedArea(), 50));
    CHECK(near(fillOf(b, "back", "B.Cu").signedArea(), 100));
    CHECK(fillOf(b, "back").loops.empty());
    // Each higher zone's fill grown by 0.5 is taken away on its own layer,
    // and the pad grown by the rule's 1 on both.
    const double pad = std::numbers::pi * 1.5 * 1.5;
    CHECK(near(fillOf(b, "low").signedArea(), 200 - 5.5 * 10 - pad));
    CHECK(near(fillOf(b, "low", "B.Cu").signedArea(), 200 - 10.5 * 10 - pad));
    for (int again = 0; again < 3; ++again) {
        auto refilled = board(zones);
        refill(refilled, environment, &r);
        for (const char* name : {"low", "front", "back"}) {
            CHECK(refilled.filledPolygons(zoneNamed(refilled, name)) == b.filledPolygons(zoneNamed(b, name)));
        }
    }
}

TEST_CASE("zone filling: copper narrower than the minimum thickness goes") {
    // Two squares joined by a neck 0.2 wide: the neck goes, the squares'
    // corners are rounded by half the minimum, and a little is kept where
    // the neck joined.
    auto b = board(
        "(zone (net \"GND\") (layer \"F.Cu\") (name \"z\") (min_thickness 0.5) (polygon (pts (xy 0 0) (xy 4 0) (xy 4 1.9) (xy 6 1.9) (xy 6 0) (xy 10 0) "
        "(xy 10 4) (xy 6 4) (xy 6 2.1) (xy 4 2.1) (xy 4 4) (xy 0 4))))\n");
    refill(b);
    CHECK(b.filledPolygons(zoneNamed(b, "z")).size() == 2);
    const BRep2d fill = fillOf(b, "z");
    CHECK(fill.windingAt({5, 2}) == 0);
    CHECK(fill.signedArea() > 32 - 8 * 0.25 * 0.25 * (1 - std::numbers::pi / 4));
    CHECK(fill.signedArea() < 32);
}

TEST_CASE("zone filling: a footprint's zone is filled in its frame") {
    // The file gives the zone in board coordinates, (0, 0) to (4, 2).
    auto b = board("(footprint \"Z\" (layer \"F.Cu\") (at 10 10 90)\n"
                   "  (zone (net \"GND\") (layer \"F.Cu\") (name \"fp\") (min_thickness 0) (polygon (pts (xy 0 0) (xy 4 0) (xy 4 2) (xy 0 2)))))\n");
    refill(b);
    const auto& footprint = qicad::get<qicad::board::FootprintInstanceItem>(b.items().at(0));
    const auto& zone = qicad::get<qicad::board::ZoneItem>(footprint.footprint.items.back());
    const auto& polygons = b.filledPolygons(zone);
    REQUIRE(polygons.size() == 1);
    const auto fill = polygons[0].shape.boundingBox();
    const auto outline = zone.polygons.at(0).shape.boundingBox();
    CHECK(near(polygons[0].shape.signedArea(), 8));
    CHECK((near(fill.min().x(), outline.min().x()) && near(fill.min().y(), outline.min().y())));
    CHECK((near(fill.max().x(), outline.max().x()) && near(fill.max().y(), outline.max().y())));
    const auto copper = b.copperShape(b.items().at(0), "F.Cu", environment);
    REQUIRE_OK(copper);
    CHECK(near(copper->signedArea(), 8));
    const auto box = copper->boundingBox();
    CHECK((near(box.min().x(), 0) && near(box.min().y(), 0) && near(box.max().x(), 4) && near(box.max().y(), 2)));
}

TEST_CASE("zone filling: later polygons are cutouts") {
    auto b = board("(zone (net \"GND\") (layer \"F.Cu\") (name \"z\") (min_thickness 0)"
                   " (polygon (pts (xy 0 0) (xy 20 0) (xy 20 10) (xy 0 10))) (polygon (pts (xy 5 2) (xy 10 2) (xy 10 8) (xy 5 8))))\n");
    refill(b);
    CHECK(near(fillOf(b, "z").signedArea(), 200 - 30));
    CHECK(fillOf(b, "z").windingAt({7, 5}) == 0);
}

TEST_CASE("zone filling: the Edge.Cuts outline nests even-odd, and clips nothing unless valid") {
    const qicad::Project noEdge = project(R"({"board": {"design_settings": {"rules": {"min_copper_edge_clearance": 0}}}})");
    qicad::Environment under;
    under.project = &noEdge;
    const std::string outline = "(gr_rect (start 0 0) (end 20 10) (layer \"Edge.Cuts\") (stroke (width 0.1)))\n";
    const std::string big = zone("GND", "z", -5, -5, 25, 15, "(min_thickness 0)");
    // A cutout with an island in it.
    auto nested = board(outline + "(gr_rect (start 5 2) (end 10 8) (layer \"Edge.Cuts\") (stroke (width 0.1)))\n" +
                        "(gr_rect (start 6 3) (end 9 7) (layer \"Edge.Cuts\") (stroke (width 0.1)))\n" + big);
    refill(nested, under);
    CHECK(near(fillOf(nested, "z").signedArea(), 200 - 30 + 12));
    // An open line, or crossing loops, leave the zone unclipped.
    auto open = board(outline + "(gr_line (start 30 0) (end 31 0) (layer \"Edge.Cuts\") (stroke (width 0.1)))\n" + big);
    refill(open, under);
    CHECK(near(fillOf(open, "z").signedArea(), 600));
    auto crossing = board(outline + "(gr_rect (start 15 5) (end 22 12) (layer \"Edge.Cuts\") (stroke (width 0.1)))\n" + big);
    refill(crossing, under);
    CHECK(near(fillOf(crossing, "z").signedArea(), 600));

    // The legacy -0.01 clears every Edge.Cuts shape by half the widest stroke.
    const qicad::Project legacy = project(R"({"board": {"design_settings": {"rules": {"min_copper_edge_clearance": -0.01}}}})");
    under.project = &legacy;
    auto widest = board(outline + "(gr_circle (center 10 5) (end 11 5) (layer \"Edge.Cuts\") (stroke (width 0.4)))\n" + big);
    refill(widest, under);
    CHECK(near(fillOf(widest, "z").signedArea(), 19.6 * 9.6 - std::numbers::pi * 1.2 * 1.2, 1e-5));
}

TEST_CASE("zone filling: connected drills of the zone's net leave it whole") {
    const BRep2d hole = qicad::geo::Circle2d{{10, 5}, 0.5}.brep();
    const auto withPad = [&](const std::string& connection) {
        auto b = board("(footprint \"P\" (layer \"F.Cu\") (at 10 5) (pad \"1\" thru_hole circle (at 0 0) (size 2 2) (drill 1) (layers \"*.Cu\") (net \"GND\") " +
                       connection + "))\n" + zone("GND", "z", 0, 0, 20, 10, "(min_thickness 0)"));
        refill(b);
        return fillOf(b, "z");
    };
    CHECK(hole.subtracted(withPad("(zone_connect 2)")).loops.empty());
    CHECK(withPad("(zone_connect 0)").intersected(qicad::geo::Circle2d{{10, 5}, 1.499}.brep()).loops.empty());

    const std::string via = "(via (at 10 5) (size 2) (drill 1) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))\n";
    auto plain = board(via + zone("GND", "z", 0, 0, 20, 10, "(min_thickness 0)"));
    refill(plain);
    CHECK(hole.subtracted(fillOf(plain, "z")).loops.empty());
    // A physical hole clearance cuts a connected via's drill.
    const qicad::CustomRules r = rules("(rule \"via holes\" (constraint physical_hole_clearance (min 0.2mm)) (condition \"A.Type == 'Via'\"))");
    auto cut = board(via + zone("GND", "z", 0, 0, 20, 10, "(min_thickness 0)"));
    refill(cut, environment, &r);
    CHECK(near(fillOf(cut, "z").signedArea(), 200 - std::numbers::pi * 0.7 * 0.7, 1e-5));
}

TEST_CASE("zone filling: custom rules bind to the zone and the item") {
    const std::string hole = "(footprint \"H\" (layer \"F.Cu\") (at 10 5) (pad \"\" np_thru_hole circle (at 0 0) (size 1 1) (drill 1) (layers \"*.Cu\")))\n";
    const qicad::CustomRules holes = rules("(rule \"holes\" (constraint hole_clearance (min 1mm)) (condition \"A.Type == 'Pad' && A.Hole_Size_X == 1mm\"))");
    auto drilled = board(hole + zone("GND", "z", 0, 0, 20, 10, "(min_thickness 0)"));
    refill(drilled, environment, &holes);
    CHECK(near(fillOf(drilled, "z").signedArea(), 200 - std::numbers::pi * 1.5 * 1.5, 1e-5));

    const qicad::CustomRules edges = rules("(rule \"edge\" (constraint edge_clearance (min 1mm)) (condition \"A.Type == 'Graphic' && A.Layer == 'Edge.Cuts'\"))");
    auto edged = board("(gr_rect (start 0 0) (end 20 10) (layer \"Edge.Cuts\") (stroke (width 0.1)))\n" + zone("GND", "z", -5, -5, 25, 15, "(min_thickness 0)"));
    refill(edged, environment, &edges);
    CHECK(near(fillOf(edged, "z").signedArea(), 18 * 8));

    // Graphics: the larger of a matching clearance and physical clearance.
    const std::string line = "(gr_line (start 2 5) (end 18 5) (layer \"F.Cu\") (stroke (width 0.5)))\n";
    const qicad::CustomRules both = rules("(rule \"electrical\" (constraint clearance (min 0.25mm)) (condition \"A.Type == 'Graphic'\"))\n"
                                          "(rule \"physical\" (constraint physical_clearance (min 0.5mm)) (condition \"A.Type == 'Graphic'\"))");
    auto graphic = board(line + zone("GND", "z", 0, 0, 20, 10, "(min_thickness 0)"));
    refill(graphic, environment, &both);
    CHECK(near(fillOf(graphic, "z").signedArea(), 200 - 16 * 1.5 - std::numbers::pi * 0.75 * 0.75, 1e-5));

    // Pads: a rule's connection, gap and spoke width, below the pad's own.
    const BRep2d land = qicad::geo::Box2d{{9, 4}, {11, 6}}.brep();
    const auto pad = [](const std::string& own) {
        return "(footprint \"P\" (layer \"F.Cu\") (at 10 5) (pad \"1\" smd rect (at 0 0) (size 2 2) (layers \"F.Cu\") (net \"GND\") " + own + "))\n";
    };
    const qicad::CustomRules solid = rules("(rule \"solid\" (constraint zone_connection solid) (condition \"A.Type == 'Pad'\"))");
    auto ruled = board(pad("") + zone("GND", "z", 0, 0, 20, 10));
    refill(ruled, environment, &solid);
    CHECK(land.subtracted(fillOf(ruled, "z")).loops.empty());
    auto overridden = board(pad("(zone_connect 0)") + zone("GND", "z", 0, 0, 20, 10));
    refill(overridden, environment, &solid);
    CHECK(fillOf(overridden, "z").intersected(land).loops.empty());
    const qicad::CustomRules thermal = rules("(rule \"gap\" (constraint thermal_relief_gap (min 1mm)) (condition \"A.Type == 'Pad'\"))\n"
                                             "(rule \"spokes\" (constraint thermal_spoke_width (opt 0.3mm)) (condition \"A.Type == 'Pad'\"))");
    auto relieved = board(pad("") + zone("GND", "z", 0, 0, 20, 10));
    refill(relieved, environment, &thermal);
    const BRep2d ring = land.expanded(1).subtracted(land);
    CHECK(near(fillOf(relieved, "z").intersected(ring).signedArea(), 4 * 0.3 * 1.0, 1e-6));
}

TEST_CASE("zone filling: chamfers by each side, and corners next to arcs") {
    // A side shorter than twice the chamfer takes half its length.
    auto thin = board(zone("GND", "z", 0, 0, 10, 1, "(min_thickness 0) (fill yes (smoothing chamfer) (radius 1))"));
    refill(thin);
    CHECK(near(fillOf(thin, "z").signedArea(), 10 - 4 * 0.5 * 1 * 0.5));

    // An arc meeting lines at corners: those corners are filleted against the
    // arc's first chord at the board's tolerance, so far less than the
    // corners between lines.
    const std::string pts = "(pts (xy 10 10) (xy 0 10) (xy 0 0) (xy 10 0) (arc (start 10 0) (mid 12 5) (end 10 10)))";
    auto plain = board("(zone (net \"GND\") (layer \"F.Cu\") (name \"z\") (min_thickness 0) (polygon " + pts + "))\n");
    refill(plain);
    auto filleted = board("(zone (net \"GND\") (layer \"F.Cu\") (name \"z\") (min_thickness 0) (fill yes (smoothing fillet) (radius 1)) (polygon " + pts + "))\n");
    refill(filleted);
    const double lost = fillOf(plain, "z").signedArea() - fillOf(filleted, "z").signedArea();
    const double lineCorners = 2 * (1 - std::numbers::pi / 4);
    CHECK(lost > lineCorners + 1e-6);
    CHECK(lost < lineCorners + 0.05);
}

TEST_CASE("zone filling: a copper-pour keepout carves ordinary zones, not teardrops") {
    // The keepout covers the right half of both zones.
    const std::string keepout =
        "(zone (layer \"F.Cu\") (name \"keepout\") (keepout (tracks allowed) (vias allowed) (pads allowed) (copperpour not_allowed) (footprints allowed)) "
        "(polygon (pts (xy 5 -1) (xy 11 -1) (xy 11 31) (xy 5 31))))\n";
    auto b = board(keepout +
                   "(zone (net \"GND\") (layer \"F.Cu\") (name \"teardrop\") (attr (teardrop (type padvia))) (min_thickness 0) "
                   "(polygon (pts (xy 0 0) (xy 10 0) (xy 10 10) (xy 0 10))))\n" +
                   zone("VCC", "ordinary", 0, 20, 10, 30, "(min_thickness 0)"));
    refill(b);
    CHECK(near(fillOf(b, "teardrop").signedArea(), 100));
    CHECK(near(fillOf(b, "ordinary").signedArea(), 50));
}

TEST_CASE("zone filling: teardrops are not smoothed, nor their islands removed") {
    auto b = board("(segment (start 10 -1) (end 10 11) (width 0.5) (layer \"F.Cu\") (net \"VCC\"))\n"
                   "(via (at 5 5) (size 0.8) (drill 0.4) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))\n"
                   "(zone (net \"GND\") (layer \"F.Cu\") (name \"z\") (attr (teardrop (type padvia))) (min_thickness 0)"
                   " (fill yes (smoothing chamfer) (radius 1) (island_removal_mode 0)) (polygon (pts (xy 0 0) (xy 20 0) (xy 20 10) (xy 0 10))))\n");
    refill(b);
    const auto& fills = b.filledPolygons(zoneNamed(b, "z"));
    REQUIRE(fills.size() == 2);
    CHECK((!fills[0].island && !fills[1].island));
    // The chamfer would have cut this corner.
    CHECK(fillOf(b, "z").windingAt({0.01, 0.01}) != 0);
}

TEST_CASE("zone filling: a refill marks a new fill as filled") {
    auto b = board(zone("GND", "z", 0, 0, 10, 10));
    CHECK(!b.zoneFilled(zoneNamed(b, "z")));
    refill(b);
    CHECK(b.zoneFilled(zoneNamed(b, "z")));
    // The zone itself is as it was, but is written as filled.
    CHECK(!zoneNamed(b, "z").fill);
    const auto text = b.serialize();
    REQUIRE_OK(text);
    CHECK(test::flat(*text).find("(fill yes)") != std::string::npos);
}

namespace {

    /// A hatched GND zone over (0, 0)-(10, 10) with 1 mm bars and gaps,
    /// `fill` more fill settings and `more` more zone children.
    std::string hatchedZone(const std::string& fill = "", const std::string& more = "(min_thickness 0)") {
        return zone("GND", "z", 0, 0, 10, 10,
                    more + " (fill yes (mode hatch) (hatch_thickness 1) (hatch_gap 1) " + fill + ")");
    }

}  // namespace

TEST_CASE("zone filling: a hatched zone's holes lie on a grid from the origin, inside a solid border") {
    // Holes at [2i, 2i + 1]: the border, a bar wide, leaves the 4 × 4 inside.
    auto b = board(hatchedZone());
    refill(b);
    CHECK(b.zoneFilled(zoneNamed(b, "z")));
    const BRep2d fill = fillOf(b, "z");
    CHECK(near(fill.signedArea(), 100 - 16));
    CHECK(fill.windingAt({2.5, 2.5}) == 0);
    CHECK(fill.windingAt({8.5, 8.5}) == 0);
    CHECK(fill.windingAt({1.5, 2.5}) != 0);
    CHECK(fill.windingAt({0.5, 0.5}) != 0);
    CHECK(fill.windingAt({9.5, 9.5}) != 0);
}

TEST_CASE("zone filling: a hatch's gaps come in turn, both ways") {
    // 1 mm bars, and gaps of 1 and then 2: a pitch of 5, its holes at [0, 1] and [2, 4].  The bar
    // round the edge leaves [2, 4], [5, 6] and [7, 9] each way: 5 of the 10.
    auto b = board(hatchedZone("", "(min_thickness 0) (uuid \"z\")") + zoneSettings("{\"further_hatch_gaps\": [2]}"));
    CHECK(b.properties().empty());
    refill(b);
    const BRep2d fill = fillOf(b, "z");
    CHECK(near(fill.signedArea(), 100 - 25));
    CHECK(fill.windingAt({3.5, 5.5}) == 0);
    CHECK(fill.windingAt({5.5, 8.5}) == 0);
    CHECK(fill.windingAt({4.5, 5.5}) != 0);
    CHECK(fill.windingAt({6.5, 3.5}) != 0);
}

TEST_CASE("zone filling: a hatch hole is built a minimum wider from a grid corner, then loses about half of it at each edge") {
    // 1 mm bars, 1.5 mm gaps and a 0.25 minimum: a 2.5 pitch, each hole
    // built 1.75 across from (2.5i, 2.5j), then narrowed by 0.124 at each
    // edge, so the one in the cell from (5, 5) spans [5.124, 6.626].  The
    // zone's own corner, off the grid, moves nothing.
    auto b = board(zone("GND", "z", 1.1, 0.6, 21.1, 20.6, "(min_thickness 0.25) (fill yes (mode hatch) (hatch_thickness 1) (hatch_gap 1.5))"));
    refill(b);
    const BRep2d hole = qicad::geo::Box2d{{5, 5}, {7.5, 7.5}}.brep().subtracted(fillOf(b, "z"));
    const qicad::geo::Box2d box = hole.boundingBox();
    CHECK(near(box.min().x(), 5.124));
    CHECK(near(box.min().y(), 5.124));
    CHECK(near(box.max().x(), 6.626));
    CHECK(near(box.max().y(), 6.626));
    CHECK(near(hole.signedArea(), 1.502 * 1.502));
}

TEST_CASE("zone filling: a hatch's layer position moves its phase, and small clipped holes go") {
    // Moved 0.5 right, half holes are clipped at each side of each row.
    const std::string moved = "(property (layer \"F.Cu\") (hatch_position (xy 0.5 0)))";
    auto b = board(hatchedZone("(hatch_min_hole_area 0.3)", "(min_thickness 0) " + moved));
    refill(b);
    BRep2d fill = fillOf(b, "z");
    CHECK(near(fill.signedArea(), 100 - 16));
    CHECK(fill.windingAt({1.25, 2.5}) == 0);
    CHECK(fill.windingAt({3.0, 2.5}) == 0);
    CHECK(fill.windingAt({2.25, 2.5}) != 0);
    // Under 0.6 of a square gap, the halves are dropped.
    auto dropped = board(hatchedZone("(hatch_min_hole_area 0.6)", "(min_thickness 0) " + moved));
    refill(dropped);
    fill = fillOf(dropped, "z");
    CHECK(near(fill.signedArea(), 100 - 12));
    CHECK(fill.windingAt({1.25, 2.5}) != 0);
}

TEST_CASE("zone filling: a hatch's phase is the zone's, else the board's, and small holes go by 0.15 of a square gap") {
    const std::string boardWide = "(setup (zone_defaults (property (layer \"F.Cu\") (hatch_position (xy 0.5 0)))))\n";
    auto b = board(boardWide + hatchedZone());
    refill(b);
    CHECK(fillOf(b, "z").windingAt({1.25, 2.5}) == 0);
    auto own = board(boardWide + hatchedZone("", "(min_thickness 0) (property (layer \"F.Cu\") (hatch_position (xy 0 0)))"));
    refill(own);
    CHECK(fillOf(own, "z").windingAt({1.25, 2.5}) != 0);
    // Moved 0.8 right, the last column of holes is clipped to 0.2 wide.
    const std::string moved = "(min_thickness 0) (property (layer \"F.Cu\") (hatch_position (xy 0.8 0)))";
    auto kept = board(hatchedZone("", moved));
    refill(kept);
    CHECK(fillOf(kept, "z").windingAt({8.9, 2.5}) == 0);
    auto dropped = board(hatchedZone("(hatch_min_hole_area 0.3)", moved));
    refill(dropped);
    CHECK(fillOf(dropped, "z").windingAt({8.9, 2.5}) != 0);
}

TEST_CASE("zone filling: a hatched zone's vias connect by thermal reliefs, solidly, or not at all") {
    // A via in the middle of the hole at [2, 3] × [2, 3].
    const std::string via = "(via (at 2.5 2.5) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))\n";
    const auto withVia = [&](const std::string& connection) {
        // A spoke ends half the minimum thickness past the gap, so needs one.
        auto b = board(via + hatchedZone("", "(min_thickness 0.1) " + connection));
        refill(b);
        return fillOf(b, "z");
    };
    // Thermal reliefs by default: the gap clears the bars about the via,
    // and spokes on the board's axes cross it.
    const double diagonal = 0.7 / std::numbers::sqrt2;
    const BRep2d thermal = withVia("");
    CHECK(thermal.windingAt({3.2, 2.5}) != 0);
    CHECK(thermal.windingAt({2.5, 3.2}) != 0);
    CHECK(thermal.windingAt({2.5 + diagonal, 2.5 + diagonal}) == 0);
    // Solid: the hole about the via is not cut.
    const BRep2d solid = withVia("(connect_pads yes)");
    CHECK(solid.windingAt({2.1, 2.1}) != 0);
    CHECK(solid.windingAt({2.5 + diagonal, 2.5 + diagonal}) != 0);
    // Thermal reliefs for through-hole pads only join a via solidly.
    const BRep2d throughHole = withVia("(connect_pads thru_hole_only)");
    CHECK(throughHole.windingAt({2.1, 2.1}) != 0);
    // None: cleared, no spokes.
    const BRep2d none = withVia("(connect_pads no)");
    CHECK(none.windingAt({3.2, 2.5}) == 0);
    CHECK(none.windingAt({2.5 + diagonal, 2.5 + diagonal}) == 0);
    // A solid fill still joins its vias solidly.
    auto plain = board(via + zone("GND", "z", 0, 0, 10, 10, "(min_thickness 0)"));
    refill(plain);
    CHECK(fillOf(plain, "z").windingAt({3.2, 2.5}) != 0);
}

TEST_CASE("zone filling: a hatch turns about the origin") {
    auto b = board(hatchedZone("(hatch_orientation 45)"));
    refill(b);
    const BRep2d fill = fillOf(b, "z");
    CHECK(fill.signedArea() < 100 - 8);
    CHECK(fill.signedArea() > 50);
    // The hole at [4, 5] × [0, 1], or at [0, 1] × [4, 5], turned an eighth
    // about the origin, whichever way a positive angle turns.
    const double r = std::numbers::sqrt2;
    CHECK((fill.windingAt({4.0 / r, 5.0 / r}) == 0 || fill.windingAt({5.0 / r, 4.0 / r}) == 0));
}

TEST_CASE("zone filling: a hatch's holes are chamfered or filleted") {
    // S = 1 × 0.5 / 2 = 0.25 at each corner.
    auto chamfered = board(hatchedZone("(hatch_smoothing_level 1) (hatch_smoothing_value 0.5)"));
    refill(chamfered);
    CHECK(near(fillOf(chamfered, "z").signedArea(), 100 - 16 * (1 - 4 * 0.25 * 0.25 / 2)));
    auto filleted = board(hatchedZone("(hatch_smoothing_level 2) (hatch_smoothing_value 0.5)"));
    refill(filleted);
    const BRep2d fill = fillOf(filleted, "z");
    CHECK(hasArc(fill));
    CHECK(near(fill.signedArea(), 100 - 16 * (1 - 4 * 0.25 * 0.25 * (1 - std::numbers::pi / 4))));
    // Too small a radius smooths nothing; a middling one only chamfers.
    auto none = board(hatchedZone("(hatch_smoothing_level 2) (hatch_smoothing_value 0.04)"));
    refill(none);
    CHECK(near(fillOf(none, "z").signedArea(), 100 - 16));
    auto middling = board(hatchedZone("(hatch_smoothing_level 2) (hatch_smoothing_value 0.06)"));
    refill(middling);
    CHECK(!hasArc(fillOf(middling, "z")));
    CHECK(near(fillOf(middling, "z").signedArea(), 100 - 16 * (1 - 4 * 0.03 * 0.03 / 2)));
}

TEST_CASE("zone filling: a hatch's border follows the outline and the clearances, whatever its algorithm") {
    // With a 0.5 minimum the width filter first shrinks the fill by 0.249,
    // and the holes keep a bar's width less the minimum, 0.5, inside that
    // (the outline's 0.5 being shallower).  So the column of holes built at
    // [0, 1.5] is clipped to [0.749, 1.5], then narrowed to [0.998, 1.251],
    // leaving a border about a bar wide, under either algorithm.
    BRep2d fills[2];
    const char* algorithms[] = {"hatch_thickness", "min_thickness"};
    for (int k = 0; k < 2; ++k) {
        auto b = board(hatchedZone(std::string("(hatch_border_algorithm ") + algorithms[k] + ")", "(min_thickness 0.5)"));
        refill(b);
        fills[k] = fillOf(b, "z");
        CHECK(fills[k].windingAt({1.02, 2.5}) == 0);
        CHECK(fills[k].windingAt({0.98, 2.5}) != 0);
    }
    CHECK(near(fills[0].signedArea(), fills[1].signedArea()));
    // A track of another net, cleared to x = 5, leaves a bar's width less
    // the minimum (here 1, the minimum being 0) of solid copper beside it:
    // the hole at [4, 5] goes, the one at [2, 3] stays.
    const std::string track = "(segment (start 5.5 -1) (end 5.5 11) (width 0.2) (layer \"F.Cu\") (net \"VCC\"))\n";
    auto cleared = board(track + hatchedZone("", "(min_thickness 0) (connect_pads (clearance 0.4))"));
    refill(cleared);
    const BRep2d fill = fillOf(cleared, "z");
    CHECK(fill.windingAt({4.5, 2.5}) != 0);
    CHECK(fill.windingAt({2.5, 2.5}) == 0);
}

TEST_CASE("zone filling: a hatch keeps its border from the stored outline, not the smoothed one") {
    // With a 0.8 minimum the fill's own clip is only 0.599 deep (the width
    // filter's 0.399 and a further 0.2), the outline's 0.8, and the hole
    // built at [2, 3.8] × [0, 1.8] is narrowed by 0.399 at each edge once
    // clipped.  (3.2, 1.3) is 0.46 inside the fill's clip at
    // x + y = 3 + 0.599√2, so in what is left of that hole, but outside the
    // smoothed outline less 0.8.
    auto b = board(hatchedZone("(smoothing chamfer) (radius 3) (hatch_min_hole_area 0)", "(min_thickness 0.8)"));
    refill(b);
    const BRep2d fill = fillOf(b, "z");
    CHECK(fill.windingAt({3.2, 1.3}) == 0);
    CHECK(fill.windingAt({3.2, 1.1}) != 0);
}

TEST_CASE("zone filling: a hatch hole is kept unless it strictly encloses a solid via, and a zero gap cuts nothing") {
    // A via straddling the edge of the hole at [2, 3] × [2, 3] is cut.
    const std::string via = "(via (at 3 2.5) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))\n";
    auto b = board(via + hatchedZone("", "(min_thickness 0) (connect_pads yes)"));
    refill(b);
    CHECK(fillOf(b, "z").windingAt({2.2, 2.2}) == 0);
    auto none = board(zone("GND", "z", 0, 0, 10, 10, "(min_thickness 0) (fill yes (mode hatch) (hatch_thickness 1) (hatch_gap 0))"));
    refill(none);
    CHECK(near(fillOf(none, "z").signedArea(), 100));
}

TEST_CASE("zone filling: a negative edge clearance clears no Edge.Cuts") {
    const qicad::Project negative = project(R"({"board": {"design_settings": {"rules": {"min_copper_edge_clearance": -0.005}}}})");
    qicad::Environment under;
    under.project = &negative;
    auto b = board("(gr_rect (start 0 0) (end 20 10) (layer \"Edge.Cuts\") (stroke (width 0.1)))\n" + zone("GND", "z", -5, -5, 25, 15, "(min_thickness 0)"));
    refill(b, under);
    CHECK(near(fillOf(b, "z").signedArea(), 200));
}

TEST_CASE("zone filling: barcodes clear their symbol's box by 1 mm") {
    auto b = board("(barcode (at 15 10) (layer \"F.Cu\") (size 10.1 5) (text \"AIM1234\") (text_height 1) (type code128) (hide yes) (knockout no))\n" +
                   zone("GND", "z", 0, 0, 30, 20, "(min_thickness 0)"));
    refill(b);
    // The 10.1 by 5 box grown by 1 mm, its corners rounded.
    CHECK(near(fillOf(b, "z").signedArea(), 600 - (12.1 * 7 - (4 - std::numbers::pi)), 1e-5));
}

TEST_CASE("zone filling: custom pads clear by their outline or its convex hull") {
    const auto withPad = [](const std::string& net, const std::string& options) {
        auto b = board("(footprint \"C\" (layer \"F.Cu\") (at 10 5) (pad \"1\" smd custom (at 0 0) (size 1 1) (layers \"F.Cu\") (net \"" + net + "\") " +
                       options +
                       " (primitives (gr_rect (start 0 -0.5) (end 3 0.5) (width 0) (fill yes)) (gr_rect (start -0.5 0) (end 0.5 3) (width 0) (fill yes)))))\n" +
                       zone("GND", "z", 0, 0, 20, 10, "(min_thickness 0)"));
        refill(b);
        return fillOf(b, "z");
    };
    // Between the L's arms, clear of either, lies fill unless the hull of
    // the grown L takes it.
    CHECK(withPad("VCC", "(options (clearance outline) (anchor rect))").windingAt({12, 7}) != 0);
    CHECK(withPad("VCC", "(options (clearance convexhull) (anchor rect))").windingAt({12, 7}) == 0);
    // So too a thermal pad's gap.
    CHECK(withPad("GND", "(options (clearance outline) (anchor rect))").windingAt({12, 7}) != 0);
    CHECK(withPad("GND", "(options (clearance convexhull) (anchor rect))").windingAt({12, 7}) == 0);
}

TEST_CASE("zone filling: a custom pad on a circular anchor turns its spokes 45 degrees") {
    auto b = board("(footprint \"C\" (layer \"F.Cu\") (at 10 5) (pad \"1\" smd custom (at 0 0) (size 2 2) (layers \"F.Cu\") (net \"GND\")"
                   " (options (clearance outline) (anchor circle)) (primitives)))\n" +
                   zone("GND", "z", 0, 0, 20, 10, "(min_thickness 0)"));
    refill(b);
    const BRep2d fill = fillOf(b, "z");
    const double diagonal = 1.25 / std::numbers::sqrt2;
    CHECK(fill.intersected(qicad::geo::Circle2d{{11.25, 5}, 0.05}.brep()).loops.empty());
    CHECK(!fill.intersected(qicad::geo::Circle2d{{10 + diagonal, 5 + diagonal}, 0.05}.brep()).loops.empty());
}

TEST_CASE("zone filling: a custom pad's gr_vectors place its spokes") {
    // One line runs out to the right from the centre; the other starts
    // outside below the land and ends in it.  Each keeps its end in the land
    // and is cut off past the gap, so the pad has just those two spokes.
    auto b = board("(footprint \"C\" (layer \"F.Cu\") (at 10 5) (pad \"1\" smd custom (at 0 0) (size 2 2) (layers \"F.Cu\") (net \"GND\")"
                   " (options (clearance outline) (anchor rect)) (primitives (gr_vector (start 0 0) (end 3 0)) (gr_vector (start 0 5) (end 0 0.5)))))\n" +
                   zone("GND", "z", 0, 0, 20, 10, "(min_thickness 0.25) (fill yes (thermal_gap 0.5) (thermal_bridge_width 0.5))"));
    refill(b);
    const BRep2d fill = fillOf(b, "z");
    const BRep2d land = qicad::geo::Box2d{{9, 4}, {11, 6}}.brep();
    const BRep2d ring = land.expanded(0.5).subtracted(land);
    CHECK(near(fill.intersected(ring).signedArea(), 2 * 0.5 * 0.5, 1e-6));
    CHECK(fill.windingAt({11.25, 5}) != 0);
    CHECK(fill.windingAt({10, 6.25}) != 0);
    CHECK(fill.windingAt({8.75, 5}) == 0);
    CHECK(fill.windingAt({10, 3.75}) == 0);
    // A diagonal spoke stops where it leaves the land's own outline grown by
    // the gap, round the corner, not the corner of the grown box.
    auto diagonal = board("(footprint \"C\" (layer \"F.Cu\") (at 10 5) (pad \"1\" smd custom (at 0 0) (size 2 2) (layers \"F.Cu\") (net \"GND\")"
                          " (options (clearance outline) (anchor rect)) (primitives (gr_vector (start 0 0) (end 3 3)))))\n" +
                          zone("GND", "z", 0, 0, 20, 10, "(min_thickness 0.25) (fill yes (thermal_gap 0.5) (thermal_bridge_width 0.5))"));
    refill(diagonal);
    const BRep2d corner = fillOf(diagonal, "z");
    CHECK(corner.windingAt({11.2, 6.2}) != 0);
    CHECK(corner.windingAt({11.25, 5}) == 0);
    CHECK(corner.windingAt({10, 6.25}) == 0);
    CHECK(corner.windingAt({8.8, 3.8}) == 0);
    // A line too short to cross the gap makes no spoke, and the pad gets no
    // standard ones either.
    auto shortLine = board("(footprint \"C\" (layer \"F.Cu\") (at 10 5) (pad \"1\" smd custom (at 0 0) (size 2 2) (layers \"F.Cu\") (net \"GND\")"
                           " (options (clearance outline) (anchor rect)) (primitives (gr_vector (start 0 0) (end 1.2 0)))))\n" +
                           zone("GND", "z", 0, 0, 20, 10, "(min_thickness 0.25) (fill yes (thermal_gap 0.5) (thermal_bridge_width 0.5))"));
    refill(shortLine);
    CHECK(fillOf(shortLine, "z").intersected(ring).loops.empty());
}

TEST_CASE("zone filling: islands are found among every zone's final fill") {
    // The low zone's left half meets the high zone of its net along an edge,
    // and so its via; its right half, cut off by a track, is an island.
    auto b = board("(via (at 5 5) (size 0.8) (drill 0.4) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))\n"
                   "(segment (start 15 -1) (end 15 11) (width 0.5) (layer \"F.Cu\") (net \"VCC\"))\n" +
                   zone("GND", "high", 0, 0, 10, 10, "(priority 1) (min_thickness 0)") +
                   zone("GND", "low", 10, 0, 20, 10, "(min_thickness 0) (fill yes (island_removal_mode 0))"));
    refill(b);
    REQUIRE(b.filledPolygons(zoneNamed(b, "low")).size() == 1);
    CHECK(!b.filledPolygons(zoneNamed(b, "low"))[0].island);
    CHECK(fillOf(b, "low").boundingBox().max().x() < 15);
}

TEST_CASE("zone filling: cutouts are smoothed too") {
    auto b = board("(zone (net \"GND\") (layer \"F.Cu\") (name \"z\") (min_thickness 0) (fill yes (smoothing chamfer) (radius 1))"
                   " (polygon (pts (xy 0 0) (xy 20 0) (xy 20 10) (xy 0 10))) (polygon (pts (xy 5 2) (xy 10 2) (xy 10 8) (xy 5 8))))\n");
    refill(b);
    // The outline loses its corners, and the cutout gives up its own.
    CHECK(near(fillOf(b, "z").signedArea(), (200 - 4 * 0.5) - (30 - 4 * 0.5)));
}

TEST_CASE("zone filling: copper of the net touching a fill at a point connects it") {
    // A VCC track cuts the zone in two; a GND via inside the left half, and
    // one outside the zone touching the right half's edge at a point.
    const std::string common = "(segment (start 10 -1) (end 10 11) (width 0.5) (layer \"F.Cu\") (net \"VCC\"))\n"
                               "(via (at 5 5) (size 0.8) (drill 0.4) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))\n";
    const std::string zoneText = zone("GND", "z", 0, 0, 20, 10, "(min_thickness 0) (fill yes (island_removal_mode 0))");
    auto touching = board(common + "(via (at 20.4 5) (size 0.8) (drill 0.4) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))\n" + zoneText);
    refill(touching);
    CHECK(touching.filledPolygons(zoneNamed(touching, "z")).size() == 2);
    auto apart = board(common + "(via (at 20.401 5) (size 0.8) (drill 0.4) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))\n" + zoneText);
    refill(apart);
    CHECK(apart.filledPolygons(zoneNamed(apart, "z")).size() == 1);
}

TEST_CASE("zone filling: a negative clearance suppresses a knockout") {
    const qicad::CustomRules r = rules("(rule \"overlap\" (constraint clearance (min -0.1mm)) (condition \"A.Type == 'Track'\"))");
    auto b = board("(segment (start 2 5) (end 18 5) (width 0.5) (layer \"F.Cu\") (net \"VCC\"))\n" + zone("GND", "z", 0, 0, 20, 10, "(min_thickness 0)"));
    refill(b, environment, &r);
    CHECK(near(fillOf(b, "z").signedArea(), 200));
}

TEST_CASE("zone filling: a zone without a fill record is solid and unsmoothed, whatever the project's new-zone defaults") {
    const qicad::Project p =
        project(R"({"board": {"design_settings": {"defaults": {"zones": {"fill_mode": 1, "corner_smoothing": 1, "corner_radius": 1}}}}})");
    qicad::Environment under;
    under.project = &p;
    auto b = board(zone("GND", "z", 0, 0, 10, 10, "(min_thickness 0)"));
    refill(b, under);
    CHECK(near(fillOf(b, "z").signedArea(), 100));
}

TEST_CASE("zone filling: an outline crossing itself fills by non-zero winding") {
    // A pentagram: its middle is wound round twice, so is filled.
    std::string pts;
    for (const int k : {0, 2, 4, 1, 3}) {
        const double angle = std::numbers::pi / 2 + 2 * std::numbers::pi * k / 5;
        pts += "(xy " + std::to_string(10 + 5 * std::cos(angle)) + " " + std::to_string(10 - 5 * std::sin(angle)) + ") ";
    }
    auto b = board("(zone (net \"GND\") (layer \"F.Cu\") (name \"z\") (min_thickness 0) (polygon (pts " + pts + ")))\n");
    refill(b);
    CHECK(fillOf(b, "z").windingAt({10, 10}) != 0);
}

TEST_CASE("zone filling: a physical clearance clears the zone's own tracks and vias, not its pads") {
    const qicad::CustomRules r = rules("(rule \"physical\" (constraint physical_clearance (min 0.3mm)) (condition \"A.Type == 'Track' || A.Type == 'Pad'\"))");
    auto track = board("(segment (start 2 5) (end 18 5) (width 0.5) (layer \"F.Cu\") (net \"GND\"))\n" + zone("GND", "z", 0, 0, 20, 10, "(min_thickness 0)"));
    refill(track, environment, &r);
    CHECK(near(fillOf(track, "z").signedArea(), 200 - 16 * 1.1 - std::numbers::pi * 0.55 * 0.55, 1e-5));
    auto pad = board("(footprint \"P\" (layer \"F.Cu\") (at 10 5) (pad \"1\" smd rect (at 0 0) (size 2 2) (layers \"F.Cu\") (net \"GND\") (zone_connect 2)))\n" +
                     zone("GND", "z", 0, 0, 20, 10, "(min_thickness 0)"));
    refill(pad, environment, &r);
    CHECK(near(fillOf(pad, "z").signedArea(), 200));
}

TEST_CASE("zone filling: thermal reliefs for through-hole pads only leave a non-plated pad of the net solid") {
    const std::string npth = "(footprint \"H\" (layer \"F.Cu\") (at 10 5) (pad \"1\" np_thru_hole circle (at 0 0) (size 3 3) (drill 1) (layers \"*.Cu\") (net \"GND\")))\n";
    auto b = board(npth + zone("GND", "z", 0, 0, 20, 10, "(min_thickness 0) (connect_pads thru_hole_only)"));
    refill(b);
    // Solid: the land is covered, its drill (no flashed land, or flashed) cut
    // as the drill rules say, and no thermal gap around it.
    CHECK(!fillOf(b, "z").intersected(qicad::geo::Circle2d{{11.4, 5}, 0.05}.brep()).loops.empty());
}

namespace {

    /// A netless thieving zone over (0, 0)-(10, 10) stamped with `pattern`.
    qicad::Board thievingBoard(const std::string& pattern, const std::string& more = "") {
        return board(more + "(zone (layer \"F.Cu\") (name \"z\") (min_thickness 0) (fill yes (mode thieving) (thieving " + pattern +
                         ")) (polygon (pts (xy 0 0) (xy 10 0) (xy 10 10) (xy 0 10))))\n",
                     "20260513");
    }

}  // namespace

TEST_CASE("zone filling: thieving dots lie on a grid from the origin, only where they fit") {
    // 1 mm dots 1 mm apart: centres at every even coordinate, those on the
    // outline not fitting, so 4 × 4 inside.
    auto b = thievingBoard("(type dots) (size 1) (gap 1) (width 0.2) (stagger no) (orientation 0)");
    refill(b);
    CHECK(b.zoneFilled(zoneNamed(b, "z")));
    const BRep2d fill = fillOf(b, "z");
    CHECK(near(fill.signedArea(), 16 * std::numbers::pi / 4, 0.01));
    CHECK(fill.windingAt({2, 2}) != 0);
    CHECK(fill.windingAt({3, 2}) == 0);
    CHECK(fill.windingAt({0.2, 0.2}) == 0);
}

TEST_CASE("zone filling: thieving squares keep clear of other copper, every second row made staggered") {
    // Rows from the top of the fill's box, at y = 0, 2, 4, 6 and 8, those
    // at 2 and 6 moved 1 along; the track along y = 5 and its clearance
    // take the rows at 4 and 6.
    const std::string track = "(segment (start -1 5) (end 11 5) (width 0.5) (layer \"F.Cu\") (net \"GND\"))\n";
    auto b = thievingBoard("(type squares) (size 1) (gap 1) (width 0.2) (stagger yes) (orientation 0)", track);
    refill(b);
    const BRep2d fill = fillOf(b, "z");
    CHECK(fill.windingAt({3, 2}) != 0);
    CHECK(fill.windingAt({2, 2}) == 0);
    CHECK(fill.windingAt({2, 4}) == 0);
    CHECK(fill.windingAt({3, 6}) == 0);
    CHECK(fill.windingAt({2, 8}) != 0);
    CHECK(fill.windingAt({3, 8}) == 0);
    CHECK(fill.windingAt({2.45, 8.45}) != 0);
    CHECK(fill.windingAt({2.55, 8.55}) == 0);
}

TEST_CASE("zone filling: a thieving pattern's layer position moves its phase") {
    auto b = thievingBoard("(type dots) (size 1) (gap 1) (width 0.2) (stagger no) (orientation 0)",
                           "(setup (zone_defaults (property (layer \"F.Cu\") (hatch_position (xy 0.5 0)))))\n");
    refill(b);
    const BRep2d fill = fillOf(b, "z");
    CHECK(fill.windingAt({2.5, 2}) != 0);
    CHECK(fill.windingAt({1.8, 2}) == 0);
}

TEST_CASE("zone filling: a thieving pattern turns by its orientation") {
    // Staggered, so a quarter turn does not map the grid onto itself.  At
    // 45°, (2, 0) turns to (√2, -√2), so the grid's points meet the zone at
    // (2√2, 2√2) and not at (1.5√2, 1.5√2), as at -45°.
    auto b = thievingBoard("(type dots) (size 1) (gap 1) (width 0.2) (stagger yes) (orientation 45)");
    refill(b);
    const BRep2d fill = fillOf(b, "z");
    const double s = std::numbers::sqrt2;
    CHECK(fill.windingAt({2 * s, 2 * s}) != 0);
    CHECK(fill.windingAt({1.5 * s, 1.5 * s}) == 0);
}

TEST_CASE("zone filling: a thieving zone without its pattern is refilled with the new zone's") {
    // 0.5 mm dots 1 mm apart: centres every 1.5 mm, 6 × 6 of them inside.
    auto b = board("(zone (layer \"F.Cu\") (name \"z\") (min_thickness 0) (fill yes (mode thieving)) "
                   "(polygon (pts (xy 0 0) (xy 10 0) (xy 10 10) (xy 0 10))) "
                   "(filled_polygon (layer \"F.Cu\") (pts (xy 0 0) (xy 10 0) (xy 10 10) (xy 0 10))))\n",
                   "20260513");
    refill(b);
    const BRep2d fill = fillOf(b, "z");
    CHECK(near(fill.signedArea(), 36 * std::numbers::pi / 16, 0.01));
    CHECK(fill.windingAt({1.5, 1.5}) != 0);
}

TEST_CASE("zone filling: thieving stamps are built a minimum smaller, then grown back by the width filter") {
    // 1 mm dots, a 0.25 minimum: built 0.75 across and grown by 0.124, so
    // 0.998 across; the dots at the edge, whose centres lie 0.375 and a
    // nanometre from it, fit.
    auto b = board("(zone (layer \"F.Cu\") (name \"z\") (min_thickness 0.25) (fill yes (mode thieving) (thieving (type dots) (size 1) (gap 1) "
                   "(width 0.3) (stagger no) (orientation 0))) (polygon (pts (xy -0.5 -0.5) (xy 10.5 -0.5) (xy 10.5 10.5) (xy -0.5 10.5))))\n",
                   "20260513");
    refill(b);
    const BRep2d fill = fillOf(b, "z");
    CHECK(near(fill.signedArea(), 36 * std::numbers::pi * 0.499 * 0.499, 0.01));
    CHECK(fill.windingAt({0.49, 0}) != 0);
    CHECK(fill.windingAt({0.5, 0}) == 0);
}

TEST_CASE("zone filling: a thieving zone on several layers is refused, or kept on its first") {
    const std::string text = "(kicad_pcb (version 20260513)\n"
                             "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (4 \"In1.Cu\" signal) (25 \"Edge.Cuts\" user))\n"
                             "  (zone (layers \"*.Cu\") (name \"z\") (min_thickness 0) (fill yes (mode thieving) (thieving (type dots) (size 1) "
                             "(gap 1) (width 0.2) (stagger no) (orientation 0))) (polygon (pts (xy 0 0) (xy 10 0) (xy 10 10) (xy 0 10)))))";
    const auto strict = qicad::Board::parse(text);
    REQUIRE(!strict);
    CHECK(strict.error().message.find("copper-thieving zones must use exactly one copper layer; found F.Cu, In1.Cu, B.Cu") != std::string::npos);
    auto lenient = qicad::Board::parse(text, qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE(lenient);
    CHECK(lenient->diagnostics.size() == 1);
    qicad::Board b = std::move(lenient->value);
    CHECK(zoneNamed(b, "z").layers == qicad::StringList{"F.Cu"});
    refill(b);
    const auto& fills = b.filledPolygons(zoneNamed(b, "z"));
    REQUIRE(!fills.empty());
    CHECK(std::ranges::all_of(fills, [](const auto& polygon) { return polygon.layer == "F.Cu"; }));
}

TEST_CASE("zone filling: thieving zones share the unconnected net, so clear each other by nothing") {
    // The dots of the higher zone, at every even point, take only what they
    // cover from the lower's hatch: its bar along y = 2 reaches within 0.2
    // of the dot there, where a different net's clearance would clear 0.5.
    const std::string zones =
        "(zone (layer \"F.Cu\") (name \"dots\") (priority 1) (min_thickness 0) (fill yes (mode thieving) (thieving (type dots) (size 1) "
        "(gap 1) (width 0.2) (stagger no) (orientation 0))) (polygon (pts (xy 0 0) (xy 10 0) (xy 10 10) (xy 0 10))))\n"
        "(zone (layer \"F.Cu\") (name \"hatch\") (min_thickness 0) (fill yes (mode thieving) (thieving (type hatch) (size 1) "
        "(gap 1) (width 1) (stagger no) (orientation 0))) (polygon (pts (xy 0 0) (xy 10 0) (xy 10 10) (xy 0 10))))\n";
    auto b = board(zones, "20260513");
    refill(b);
    const BRep2d hatch = fillOf(b, "hatch");
    CHECK(hatch.windingAt({2, 2}) == 0);
    CHECK(hatch.windingAt({2.7, 2}) != 0);
    // Islands are not marked, nor removed.
    const auto& stamps = b.filledPolygons(zoneNamed(b, "dots"));
    CHECK(stamps.size() == 16);
    CHECK(std::ranges::none_of(stamps, [](const auto& polygon) { return polygon.island; }));
}

TEST_CASE("zone filling: a footprint file's thieving zone is of one copper layer too") {
    const std::string text = "(footprint \"Lib:Thief\" (version 20260513) (layer \"F.Cu\")\n"
                             "  (zone (layers \"F&B.Cu\") (name \"z\") (min_thickness 0) (fill (mode thieving) (thieving (type dots) (size 1) "
                             "(gap 1) (width 0.2) (stagger no) (orientation 0))) (polygon (pts (xy 0 0) (xy 10 0) (xy 10 10) (xy 0 10)))))";
    const auto strict = qicad::Footprint::parse(text);
    REQUIRE(!strict);
    CHECK(strict.error().message.find("copper-thieving zones must use exactly one copper layer; found F.Cu, B.Cu") != std::string::npos);
    const auto lenient = qicad::Footprint::parse(text, qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE(lenient);
    CHECK(lenient->diagnostics.size() == 1);
}

TEST_CASE("zone filling: a thieving zone naming a net is read netless, and fills and is written so") {
    const std::string thief = "(zone (net \"GND\") (layer \"F.Cu\") (name \"z\") (min_thickness 0) (fill yes (mode thieving) (thieving (type dots) "
                              "(size 1) (gap 1) (width 0.2) (stagger no) (orientation 0))) (polygon (pts (xy 0 0) (xy 10 0) (xy 10 10) (xy 0 10))))";
    const std::string head = "(kicad_pcb (version 20260513)\n  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal))\n  (net 0 \"\") (net 1 \"GND\")\n";
    const auto strict = qicad::Board::parse(head + thief + ")");
    REQUIRE(!strict);
    CHECK(strict.error().message.find("copper-thieving zones are netless; this one names the net \"GND\"") != std::string::npos);
    const auto lenient = qicad::Board::parse(head + thief + ")", qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE(lenient);
    CHECK(lenient->diagnostics.size() == 1);
    CHECK(!zoneNamed(lenient->value, "z").net);

    // One given a net in code still clears that net's track along y = 5,
    // so the rows at 4 and 6 go.
    auto b = board("(segment (start -1 5) (end 11 5) (width 0.5) (layer \"F.Cu\") (net \"GND\"))\n", "20260513");
    qicad::board::ZoneItem zone = zoneNamed(lenient->value, "z");
    zone.net = qicad::NetName{"GND"};
    REQUIRE_OK(b.transaction("Add", [&](auto& m) { m.addItem(zone); }));
    refill(b);
    const BRep2d fill = fillOf(b, "z");
    CHECK(fill.windingAt({2, 2}) != 0);
    CHECK(fill.windingAt({2, 4}) == 0);
    CHECK(fill.windingAt({2, 6}) == 0);
}

TEST_CASE("zone filling: netless zones share the unconnected net, thieving or not") {
    // An ordinary netless zone above a thieving one clears it by nothing.
    const std::string zones =
        "(zone (layer \"F.Cu\") (name \"plain\") (priority 1) (min_thickness 0) (polygon (pts (xy 0 0) (xy 5 0) (xy 5 10) (xy 0 10))))\n"
        "(zone (layer \"F.Cu\") (name \"hatch\") (min_thickness 0) (fill yes (mode thieving) (thieving (type hatch) (size 1) "
        "(gap 1) (width 1) (stagger no) (orientation 0))) (polygon (pts (xy 0 0) (xy 10 0) (xy 10 10) (xy 0 10))))\n";
    auto b = board(zones, "20260513");
    refill(b);
    const BRep2d hatch = fillOf(b, "hatch");
    CHECK(hatch.windingAt({4.9, 5}) == 0);
    CHECK(hatch.windingAt({5.1, 5}) != 0);
}

TEST_CASE("zone filling: rules see a thieving zone as netless, its class the empty net name's") {
    // A pattern matching every name matches the empty one too.
    const auto clears = [](const std::string& patterns, const std::string& netClass) {
        const qicad::Project p = project(R"({"net_settings": {"classes": [{"name": "Default"}, {"name": "Power"}], "netclass_patterns": [)" + patterns + "]}}");
        qicad::Environment under;
        under.project = &p;
        const qicad::CustomRules r = rules("(rule \"thief\" (constraint clearance (min 2.6mm)) "
                                           "(condition \"A.Type == 'Zone' && A.NetName == '' && A.Net == 0 && A.NetClass == '" + netClass + "'\"))");
        auto b = board("(segment (start -1 5) (end 11 5) (width 0.5) (layer \"F.Cu\") (net \"GND\"))\n"
                       "(zone (layer \"F.Cu\") (name \"z\") (min_thickness 0) (fill yes (mode thieving) (thieving (type dots) (size 1) "
                       "(gap 1) (width 0.2) (stagger no) (orientation 0))) (polygon (pts (xy 0 0) (xy 10 0) (xy 10 10) (xy 0 10))))\n",
                       "20260513");
        refill(b, under, &r);
        // Cleared to 2.85 from the track's centre line, the rows at 2 and 8 go.
        return fillOf(b, "z").windingAt({2, 2}) == 0;
    };
    CHECK(clears(R"({"pattern": "*", "netclass": "Power"})", "Power"));
    CHECK(!clears(R"({"pattern": "*", "netclass": "Power"})", "Default"));
    CHECK(clears(R"({"pattern": "GND", "netclass": "Power"})", "Default"));
}
