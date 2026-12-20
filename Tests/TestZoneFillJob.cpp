/// @file
/// The ZoneFill job refilling only what an edit affects: the zone edited, zones
/// near what was edited, and zones below those that they could touch.  What it
/// leaves standing must be exactly what filling the whole board would have made.
#include <algorithm>
#include <array>
#include <condition_variable>
#include <cstddef>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

#include "Detail/BoardJobs.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/CustomRules.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Project.hpp"
#include "TestFramework.hpp"

namespace {

    using qicad::board::JobKind;

    const qicad::Environment environment;

    const char* const header =
        "(kicad_pcb (version 20260206)\n"
        "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (5 \"F.SilkS\" user) (25 \"Edge.Cuts\" user))\n"
        "  (net 0 \"\") (net 1 \"GND\") (net 2 \"VCC\")\n";

    std::string square(const std::string& net, const std::string& name, const std::string& layer, int priority, double x0, double y0, double x1, double y1) {
        const auto at = [](double x, double y) { return "(xy " + std::to_string(x) + " " + std::to_string(y) + ")"; };
        return "(zone (net \"" + net + "\") (layer \"" + layer + "\") (name \"" + name + "\") (priority " + std::to_string(priority) + ") (polygon (pts " + at(x0, y0) + " " +
               at(x1, y0) + " " + at(x1, y1) + " " + at(x0, y1) + ")))\n";
    }

    /// On the front: `high`, `mid` and `low`, each overlapping the next and of
    /// lower priority, and `far`, touching none of them.  On the back: `back`,
    /// under everything.
    std::string zones() {
        return square("GND", "high", "F.Cu", 2, 0, 0, 20, 20) + square("VCC", "mid", "F.Cu", 1, 10, 0, 30, 20) + square("GND", "low", "F.Cu", 0, 20, 0, 40, 20) +
               square("GND", "far", "F.Cu", 0, 100, 0, 120, 20) + square("GND", "back", "B.Cu", 0, 0, 0, 120, 20);
    }

    qicad::Board parsed(const std::string& body) {
        auto board = qicad::Board::parse(std::string(header) + body + ")");
        if (!board) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + board.error().message);
            return qicad::Board{};
        }
        return std::move(*board);
    }

    const qicad::board::ZoneItem& zoneNamed(const qicad::Board& b, const std::string& name) {
        for (const auto& zone : b.zones()) {
            if (zone.name == name) {
                return zone;
            }
        }
        throw std::logic_error("no zone named " + name);
    }

    qicad::board::Item track(double x0, double y, double x1, const std::string& layer, const std::string& net) {
        qicad::board::SegmentItem segment{qicad::geo::RigidTransform{{x0, y}}, layer};
        segment.end = qicad::Vector2d{x1 - x0, 0};
        segment.width = 0.2;
        segment.net = qicad::NetName{net};
        return segment;
    }

    qicad::board::Item via(double x, double y, const std::string& net) {
        qicad::board::ViaItem made{qicad::geo::RigidTransform{{x, y}}};
        made.size = 0.8;
        made.drill = 0.4;
        made.net = qicad::NetName{net};
        return made;
    }

    void add(qicad::Board& b, qicad::board::Item item) {
        REQUIRE_OK(b.transaction("Add", [&](qicad::Mutable<qicad::Board>& change) { change.addItem(std::move(item)); }));
    }

    /// The fills of `b` found by filling every zone, under `rules`.
    qicad::board::ZoneFills wholeFill(const qicad::Board& b, const qicad::Environment& under = environment, const qicad::CustomRules* rules = nullptr) {
        qicad::Board copy{b};
        std::mutex mutex;
        std::condition_variable changed;
        std::vector<qicad::board::ZoneFillResult> results;
        std::optional<qicad::Error> failure;
        std::size_t expected = 0;
        for (const auto& zone : copy.zones()) {
            expected += !zone.keepout && !(zone.placement && zone.placement->enabled) ? 1U : 0U;
        }
        copy.refillZones(under, rules, [&](qicad::Result<qicad::board::ZoneFillResult> result) {
            const std::scoped_lock lock(mutex);
            if (result) {
                results.push_back(std::move(*result));
            } else {
                failure = result.error();
            }
            changed.notify_all();
        });
        {
            std::unique_lock lock(mutex);
            changed.wait(lock, [&] { return results.size() == expected || failure; });
        }
        REQUIRE(!failure);
        for (const auto& result : results) {
            REQUIRE_OK(copy.applyZoneFill(result));
        }
        return copy.zoneFills();
    }

    /// The zones the last run of the job filled on `layer`, by name.
    std::set<std::string> filledOn(const qicad::Board& b, const std::string& layer) {
        std::set<std::string> out;
        const auto last = qicad::detail::BoardAccess::lastFill(b);
        REQUIRE(last != nullptr);
        for (const auto& [item, child, on] : last->filled) {
            if (on != layer) {
                continue;
            }
            for (auto it = b.zones(); it != qicad::ZoneIterator(); ++it) {
                if (b.itemIds()[it.itemIndex()] == item && it.childIndex() == child) {
                    out.insert(it->name);
                }
            }
        }
        return out;
    }

    using Names = std::set<std::string>;

    /// Runs the job, requiring what it leaves to be what filling the whole board
    /// would have made, whatever it did or did not fill.
    void fillAndCheck(qicad::Board& b, const qicad::Environment& under = environment, const qicad::CustomRules* rules = nullptr) {
        b.startJob<JobKind::ZoneFill>();
        b.waitForJobs();
        REQUIRE(b.jobCurrent(JobKind::ZoneFill));
        REQUIRE(!b.jobError(JobKind::ZoneFill).has_value());
        CHECK(b.zoneFills() == wholeFill(b, under, rules));
    }

    qicad::Board filledBoard(const std::string& body) {
        qicad::Board b = parsed(body);
        fillAndCheck(b);
        return b;
    }

}  // namespace

