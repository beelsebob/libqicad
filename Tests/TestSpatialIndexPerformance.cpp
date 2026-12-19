/// @file
/// How long the spatial index takes to build, to bring up to date after an edit
/// and to look in, and how that grows with the number of items on the board.
/// Each case checks its results, a time limit at its largest size and how fast
/// the time grows, and prints what it measured.  The limits are for an optimised
/// library on a desktop machine; an unoptimised one gets `slowdown` times as long.
#include <chrono>
#include <cmath>
#include <cstddef>
#include <functional>
#include <iomanip>
#include <iostream>
#include <string>

#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Board/SpatialIndex.hpp"
#include "QiCad/Environment.hpp"
#include "TestFramework.hpp"

namespace {

#if defined(QICAD_OPTIMISED_LIBRARY)
    constexpr double slowdown = 1;
#else
    constexpr double slowdown = 40;
#endif

    // The shortest of several runs of `work`, in seconds: run until the runs
    // add up to a tenth of a second, at least three times (so that one burst
    // of other work cannot decide it) and at most five.
    double seconds(const std::function<void()>& work) {
        double best = 0;
        double total = 0;
        for (int run = 0; run < 5 && (run < 3 || total < 0.1); ++run) {
            const auto start = std::chrono::steady_clock::now();
            work();
            const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            best = run == 0 ? elapsed : std::min(best, elapsed);
            total += elapsed;
        }
        return best;
    }

    /// A board of `count` cells in rows of 100, 10 mm square, each holding tracks
    /// on the front, a via and a two-pad footprint, every sixteenth with a zone
    /// on both copper layers: about 22 items a cell, each with the same few
    /// neighbours however big the board.
    qicad::Board gridBoard(int count) {
        std::string nets = "(net 0 \"\") (net 1 \"GND\")";
        for (int n = 0; n < 50; ++n) {
            nets += " (net " + std::to_string(n + 2) + " \"N" + std::to_string(n) + "\")";
        }
        std::string body;
        for (int i = 0; i < count; ++i) {
            const int x = (i % 100) * 10;
            const int y = (i / 100) * 10;
            const auto at = [&](double dx, double dy) { return std::to_string(x + dx) + " " + std::to_string(y + dy); };
            const auto net = [&](int k) { return "(net \"N" + std::to_string((i * 3 + k) % 50) + "\")"; };
            if (i % 16 == 0) {
                body += "(zone (net \"GND\") (layers \"F.Cu\" \"B.Cu\") (polygon (pts (xy " + at(0.5, 0.5) + ") (xy " + at(9.5, 0.5) + ") (xy " + at(9.5, 9.5) +
                        ") (xy " + at(0.5, 9.5) + "))))\n";
            }
            for (int t = 0; t < 20; ++t) {
                const double row = 1.0 + 0.3 * t;
                body += "(segment (start " + at(1, row) + ") (end " + at(9, row) + ") (width 0.2) (layer \"F.Cu\") " + net(t) + ")\n";
            }
            body += "(via (at " + at(5, 8) + ") (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") " + net(1) + ")\n";
            body += "(footprint \"L:R\" (layer \"F.Cu\") (at " + at(5, 9) + ")\n  (property \"Reference\" \"R" + std::to_string(i) +
                    "\" (at 0 0) (layer \"F.SilkS\") (effects (font (size 1 1))))\n  (pad \"1\" smd rect (at -1 0) (size 1 1) (layers \"F.Cu\") " + net(2) +
                    ")\n  (pad \"2\" thru_hole circle (at 1 0) (size 1 1) (drill 0.5) (layers \"*.Cu\") " + net(3) + "))\n";
        }
        auto parsed = qicad::Board::parse("(kicad_pcb (version 20260206)\n  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (37 \"F.SilkS\" user))\n  " + nets + "\n" +
                                          body + ")");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsed.error().message);
            return qicad::Board{};
        }
        return std::move(*parsed);
    }

}  // namespace

TEST_CASE("spatial index performance: built in time proportional to the items") {
    const qicad::Environment environment;
    constexpr int size = 500;
    constexpr int factor = 10;
    const qicad::Board small = gridBoard(size);
    const qicad::Board large = gridBoard(size * factor);

    const qicad::board::SpatialIndex built(large, environment);
    CHECK(built.entries("F.Cu").size() > large.items().size());

    const double smallTime = seconds([&] { const qicad::board::SpatialIndex index(small, environment); });
    const double largeTime = seconds([&] { const qicad::board::SpatialIndex index(large, environment); });
    const double exponent = std::log(largeTime / smallTime) / std::log(double{factor});
    std::cout << "    spatial index, " << large.items().size() << " items: " << std::fixed << std::setprecision(1) << largeTime * 1000 << " ms ("
              << smallTime * 1000 << " ms for " << small.items().size() << ", growing as n^" << std::setprecision(2) << exponent << ")\n";
    CHECK(largeTime < 2.0 * slowdown);
    CHECK(exponent < 1.5);
}

