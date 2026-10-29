// Refilling zones: which zones are filled and in what order, writing the
// results back, and abandoning a refill when the board changes.
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "KiCad/Board.hpp"
#include "KiCad/Board/Item.hpp"
#include "KiCad/Board/ZoneItem.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/Project.hpp"
#include "KiCad/ZoneIterator.hpp"
#include "TestFramework.hpp"

namespace {

    /// Zones named for their priority, the "fp" one inside a footprint.
    constexpr const char* zonedBoard = R"((kicad_pcb (version 20260206) (generator "test")
        (zone (net "A") (layer "F.Cu") (name "p1") (priority 1) (polygon (pts (xy 0 0) (xy 1 0) (xy 1 1))))
        (zone (net "B") (layer "F.Cu") (name "p0") (polygon (pts (xy 0 0) (xy 1 0) (xy 1 1))))
        (footprint "Zoned" (layer "F.Cu") (at 0 0)
            (zone (layer "F.Cu") (name "fp") (priority 2) (polygon (pts (xy 0 0) (xy 1 0) (xy 1 1)))))
        (zone (net "C") (layer "F.Cu") (name "p3") (priority 3) (polygon (pts (xy 0 0) (xy 1 0) (xy 1 1))))
        (zone (net "D") (layer "F.Cu") (name "p1b") (priority 1) (polygon (pts (xy 0 0) (xy 1 0) (xy 1 1))))))";

    /// Collects a refill's completions, for waiting on from the test's thread.
    struct Collector {
        std::mutex mutex;
        std::condition_variable changed;
        std::vector<kicad::board::ZoneFillResult> results;
        std::vector<kicad::Error> errors;

        kicad::board::ZoneFillCompletion completion() {
            return [this](kicad::Result<kicad::board::ZoneFillResult> result) {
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
            return changed.wait_for(lock, std::chrono::seconds(10), [&] { return results.size() >= count || !errors.empty(); });
        }
    };

    std::vector<std::string> namesOf(kicad::Board& board, const std::vector<kicad::board::ZoneFillResult>& results) {
        std::vector<std::string> names;
        for (const auto& result : results) {
            const auto zone = board.applyZoneFill(result);
            names.push_back(zone ? (*zone)->name : "error");
        }
        return names;
    }

    const kicad::board::ZoneItem& zoneNamed(const kicad::Board& board, const std::string& name) {
        for (const auto& zone : board.zones()) {
            if (zone.name == name) {
                return zone;
            }
        }
        throw std::logic_error("no zone named " + name);
    }

}  // namespace

TEST_CASE("zone filling: every zone is filled, highest priority first, ties in item order") {
    auto board = kicad::Board::parse(zonedBoard);
    REQUIRE_OK(board);
    Collector collector;
    board->refillZones(kicad::Project(), collector.completion());
    REQUIRE(collector.waitFor(5));
    CHECK(collector.errors.empty());
    CHECK(namesOf(*board, collector.results) == (std::vector<std::string>{"p3", "fp", "p1", "p1b", "p0"}));
}

TEST_CASE("zone filling: one zone brings the zones of lower priority with it, unless asked not to") {
    auto board = kicad::Board::parse(zonedBoard);
    REQUIRE_OK(board);
    {
        Collector collector;
        board->refillZone(zoneNamed(*board, "fp"), kicad::Project(), collector.completion());
        REQUIRE(collector.waitFor(4));
        CHECK(namesOf(*board, collector.results) == (std::vector<std::string>{"fp", "p1", "p1b", "p0"}));
    }
    {
        Collector collector;
        board->refillZone(zoneNamed(*board, "p1"), kicad::Project(), collector.completion(), false);
        REQUIRE(collector.waitFor(1));
        CHECK(namesOf(*board, collector.results) == (std::vector<std::string>{"p1"}));
    }
}

TEST_CASE("zone filling: a list of zones brings those below the highest of them") {
    auto board = kicad::Board::parse(zonedBoard);
    REQUIRE_OK(board);
    Collector collector;
    auto named = board->zones();
    // The zones from "p0" (item 1) on: p0, fp, p3, p1b.
    ++named;
    board->refillZones(named, kicad::Project(), collector.completion());
    REQUIRE(collector.waitFor(5));
    CHECK(namesOf(*board, collector.results) == (std::vector<std::string>{"p3", "fp", "p1", "p1b", "p0"}));
}

TEST_CASE("zone filling: a zone not on the board fails at once") {
    auto board = kicad::Board::parse(zonedBoard);
    REQUIRE_OK(board);
    const kicad::board::ZoneItem stranger;
    Collector collector;
    board->refillZone(stranger, kicad::Project(), collector.completion());
    REQUIRE(collector.errors.size() == 1);
    CHECK(collector.errors[0].code == kicad::ErrorCode::InvalidArgument);
}

TEST_CASE("zone filling: results are written back to top-level and footprint zones as undoable steps") {
    auto board = kicad::Board::parse(zonedBoard);
    REQUIRE_OK(board);
    Collector collector;
    board->refillZones(kicad::Project(), collector.completion());
    REQUIRE(collector.waitFor(5));
    for (auto result : collector.results) {
        kicad::board::FilledPolygon fill;
        fill.layer = "F.Cu";
        result.filledPolygons = {fill};
        REQUIRE_OK(board->applyZoneFill(result));
    }
    for (const auto& zone : board->zones()) {
        REQUIRE(zone.filledPolygons.size() == 1);
        CHECK_EQ(zone.filledPolygons[0].layer, std::string("F.Cu"));
    }
    CHECK(board->undo());
    CHECK(zoneNamed(*board, "p0").filledPolygons.empty());
    CHECK_EQ(zoneNamed(*board, "p3").filledPolygons.size(), std::size_t{1});
}

TEST_CASE("zone filling: a change to the board refuses the remaining results") {
    auto board = kicad::Board::parse(zonedBoard);
    REQUIRE_OK(board);
    Collector collector;
    board->refillZones(kicad::Project(), collector.completion());
    REQUIRE(collector.waitFor(5));
    REQUIRE_OK(board->applyZoneFill(collector.results[0]));
    REQUIRE_OK(board->transaction("Edit", [](kicad::Mutable<kicad::Board>& change) { change.setVersion(1); }));
    const auto refused = board->applyZoneFill(collector.results[1]);
    REQUIRE(!refused);
    CHECK(refused.error().code == kicad::ErrorCode::DocumentChanged);
    // Once refused, the refill stays abandoned.
    CHECK(!board->applyZoneFill(collector.results[2]));
}