TEST_CASE("zone fill job: the first run fills everything") {
    const auto b = filledBoard(zones());
    CHECK((filledOn(b, "F.Cu") == Names{"high", "mid", "low", "far"}));
    CHECK((filledOn(b, "B.Cu") == Names{"back"}));
}

TEST_CASE("zone fill job: a track refills the zones near it, and no others") {
    auto b = filledBoard(zones());
    const auto* high = b.zoneFills().find(b.itemIds()[0]);
    add(b, track(105, 10, 115, "F.Cu", "VCC"));
    fillAndCheck(b);
    CHECK((filledOn(b, "F.Cu") == Names{"far"}));
    CHECK(filledOn(b, "B.Cu").empty());
    CHECK(b.zoneFills().find(b.itemIds()[0]) == high);
}

TEST_CASE("zone fill job: a track on one layer refills only that layer") {
    auto b = filledBoard(zones());
    add(b, track(105, 10, 115, "B.Cu", "VCC"));
    fillAndCheck(b);
    CHECK(filledOn(b, "F.Cu").empty());
    CHECK((filledOn(b, "B.Cu") == Names{"back"}));
}

TEST_CASE("zone fill job: a via refills on every layer it goes through") {
    auto b = filledBoard(zones());
    add(b, via(110, 10, "VCC"));
    fillAndCheck(b);
    CHECK((filledOn(b, "F.Cu") == Names{"far"}));
    CHECK((filledOn(b, "B.Cu") == Names{"back"}));
}

TEST_CASE("zone fill job: a zone refilled takes those below it that it could touch") {
    auto b = filledBoard(zones());
    // In `high` alone, which `mid` is cut around, and `low` around `mid`.
    add(b, track(2, 10, 8, "F.Cu", "VCC"));
    fillAndCheck(b);
    CHECK((filledOn(b, "F.Cu") == Names{"high", "mid", "low"}));
    CHECK(filledOn(b, "B.Cu").empty());
}

TEST_CASE("zone fill job: a zone refilled leaves those above it standing") {
    auto b = filledBoard(zones());
    // In `low` alone: nothing above it depends on it.
    add(b, track(34, 10, 38, "F.Cu", "VCC"));
    fillAndCheck(b);
    CHECK((filledOn(b, "F.Cu") == Names{"low"}));
}

TEST_CASE("zone fill job: an edited zone is refilled, with those below it") {
    auto b = filledBoard(zones());
    auto edited = b.items()[1];  // mid
    qicad::get<qicad::board::ZoneItem>(edited).minThickness = 0.3;
    const qicad::ItemId id = b.itemIds()[1];
    REQUIRE_OK(b.transaction("Edit", [&](qicad::Mutable<qicad::Board>& change) { return change.replaceItem(id, edited); }));
    fillAndCheck(b);
    CHECK((filledOn(b, "F.Cu") == Names{"mid", "low"}));
}

TEST_CASE("zone fill job: a zone's new rank takes in those it passed") {
    auto b = filledBoard(zones());
    // `low` overtakes `mid`, whose fill it was cut around, and it is `mid` that
    // is now cut around it.
    auto edited = b.items()[2];
    qicad::get<qicad::board::ZoneItem>(edited).priority = 5;
    const qicad::ItemId id = b.itemIds()[2];
    REQUIRE_OK(b.transaction("Edit", [&](qicad::Mutable<qicad::Board>& change) { return change.replaceItem(id, edited); }));
    fillAndCheck(b);
    CHECK((filledOn(b, "F.Cu") == Names{"low", "mid", "high"}));

    // Dropping again, those it was above are freed of it.
    auto dropped = b.items()[2];
    qicad::get<qicad::board::ZoneItem>(dropped).priority = -1;
    REQUIRE_OK(b.transaction("Edit", [&](qicad::Mutable<qicad::Board>& change) { return change.replaceItem(id, dropped); }));
    fillAndCheck(b);
    CHECK((filledOn(b, "F.Cu") == Names{"low", "mid", "high"}));
}

TEST_CASE("zone fill job: a zone removed refills those below it that it touched") {
    auto b = filledBoard(zones());
    const qicad::ItemId id = b.itemIds()[1];  // mid
    REQUIRE_OK(b.transaction("Remove", [&](qicad::Mutable<qicad::Board>& change) { return change.removeItem(id); }));
    fillAndCheck(b);
    CHECK((filledOn(b, "F.Cu") == Names{"low"}));
}

TEST_CASE("zone fill job: a zone added is filled, with those below it that it touches") {
    auto b = filledBoard(zones());
    add(b, qicad::Board::parse(std::string(header) + square("VCC", "new", "F.Cu", 1, 25, 0, 35, 20) + ")")->items().front());
    fillAndCheck(b);
    CHECK((filledOn(b, "F.Cu") == Names{"new", "low"}));
}

TEST_CASE("zone fill job: what no zone is near refills nothing") {
    auto b = filledBoard(zones());
    const auto* high = b.zoneFills().find(b.itemIds()[0]);
    // Far from them all, on a layer they are on.
    add(b, track(60, 10, 70, "F.Cu", "VCC"));
    fillAndCheck(b);
    CHECK(filledOn(b, "F.Cu").empty());
    // Over them all, on a layer they are not on.
    qicad::board::ShapeItem silk{qicad::geo::RigidTransform{{0, 10}}, "F.SilkS"};
    silk.shape = qicad::geo::Line2d{{0, 0}, {100, 0}};
    add(b, silk);
    fillAndCheck(b);
    CHECK(filledOn(b, "F.Cu").empty());
    CHECK(filledOn(b, "B.Cu").empty());
    CHECK(b.zoneFills().find(b.itemIds()[0]) == high);
}