TEST_CASE("spatial index performance: an edit costs far less than building again") {
    const qicad::Environment environment;
    qicad::Board board = gridBoard(5000);
    const qicad::board::SpatialIndex first(board, environment);

    // A track added on the back leaves every other layer's tree alone.
    REQUIRE_OK(board.transaction("Add", [&](qicad::Mutable<qicad::Board>& change) {
        qicad::board::SegmentItem track{qicad::geo::RigidTransform{{0, -5}}, "B.Cu"};
        track.end = qicad::Vector2d{10, 0};
        track.width = 0.2;
        change.addItem(track);
    }));

    const double fresh = seconds([&] { const qicad::board::SpatialIndex index(board, environment); });
    const double updated = seconds([&] { const qicad::board::SpatialIndex index(first, board, environment); });
    std::cout << "    one track added among " << board.items().size() << " items: " << std::fixed << std::setprecision(2) << updated * 1000 << " ms ("
              << fresh * 1000 << " ms building afresh)\n";
    CHECK(updated < fresh / 2);
    const qicad::board::SpatialIndex index(first, board, environment);
    CHECK(index.treesSharedWith(first) == first.layers().size() - 1);
}

TEST_CASE("spatial index performance: text showing variables costs an edit nothing") {
    // Every footprint with `${REFERENCE}` on it, as real ones have: expanded once,
    // and not again until the footprint is edited.
    const qicad::Environment environment;
    constexpr int count = 5000;
    std::string body;
    for (int i = 0; i < count; ++i) {
        const auto at = std::to_string((i % 100) * 10) + " " + std::to_string((i / 100) * 10);
        body += "(footprint \"L:R\" (layer \"F.Cu\") (at " + at + ")\n  (property \"Reference\" \"R" + std::to_string(i) +
                "\" (at 0 0) (layer \"F.SilkS\") (effects (font (size 1 1))))\n  (fp_text user \"${REFERENCE}\" (at 0 2) (layer \"F.Fab\") (effects (font (size 1 1))))\n"
                "  (pad \"1\" smd rect (at -1 0) (size 1 1) (layers \"F.Cu\") (net \"N\")))\n";
    }
    auto parsed = qicad::Board::parse("(kicad_pcb (version 20260206)\n  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (37 \"F.SilkS\" user) (49 \"F.Fab\" user))\n  (net 0 \"\") (net 1 \"N\")\n" + body + ")");
    REQUIRE_OK(parsed);
    qicad::Board& board = *parsed;
    // Once only: a job asked for again has nothing to do.
    const auto once = [&] {
        const auto start = std::chrono::steady_clock::now();
        board.startJob<qicad::board::JobKind::SpatialIndex>();
        board.waitForJobs();
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    };
    const double first = once();
    double edited = 0;
    for (int i = 0; i < 3; ++i) {
        REQUIRE_OK(board.transaction("Add", [&](qicad::Mutable<qicad::Board>& change) {
            qicad::board::SegmentItem track{qicad::geo::RigidTransform{{0, -5.0 - i}}, "B.Cu"};
            track.end = qicad::Vector2d{10, 0};
            track.width = 0.2;
            change.addItem(track);
        }));
        edited = once();
    }
    std::cout << "    one track among " << count << " footprints showing variables: " << std::fixed << std::setprecision(2) << edited * 1000 << " ms (" << first * 1000 << " ms the first time)\n";
    CHECK(edited < first / 2);
}

TEST_CASE("spatial index performance: looking takes the same time however big the board") {
    const qicad::Environment environment;
    constexpr int size = 500;
    constexpr int factor = 10;
    const qicad::Board small = gridBoard(size);
    const qicad::Board large = gridBoard(size * factor);
    const qicad::board::SpatialIndex smallIndex(small, environment);
    const qicad::board::SpatialIndex largeIndex(large, environment);

    const auto look = [](const qicad::board::SpatialIndex& index) {
        std::size_t found = 0;
        for (int i = 0; i < 2000; ++i) {
            const double x = (i % 100) * 10.0;
            const double y = (i % 5) * 10.0;
            found += index.overlapping("F.Cu", qicad::geo::Box2d{{x + 4, y + 4}, {x + 5, y + 5}}).size();
        }
        return found;
    };
    CHECK(look(smallIndex) == look(largeIndex));
    const double smallTime = seconds([&] { (void)look(smallIndex); });
    const double largeTime = seconds([&] { (void)look(largeIndex); });
    std::cout << "    2000 lookups: " << std::fixed << std::setprecision(2) << largeTime * 1000 << " ms among " << large.items().size() << " items (" << smallTime * 1000
              << " ms among " << small.items().size() << ")\n";
    CHECK(largeTime < smallTime * 4);
}

TEST_CASE("spatial index performance: candidate pairs are found in time proportional to the items") {
    const qicad::Environment environment;
    constexpr int size = 500;
    constexpr int factor = 10;
    const qicad::Board small = gridBoard(size);
    const qicad::Board large = gridBoard(size * factor);
    const qicad::board::SpatialIndex smallIndex(small, environment);
    const qicad::board::SpatialIndex largeIndex(large, environment);
    const auto count = [](const qicad::board::SpatialIndex& index) {
        std::size_t pairs = 0;
        index.forEachPair("F.Cu", 0.2, [&](const qicad::board::SpatialIndex::Entry&, const qicad::board::SpatialIndex::Entry&) { ++pairs; });
        return pairs;
    };
    const double smallTime = seconds([&] { (void)count(smallIndex); });
    const double largeTime = seconds([&] { (void)count(largeIndex); });
    const double exponent = std::log(largeTime / smallTime) / std::log(double{factor});
    std::cout << "    " << count(largeIndex) << " candidate pairs: " << std::fixed << std::setprecision(1) << largeTime * 1000 << " ms (growing as n^"
              << std::setprecision(2) << exponent << ")\n";
    CHECK(largeTime < 2.0 * slowdown);
    CHECK(exponent < 1.5);
}