TEST_CASE("zone fill job: an edit to a footprint counts for the parts of it that changed") {
    auto b = filledBoard(zones() + R"(
        (footprint "L:R" (layer "F.Cu") (at 110 10)
          (property "Reference" "R1" (at 0 -3) (layer "F.SilkS") (effects (font (size 1 1))))
          (pad "1" smd rect (at 0 0) (size 1 1) (layers "F.Cu") (net "VCC"))))");
    const std::size_t index = b.items().size() - 1;
    const qicad::ItemId id = b.itemIds()[index];

    // Its reference moved, on silk: its pad has not moved.
    auto labelled = b.items()[index];
    qicad::get<qicad::board::FootprintProperty>(qicad::get<qicad::board::FootprintInstanceItem>(labelled).footprint.items[0]).position = qicad::geo::RigidTransform{{0, 3}};
    REQUIRE_OK(b.transaction("Label", [&](qicad::Mutable<qicad::Board>& change) { return change.replaceItem(id, labelled); }));
    fillAndCheck(b);
    CHECK(filledOn(b, "F.Cu").empty());

    // Its pad grown: the zone it is in.
    auto grown = b.items()[index];
    qicad::get<qicad::board::PadItem>(qicad::get<qicad::board::FootprintInstanceItem>(grown).footprint.items[1]).size = qicad::Vector2d{2, 2};
    REQUIRE_OK(b.transaction("Pad", [&](qicad::Mutable<qicad::Board>& change) { return change.replaceItem(id, grown); }));
    fillAndCheck(b);
    CHECK((filledOn(b, "F.Cu") == Names{"far"}));
}

TEST_CASE("zone fill job: an edit undone needs no more than the edit did") {
    auto b = filledBoard(zones());
    add(b, track(105, 10, 115, "F.Cu", "VCC"));
    fillAndCheck(b);
    REQUIRE(b.undo());
    fillAndCheck(b);
    CHECK((filledOn(b, "F.Cu") == Names{"far"}));
    REQUIRE(b.redo());
    fillAndCheck(b);
    CHECK((filledOn(b, "F.Cu") == Names{"far"}));
}

TEST_CASE("zone fill job: an insertion moves items without refilling what they are near") {
    auto b = filledBoard(zones() + "(segment (start 104 10) (end 116 10) (width 0.2) (layer \"F.Cu\") (net \"VCC\"))\n");
    const auto inserted = track(60, 10, 70, "F.Cu", "VCC");
    REQUIRE_OK(b.transaction("Insert", [&](qicad::Mutable<qicad::Board>& change) -> qicad::Result<void> {
        auto made = change.insertItem(0, inserted);
        return made ? qicad::Result<void>{} : std::unexpected(made.error());
    }));
    fillAndCheck(b);
    CHECK(filledOn(b, "F.Cu").empty());
}

TEST_CASE("zone fill job: a keepout refills the zones it could carve") {
    auto b = filledBoard(zones());
    const auto keepout = qicad::Board::parse(std::string(header) +
                                             "(zone (layer \"F.Cu\") (name \"keepout\") (keepout (tracks allowed) (vias allowed) (pads allowed) (copperpour not_allowed) (footprints allowed)) "
                                             "(polygon (pts (xy 105 5) (xy 110 5) (xy 110 10) (xy 105 10))))\n)");
    REQUIRE_OK(keepout);
    add(b, keepout->items().front());
    fillAndCheck(b);
    CHECK((filledOn(b, "F.Cu") == Names{"far"}));
    CHECK(filledOn(b, "B.Cu").empty());
}

TEST_CASE("zone fill job: islands are found again through zones not refilled") {
    // `left` holds the via.  `right` touches it and is split by a VCC track: one
    // part is connected by a via of its own, the other only through `left`.
    auto b = filledBoard(square("GND", "left", "F.Cu", 0, 0, 0, 10, 10) + square("GND", "right", "F.Cu", 0, 10, 0, 60, 10) +
                         "(segment (start 35 -1) (end 35 11) (width 0.5) (layer \"F.Cu\") (net \"VCC\"))\n" + "(via (at 5 5) (size 0.8) (drill 0.4) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))\n" +
                         "(via (at 50 5) (size 0.8) (drill 0.4) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))\n");
    REQUIRE(b.filledPolygons(zoneNamed(b, "right")).size() == 2);

    // Without its via, `left` connects to nothing, and nor does that part.
    const qicad::ItemId viaId = b.itemIds()[3];
    REQUIRE_OK(b.transaction("Remove", [&](qicad::Mutable<qicad::Board>& change) { return change.removeItem(viaId); }));
    fillAndCheck(b);
    // `right` is too far from the via to be filled again, but loses the part.
    CHECK((filledOn(b, "F.Cu") == Names{"left"}));
    CHECK(b.filledPolygons(zoneNamed(b, "right")).size() == 1);

    // It comes back as the zones are, from what the job kept.
    REQUIRE(b.undo());
    fillAndCheck(b);
    CHECK((filledOn(b, "F.Cu") == Names{"left"}));
    CHECK(b.filledPolygons(zoneNamed(b, "right")).size() == 2);
}

TEST_CASE("zone fill job: a zone below is cut around what the zone above had before its islands went") {
    // `upper` is cut in two by a VCC track, and its part with no copper is an
    // island: `lower` must be cut around it all the same, however it comes to be
    // filled, whether the whole board or only `lower`.
    auto b = filledBoard(square("GND", "upper", "F.Cu", 1, 0, 0, 40, 10) + square("VCC", "lower", "F.Cu", 0, 0, 0, 40, 30) +
                         "(segment (start 20 -1) (end 20 11) (width 0.5) (layer \"F.Cu\") (net \"VCC\"))\n" + "(via (at 30 5) (size 0.8) (drill 0.4) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))\n");
    REQUIRE(b.filledPolygons(zoneNamed(b, "upper")).size() == 1);
    add(b, track(5, 25, 15, "F.Cu", "GND"));
    fillAndCheck(b);
    CHECK((filledOn(b, "F.Cu") == Names{"lower"}));
}

TEST_CASE("zone fill job: a land under layer removal counts with the track that keeps it") {
    // The via's land on B.Cu goes when nothing connects to it there.  The track
    // ends at its edge, and the zone is out of the track's reach, but not the land's.
    auto b = filledBoard(square("GND", "z", "B.Cu", 0, 11.5, 0, 40, 20) + R"(
        (via (at 10 10) (size 2) (drill 0.4) (layers "F.Cu" "B.Cu") (remove_unused_layers yes) (net "VCC"))
        (segment (start 0 10) (end 9.5 10) (width 0.2) (layer "F.Cu") (net "VCC")))");
    // A track on the back reaching only the via's far side from the zone.
    add(b, track(0, 10, 9.2, "B.Cu", "VCC"));
    fillAndCheck(b);
    CHECK((filledOn(b, "B.Cu") == Names{"z"}));
}

TEST_CASE("zone fill job: copper text whose value changes counts as an item edited there") {
    auto b = filledBoard(zones() + R"(
        (gr_text "${R1:VALUE}" (at 102 10) (layer "F.Cu") (effects (font (size 1 1)) (justify left)))
        (footprint "L:R" (layer "F.SilkS") (at 60 50)
          (property "Reference" "R1" (at 0 0) (layer "F.SilkS") (effects (font (size 1 1))))
          (property "Value" "10k" (at 0 2) (layer "F.SilkS") (effects (font (size 1 1))))))");
    const std::size_t index = b.items().size() - 1;
    const qicad::ItemId id = b.itemIds()[index];
    const auto* high = b.zoneFills().find(b.itemIds()[0]);

    // Nothing near the zone it is in has been edited but what it shows.
    auto edited = b.items()[index];
    qicad::get<qicad::board::FootprintProperty>(qicad::get<qicad::board::FootprintInstanceItem>(edited).footprint.items[1]).attributes.text.text = "100 kilohms and then some";
    REQUIRE_OK(b.transaction("Value", [&](qicad::Mutable<qicad::Board>& change) { return change.replaceItem(id, edited); }));
    fillAndCheck(b);
    CHECK((filledOn(b, "F.Cu") == Names{"far"}));
    CHECK(b.zoneFills().find(b.itemIds()[0]) == high);

    // Its reference moved: the text shows the same, so nothing is touched.
    auto moved = b.items()[index];
    qicad::get<qicad::board::FootprintProperty>(qicad::get<qicad::board::FootprintInstanceItem>(moved).footprint.items[0]).position = qicad::geo::RigidTransform{{0, 5}};
    REQUIRE_OK(b.transaction("Move", [&](qicad::Mutable<qicad::Board>& change) { return change.replaceItem(id, moved); }));
    fillAndCheck(b);
    CHECK(filledOn(b, "F.Cu").empty());
}

TEST_CASE("zone fill job: copper text showing the drill totals counts when they change") {
    auto b = filledBoard(zones() + "(gr_text \"${DRILL_SITES}\" (at 102 10) (layer \"F.Cu\") (effects (font (size 1 1)) (justify left)))\n");
    add(b, via(60, 50, "VCC"));
    fillAndCheck(b);
    CHECK((filledOn(b, "F.Cu") == Names{"far"}));
    // On silk it is none of the zones' business.
    auto silk = filledBoard(zones() + "(gr_text \"${DRILL_SITES}\" (at 102 10) (layer \"F.SilkS\") (effects (font (size 1 1))))\n");
    add(silk, via(60, 50, "VCC"));
    fillAndCheck(silk);
    CHECK(filledOn(silk, "F.Cu").empty());
}

TEST_CASE("zone fill job: under rules, a group or a change to nets' order counts everywhere") {
    auto rules = qicad::CustomRules::parse("(version 1)\n(rule \"grouped\" (constraint clearance (min 1mm)) (condition \"A.memberOfGroup('g')\"))\n");
    REQUIRE_OK(rules);
    qicad::Board b = parsed(zones());
    b.setStandardInputs(environment, &*rules);
    fillAndCheck(b, environment, &*rules);

    // A group of nothing near any zone can bring anything under the rule.
    const auto grouped = qicad::Board::parse(std::string(header) + "(group \"g\" (members))\n)");
    REQUIRE_OK(grouped);
    add(b, grouped->items().front());
    fillAndCheck(b, environment, &*rules);
    CHECK((filledOn(b, "F.Cu") == Names{"high", "mid", "low", "far"}));

    // A net new to the board moves those after it.
    add(b, track(60, 30, 70, "F.Cu", "NEW"));
    fillAndCheck(b, environment, &*rules);
    CHECK((filledOn(b, "F.Cu") == Names{"high", "mid", "low", "far"}));

    // Other edits are as they are without rules.
    add(b, track(105, 10, 115, "F.Cu", "VCC"));
    fillAndCheck(b, environment, &*rules);
    CHECK((filledOn(b, "F.Cu") == Names{"far"}));
}

TEST_CASE("zone fill job: without rules, a group counts for nothing") {
    auto b = filledBoard(zones());
    const auto grouped = qicad::Board::parse(std::string(header) + "(group \"g\" (members))\n)");
    REQUIRE_OK(grouped);
    add(b, grouped->items().front());
    fillAndCheck(b);
    CHECK(filledOn(b, "F.Cu").empty());
}

TEST_CASE("zone fill job: new standard inputs refill everything") {
    auto b = filledBoard(zones());
    const auto project = qicad::Project::parse(R"({"net_settings": {"classes": [{"name": "Default", "clearance": 1}]}})");
    REQUIRE_OK(project);
    qicad::Environment under;
    under.project = &*project;
    b.setStandardInputs(under, nullptr);
    fillAndCheck(b, under);
    CHECK((filledOn(b, "F.Cu") == Names{"high", "mid", "low", "far"}));
}

TEST_CASE("zone fill job: a board's thickness counts everywhere only if post-machining goes by it") {
    const auto thinned = [](qicad::Board& b) {
        REQUIRE_OK(b.transaction("Thin", [](qicad::Mutable<qicad::Board>& change) {
            qicad::board::GeneralSettings general;
            general.thickness = 0.8;
            change.setGeneralSettings(general);
        }));
    };
    // By the default stackup, this reaches the back only of the thinner board.
    auto machined = filledBoard(zones() + "(via (at 110 10) (size 1.2) (drill 0.4) (front_post_machining counterbore (size 1) (depth 1)) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))\n");
    thinned(machined);
    fillAndCheck(machined);
    CHECK((filledOn(machined, "B.Cu") == Names{"back"}));

    auto plain = filledBoard(zones());
    thinned(plain);
    fillAndCheck(plain);
    CHECK(filledOn(plain, "F.Cu").empty());
    CHECK(filledOn(plain, "B.Cu").empty());
}

TEST_CASE("zone fill job: what is not an item and no zone looks at refills nothing") {
    auto b = filledBoard(zones());
    const auto check = [&](auto&& edit) {
        REQUIRE_OK(b.transaction("Edit", edit));
        fillAndCheck(b);
        CHECK(filledOn(b, "F.Cu").empty());
        CHECK(filledOn(b, "B.Cu").empty());
    };
    check([](qicad::Mutable<qicad::Board>& change) { change.setVersion(1); });
    check([](qicad::Mutable<qicad::Board>& change) { change.setOrigin({5, 5}); });
    check([](qicad::Mutable<qicad::Board>& change) { change.setTitleBlock(qicad::TitleBlock{.title = "New"}); });
    check([](qicad::Mutable<qicad::Board>& change) { change.setProperties({{"A", "B"}}); });
    check([](qicad::Mutable<qicad::Board>& change) { change.addLeadingComment(qicad::Comment{"note"}); });
    // A layer that is not copper.
    check([&](qicad::Mutable<qicad::Board>& change) {
        auto table = b.layers();
        table.push_back({40, "User.1", qicad::board::LayerType::User, false, std::nullopt});
        change.setLayers(std::move(table));
    });
}

TEST_CASE("zone fill job: the title block counts where text shows it") {
    auto b = filledBoard(zones() + "(gr_text \"${TITLE}\" (at 102 10) (layer \"F.Cu\") (effects (font (size 1 1)) (justify left)))\n");
    REQUIRE_OK(b.transaction("Title", [](qicad::Mutable<qicad::Board>& change) { change.setTitleBlock(qicad::TitleBlock{.title = "A much longer title than there was"}); }));
    fillAndCheck(b);
    CHECK((filledOn(b, "F.Cu") == Names{"far"}));
}

TEST_CASE("zone fill job: a copper layer added or removed takes in only the zones on it") {
    auto b = filledBoard(zones() + square("VCC", "all", "*.Cu", 0, 200, 0, 220, 20));
    const auto table = b.layers();
    const qicad::board::LayerDefinition inner{1, "In1.Cu", qicad::board::LayerType::Signal, false, std::nullopt};
    auto with = table;
    with.insert(with.begin() + 1, inner);
    REQUIRE_OK(b.transaction("Add layer", [&](qicad::Mutable<qicad::Board>& change) { change.setLayers(with); }));
    fillAndCheck(b);
    CHECK(filledOn(b, "F.Cu").empty());
    CHECK(filledOn(b, "B.Cu").empty());
    CHECK((filledOn(b, "In1.Cu") == Names{"all"}));

    // Removed again: the fill there goes with it, and nothing else is filled.
    REQUIRE_OK(b.transaction("Remove layer", [&](qicad::Mutable<qicad::Board>& change) { change.setLayers(table); }));
    fillAndCheck(b);
    CHECK(filledOn(b, "F.Cu").empty());
}

TEST_CASE("zone fill job: a copper stack turned over is everywhere") {
    auto b = filledBoard(zones());
    auto turned = b.layers();
    std::ranges::swap(turned[0], turned[1]);
    REQUIRE_OK(b.transaction("Turn", [&](qicad::Mutable<qicad::Board>& change) { change.setLayers(turned); }));
    fillAndCheck(b);
    CHECK((filledOn(b, "F.Cu") == Names{"high", "mid", "low", "far"}));
}

TEST_CASE("zone fill job: default hatch positions take in hatched and thieving zones alone") {
    auto b = filledBoard(zones() + R"(
        (zone (net "GND") (layer "F.Cu") (name "hatched") (hatch edge 0.5) (fill yes (mode hatch) (hatch_thickness 1) (hatch_gap 1))
          (polygon (pts (xy 200 0) (xy 220 0) (xy 220 20) (xy 200 20)))))");
    qicad::board::Setup setup;
    qicad::board::ZoneDefaults defaults;
    qicad::board::ZoneLayerProperties at;
    at.layer = "F.Cu";
    at.hatchPosition = qicad::Point2d{0.5, 0.5};
    defaults.layerProperties.push_back(at);
    setup.zoneDefaults = defaults;
    REQUIRE_OK(b.transaction("Defaults", [&](qicad::Mutable<qicad::Board>& change) { change.setSetup(setup); }));
    fillAndCheck(b);
    CHECK((filledOn(b, "F.Cu") == Names{"hatched"}));
}

TEST_CASE("zone fill job: dash ratios take in zones near copper that could be dashed") {
    auto b = filledBoard(zones() + "(gr_line (start 102 10) (end 118 10) (stroke (width 0.2) (type dash)) (layer \"F.Cu\"))\n");
    const auto plotted = qicad::Board::parse(std::string(header) + "(setup (pcbplotparams (dashed_line_dash_ratio 6.0) (dashed_line_gap_ratio 2.0)))\n)");
    REQUIRE_OK(plotted);
    REQUIRE_OK(b.transaction("Plot", [&](qicad::Mutable<qicad::Board>& change) { change.setSetup(plotted->setup()); }));
    fillAndCheck(b);
    CHECK((filledOn(b, "F.Cu") == Names{"far"}));
}

namespace {

    /// A board of 100 mm square, with one zone wholly inside it, one over its right
    /// edge, one beyond that, one over the middle of its top, and one over its left.
    std::string edged(double right = 100) {
        const auto line = [](double x0, double y0, double x1, double y1) {
            return "(gr_line (start " + std::to_string(x0) + " " + std::to_string(y0) + ") (end " + std::to_string(x1) + " " + std::to_string(y1) + ") (stroke (width 0.1)) (layer \"Edge.Cuts\"))\n";
        };
        return line(0, 0, right, 0) + line(right, 0, right, 100) + line(right, 100, 0, 100) + line(0, 100, 0, 0) + square("GND", "inside", "F.Cu", 0, 10, 10, 30, 30) +
               square("GND", "across", "F.Cu", 0, 90, 40, 110, 60) + square("GND", "beyond", "F.Cu", 0, 120, 40, 140, 60) + square("GND", "top", "F.Cu", 0, 40, -10, 60, 10) + square("GND", "left", "F.Cu", 0, -10, 40, 10, 60) +
               square("GND", "back", "B.Cu", 0, 10, 10, 30, 30);
    }

    /// `b` with its first `count` items, its edges, replaced by those of `body`.
    void replaceEdges(qicad::Board& b, const std::string& body, std::size_t count = 4) {
        const auto parsed = qicad::Board::parse(std::string(header) + body + ")");
        REQUIRE_OK(parsed);
        REQUIRE_OK(b.transaction("Edges", [&](qicad::Mutable<qicad::Board>& change) -> qicad::Result<void> {
            for (std::size_t i = 0; i < count; ++i) {
                auto replaced = change.replaceItem(b.itemIds()[i], parsed->items()[i]);
                if (!replaced) {
                    return replaced;
                }
            }
            return {};
        }));
    }

}  // namespace

TEST_CASE("zone fill job: an edge moved refills the zones it or the region's change reaches") {
    auto b = filledBoard(edged());
    const auto* inside = &b.filledPolygons(zoneNamed(b, "inside"));
    // The right edge moves out a little, and the ends of the top and bottom edges
    // with it: `across` is cut elsewhere, and `top` is by an edge that is not
    // what it was.  `left` crosses an edge that has not moved, and stands.
    replaceEdges(b, edged(105));
    fillAndCheck(b);
    CHECK((filledOn(b, "F.Cu") == Names{"across", "top"}));
    CHECK(filledOn(b, "B.Cu").empty());
    CHECK(&b.filledPolygons(zoneNamed(b, "inside")) == inside);
}

TEST_CASE("zone fill job: an edge moved past a zone refills it, though it touches neither edge") {
    auto b = filledBoard(edged());
    // Out past `beyond`, which it was wholly off the board before, and now is on.
    replaceEdges(b, edged(150));
    fillAndCheck(b);
    CHECK((filledOn(b, "F.Cu") == Names{"across", "beyond", "top"}));
    CHECK(!b.filledPolygons(zoneNamed(b, "beyond")).empty());
}

TEST_CASE("zone fill job: an outline opened leaves zones wholly inside it standing") {
    auto b = filledBoard(edged());
    // Without an edge there is no valid region, so nothing is clipped: only what
    // reached outside it can change.
    const qicad::ItemId id = b.itemIds()[1];
    REQUIRE_OK(b.transaction("Remove", [&](qicad::Mutable<qicad::Board>& change) { return change.removeItem(id); }));
    fillAndCheck(b);
    CHECK((filledOn(b, "F.Cu") == Names{"across", "beyond", "top", "left"}));
    CHECK(filledOn(b, "B.Cu").empty());
    // Closed again, the same zones again.
    REQUIRE(b.undo());
    fillAndCheck(b);
    CHECK((filledOn(b, "F.Cu") == Names{"across", "beyond", "top", "left"}));
}

TEST_CASE("zone fill job: a cutout in the board refills the zones it is in") {
    auto b = filledBoard(edged());
    const auto cutout = qicad::Board::parse(std::string(header) + "(gr_circle (center 20 20) (end 25 20) (stroke (width 0.1)) (fill no) (layer \"Edge.Cuts\"))\n)");
    REQUIRE_OK(cutout);
    add(b, cutout->items().front());
    fillAndCheck(b);
    CHECK((filledOn(b, "F.Cu") == Names{"inside"}));
    CHECK((filledOn(b, "B.Cu") == Names{"back"}));
}

TEST_CASE("zone fill job: an edge's clearance reaches a zone it is near, not in") {
    auto b = filledBoard(square("GND", "z", "F.Cu", 0, 0, 0, 10, 10) + square("GND", "other", "F.Cu", 0, 50, 0, 60, 10));
    // A short shape on Edge.Cuts just off the zone, not closing any region.
    qicad::board::ShapeItem edge{qicad::geo::RigidTransform{{10.2, 5}}, "Edge.Cuts"};
    edge.shape = qicad::geo::Line2d{{0, 0}, {1, 0}};
    add(b, edge);
    fillAndCheck(b);
    CHECK((filledOn(b, "F.Cu") == Names{"z"}));
}

TEST_CASE("zone fill job: fills another way start it afresh") {
    auto b = filledBoard(zones());
    REQUIRE_OK(b.setZoneFill(zoneNamed(b, "far"), {}));
    fillAndCheck(b);
    CHECK((filledOn(b, "F.Cu") == Names{"high", "mid", "low", "far"}));
}

namespace {

    /// Random edits of `b`, each followed by the job, whose result must always be
    /// what filling the whole board makes.
    void editAtRandom(qicad::Board& b, unsigned seed, int steps, const qicad::Environment& under, const qicad::CustomRules* rules) {
        std::mt19937 random(seed);
        const auto pick = [&](std::size_t count) { return std::uniform_int_distribution<std::size_t>(0, count - 1)(random); };
        const auto number = [&](double low, double high) { return std::uniform_real_distribution<double>(low, high)(random); };
        const std::array<std::string, 2> layers{"F.Cu", "B.Cu"};
        const std::array<std::string, 3> nets{"GND", "VCC", ""};
        // Which kind of item is at each place.
        const auto indexOf = [&](auto&& wanted) -> std::optional<std::size_t> {
            std::vector<std::size_t> found;
            for (std::size_t i = 0; i < b.items().size(); ++i) {
                if (wanted(b.items()[i])) {
                    found.push_back(i);
                }
            }
            return found.empty() ? std::nullopt : std::optional(found[pick(found.size())]);
        };
        const auto isZone = [](const qicad::board::Item& item) { return qicad::holdsAlternative<qicad::board::ZoneItem>(item); };
        const auto isTrack = [](const qicad::board::Item& item) { return qicad::holdsAlternative<qicad::board::SegmentItem>(item); };
        const auto isVia = [](const qicad::board::Item& item) { return qicad::holdsAlternative<qicad::board::ViaItem>(item); };
        const auto isFootprint = [](const qicad::board::Item& item) { return qicad::holdsAlternative<qicad::board::FootprintInstanceItem>(item); };
        std::size_t partial = 0;
        for (int step = 0; step < steps; ++step) {
            qicad::Result<void> done;
            const auto replace = [&](std::size_t index, qicad::board::Item item) {
                const qicad::ItemId id = b.itemIds()[index];
                done = b.transaction("Replace", [&](qicad::Mutable<qicad::Board>& change) { return change.replaceItem(id, item); });
            };
            switch (pick(15)) {
                case 0:
                case 1: {
                    const double x = number(0, 110);
                    done = b.transaction("Track", [&](qicad::Mutable<qicad::Board>& change) { change.addItem(track(x, number(0, 20), x + number(1, 15), layers[pick(2)], nets[pick(3)])); });
                    break;
                }
                case 2:
                    done = b.transaction("Via", [&](qicad::Mutable<qicad::Board>& change) { change.addItem(via(number(0, 120), number(0, 20), nets[pick(3)])); });
                    break;
                case 3:
                    if (const auto at = indexOf(isTrack)) {
                        const qicad::ItemId id = b.itemIds()[*at];
                        done = b.transaction("Remove", [&](qicad::Mutable<qicad::Board>& change) { return change.removeItem(id); });
                    }
                    break;
                case 4:
                    if (const auto at = indexOf(isVia)) {
                        auto moved = b.items()[*at];
                        qicad::get<qicad::board::ViaItem>(moved).setPosition(qicad::geo::RigidTransform{{number(0, 120), number(0, 20)}});
                        replace(*at, std::move(moved));
                    }
                    break;
                case 5:
                    if (const auto at = indexOf(isTrack)) {
                        auto widened = b.items()[*at];
                        qicad::get<qicad::board::SegmentItem>(widened).width = number(0.1, 1.5);
                        replace(*at, std::move(widened));
                    }
                    break;
                case 6:
                    if (const auto at = indexOf(isZone)) {
                        auto reranked = b.items()[*at];
                        qicad::get<qicad::board::ZoneItem>(reranked).priority = static_cast<std::int64_t>(pick(5));
                        replace(*at, std::move(reranked));
                    }
                    break;
                case 7:
                    if (const auto at = indexOf(isZone)) {
                        auto renetted = b.items()[*at];
                        qicad::get<qicad::board::ZoneItem>(renetted).net = qicad::NetName{nets[pick(2)]};
                        replace(*at, std::move(renetted));
                    }
                    break;
                case 8:
                    if (const auto at = indexOf(isZone); at && b.zoneFills().size() > 3) {
                        const qicad::ItemId id = b.itemIds()[*at];
                        done = b.transaction("Remove zone", [&](qicad::Mutable<qicad::Board>& change) { return change.removeItem(id); });
                    }
                    break;
                case 9: {
                    const double x = number(0, 100);
                    const double y = number(0, 10);
                    const auto zone = qicad::Board::parse(std::string(header) + square(nets[pick(2)], "added", layers[pick(2)], static_cast<int>(pick(5)), x, y, x + number(5, 30), y + number(5, 15)) + ")");
                    REQUIRE_OK(zone);
                    done = b.transaction("Zone", [&](qicad::Mutable<qicad::Board>& change) { change.addItem(zone->items().front()); });
                    break;
                }
                case 10:
                    if (const auto at = indexOf(isFootprint)) {
                        auto moved = b.items()[*at];
                        auto& footprint = qicad::get<qicad::board::FootprintInstanceItem>(moved);
                        footprint.setTransform(qicad::geo::SimilarityTransform({number(0, 120), number(0, 20)}, qicad::Angled::degrees(number(0, 360)), {1.0, 1.0}));
                        replace(*at, std::move(moved));
                    }
                    break;
                case 11:
                    (void)b.undo();
                    break;
                case 12: {
                    // The outline moved, through the zones, closed or (rarely) not.
                    std::vector<std::size_t> edges;
                    for (std::size_t i = 0; i < b.items().size(); ++i) {
                        const auto* shape = qicad::getIf<qicad::board::ShapeItem>(&b.items()[i]);
                        if (shape != nullptr && shape->layer() == "Edge.Cuts") {
                            edges.push_back(i);
                        }
                    }
                    if (edges.size() == 4) {
                        const double top = number(-10, 15);
                        const double right = number(60, 130);
                        const double bottom = number(15, 40);
                        const double left = number(-10, 15);
                        const auto line = [](double x0, double y0, double x1, double y1) {
                            return "(gr_line (start " + std::to_string(x0) + " " + std::to_string(y0) + ") (end " + std::to_string(x1) + " " + std::to_string(y1) + ") (stroke (width 0.1)) (layer \"Edge.Cuts\"))\n";
                        };
                        const bool open = pick(8) == 0;
                        const auto parsedEdges = qicad::Board::parse(std::string(header) + line(left, top, right, top) + line(right, top, right, bottom + (open ? 1.0 : 0.0)) + line(right, bottom, left, bottom) + line(left, bottom, left, top) + ")");
                        REQUIRE_OK(parsedEdges);
                        done = b.transaction("Outline", [&](qicad::Mutable<qicad::Board>& change) -> qicad::Result<void> {
                            for (std::size_t e = 0; e < edges.size(); ++e) {
                                auto replaced = change.replaceItem(b.itemIds()[edges[e]], parsedEdges->items()[e]);
                                if (!replaced) {
                                    return replaced;
                                }
                            }
                            return {};
                        });
                    }
                    break;
                }
                case 13:
                    done = b.transaction("Title", [&](qicad::Mutable<qicad::Board>& change) { change.setTitleBlock(qicad::TitleBlock{.title = std::string(pick(30), 'x')}); });
                    break;
                default:
                    (void)b.redo();
                    break;
            }
            REQUIRE_OK(done);
            fillAndCheck(b, under, rules);
            const auto last = qicad::detail::BoardAccess::lastFill(b);
            REQUIRE(last != nullptr);
            std::size_t all = 0;
            for (const auto& zone : b.zones()) {
                all += zone.layers.size();
            }
            partial += last->filled.size() < all ? 1U : 0U;
        }
        // The test is worth little if every run filled everything.
        CHECK(partial > static_cast<std::size_t>(steps) / 4);
    }

    const char* const busy = R"(
        (via (at 5 5) (size 0.8) (drill 0.4) (layers "F.Cu" "B.Cu") (net "GND"))
        (via (at 25 5) (size 0.8) (drill 0.4) (layers "F.Cu" "B.Cu") (net "VCC"))
        (via (at 35 15) (size 0.8) (drill 0.4) (layers "F.Cu" "B.Cu") (remove_unused_layers yes) (net "GND"))
        (segment (start 2 15) (end 38 15) (width 0.3) (layer "F.Cu") (net "VCC"))
        (segment (start 50 3) (end 130 3) (width 0.3) (layer "B.Cu") (net "GND"))
        (footprint "L:R" (layer "F.Cu") (at 110 10)
          (pad "1" smd rect (at -2 0) (size 1 2) (layers "F.Cu") (net "GND"))
          (pad "2" thru_hole circle (at 2 0) (size 1.5 1.5) (drill 0.8) (layers "*.Cu") (net "VCC")))
        (footprint "L:Poured" (layer "F.Cu") (at 50 10)
          (property "Reference" "R7" (at 0 3) (layer "F.Cu") (effects (font (size 1 1))))
          (fp_text user "${REFERENCE}" (at 0 -3) (layer "F.Cu") (effects (font (size 1 1))))
          (pad "1" smd rect (at 0 0) (size 1 1) (layers "F.Cu") (net "VCC"))
          (zone (net "VCC") (layer "F.Cu") (name "child") (priority 3) (polygon (pts (xy -4 -4) (xy 4 -4) (xy 4 4) (xy -4 4)))))
        (gr_text "${TITLE} ${R7:REFERENCE} ${DRILL_SITES}" (at 20 18) (layer "F.Cu") (effects (font (size 1 1)) (justify left)))
        (gr_line (start -10 -10) (end 130 -10) (stroke (width 0.1)) (layer "Edge.Cuts"))
        (gr_line (start 130 -10) (end 130 40) (stroke (width 0.1)) (layer "Edge.Cuts"))
        (gr_line (start 130 40) (end -10 40) (stroke (width 0.1)) (layer "Edge.Cuts"))
        (gr_line (start -10 40) (end -10 -10) (stroke (width 0.1)) (layer "Edge.Cuts"))
    )";

}  // namespace

// A case for each seed, so that none takes long.
namespace {

    void fillThroughEdits(unsigned seed) {
        qicad::Board b = parsed(zones() + busy);
        fillAndCheck(b);
        editAtRandom(b, seed, 40, environment, nullptr);
    }

}  // namespace

TEST_CASE("zone fill job: through any edits, what it leaves is what filling the whole board makes, 1") { fillThroughEdits(1); }

TEST_CASE("zone fill job: through any edits, what it leaves is what filling the whole board makes, 2") { fillThroughEdits(2); }

TEST_CASE("zone fill job: through any edits, what it leaves is what filling the whole board makes, 3") { fillThroughEdits(3); }

TEST_CASE("zone fill job: under rules too") {
    auto rules = qicad::CustomRules::parse(
        "(version 1)\n"
        "(rule \"wide\" (constraint clearance (min 1mm)) (condition \"A.NetName == 'VCC' && B.Type == 'Zone'\"))\n"
        "(rule \"tracks\" (constraint physical_clearance (min 0.4mm)) (condition \"A.Type == 'Track' && B.Type == 'Zone'\"))\n");
    REQUIRE_OK(rules);
    qicad::Board b = parsed(zones() + busy);
    b.setStandardInputs(environment, &*rules);
    fillAndCheck(b, environment, &*rules);
    editAtRandom(b, 7, 40, environment, &*rules);
}
