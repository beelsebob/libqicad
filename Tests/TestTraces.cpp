/// @file
/// Traces: tracks that are one polyline, kept in the board's embedded metadata, or found by their ends.
#include <string>
#include <utility>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Board/TrackItems.hpp"
#include "QiCad/Board/Traces.hpp"
#include "TestFramework.hpp"

using qicad::board::Trace;
using qicad::board::TracePiece;

namespace {

    std::string uuid(int n) { return "b0000000-0000-4000-8000-00000000000" + std::to_string(n); }

    std::string segment(int n, const std::string& start, const std::string& end, const std::string& net = "GND", const std::string& layer = "F.Cu") {
        return "(segment (start " + start + ") (end " + end + ") (width 0.2) (layer \"" + layer + "\") (net \"" + net + "\") (uuid \"" + uuid(n) + "\"))\n";
    }

    qicad::Board parsed(const std::string& items) {
        auto board = qicad::Board::parse("(kicad_pcb (version 20260206) (generator \"test\") (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal))\n" + items + ")");
        REQUIRE(board);
        return std::move(*board);
    }

    /// `board` with its tracks stitched.
    qicad::Board stitched(qicad::Board board) {
        auto items = board.items();
        qicad::board::stitchTraces(items);
        REQUIRE_OK(board.transaction("Stitch", [&](auto& m) -> qicad::Result<void> {
            m.setItems(items);
            return {};
        }));
        return board;
    }

    std::string written(const qicad::Board& board) {
        auto text = board.serialize();
        REQUIRE(text);
        return *text;
    }

    /// How many tracks are in each trace.
    std::vector<std::size_t> sizes(const qicad::Board& board) {
        std::vector<std::size_t> out;
        for (const auto& trace : qicad::board::traces(board.items())) {
            out.push_back(trace.pieces.size());
        }
        return out;
    }

    using Sizes = std::vector<std::size_t>;

    const std::string bent = segment(1, "0 0", "10 0") + segment(3, "20 10", "20 0") + segment(2, "20 0", "10 0.005");

}  // namespace

TEST_CASE("traces: tracks that meet are stitched, whichever way round they are") {
    const auto plain = parsed(bent);
    CHECK(sizes(plain) == Sizes({1, 1, 1}));
    const auto board = stitched(parsed(bent));
    const auto traces = qicad::board::traces(board.items());
    REQUIRE(traces.size() == 1);
    CHECK(traces[0].pieces == std::vector<TracePiece>({{0, false}, {2, true}, {1, true}}));
}

TEST_CASE("traces: are not stitched across a junction, a via, a pad, a gap, or another net, layer or lock") {
    const std::string first = segment(1, "0 0", "10 0");
    const std::string second = segment(2, "10 0", "10 10");
    CHECK(sizes(stitched(parsed(first + second))) == Sizes({2}));
    CHECK(sizes(stitched(parsed(first + second + segment(3, "10 0", "20 0")))) == Sizes({1, 1, 1}));
    CHECK(sizes(stitched(parsed(first + second + "(via (at 10 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\"))"))) == Sizes({1, 1}));
    const auto pad = [](const std::string& layer) {
        return "(footprint \"A:B\" (layer \"" + layer + "\") (at 9 0) (pad \"1\" smd rect (at 1 0) (size 1 1) (layers \"" + layer + "\") (net \"GND\")))";
    };
    CHECK(sizes(stitched(parsed(first + second + pad("F.Cu")))) == Sizes({1, 1}));
    CHECK(sizes(stitched(parsed(first + second + pad("B.Cu")))) == Sizes({2}));
    CHECK(sizes(stitched(parsed(first + segment(2, "10.02 0", "10 10")))) == Sizes({1, 1}));
    CHECK(sizes(stitched(parsed(first + segment(2, "10 0", "10 10", "VCC")))) == Sizes({1, 1}));
    CHECK(sizes(stitched(parsed(first + segment(2, "10 0", "10 10", "GND", "B.Cu")))) == Sizes({1, 1}));
    CHECK(sizes(stitched(parsed(first + "(segment (start 10 0) (end 10 10) (width 0.2) (locked yes) (layer \"F.Cu\") (net \"GND\"))"))) == Sizes({1, 1}));
}

TEST_CASE("traces: loops and arcs are stitched") {
    CHECK(sizes(stitched(parsed(segment(1, "0 0", "10 0") + segment(2, "10 0", "10 10") + segment(3, "10 10", "0 0")))) == Sizes({3}));
    const std::string arc = "(arc (start 10 0) (mid 13.535534 1.464466) (end 15 5) (width 0.2) (layer \"F.Cu\") (net \"GND\") (uuid \"" + uuid(2) + "\"))\n";
    CHECK(sizes(stitched(parsed(segment(1, "0 0", "10 0") + arc + segment(3, "15 5", "15 9")))) == Sizes({3}));
}

TEST_CASE("traces: are written as tracks, and read back from the metadata") {
    const auto plain = parsed(bent);
    CHECK(written(plain).find("qicad_metadata") == std::string::npos);
    const std::string text = written(stitched(parsed(bent)));
    CHECK(text.find("qicad_metadata.json") != std::string::npos);
    CHECK(text.find("(start 20 10)") != std::string::npos);
    auto board = qicad::Board::parse(text);
    REQUIRE(board);
    CHECK(board->embeddedFiles().empty());
    const auto traces = qicad::board::traces(board->items());
    REQUIRE(traces.size() == 1);
    CHECK(traces[0].pieces == std::vector<TracePiece>({{0, false}, {2, true}, {1, true}}));
    CHECK_EQ(written(*board), text);
}

TEST_CASE("traces: what the metadata says is one is, where stitching would not join it") {
    // A trace runs on through a junction.
    auto board = stitched(parsed(segment(1, "0 0", "10 0") + segment(2, "10 0", "20 0")));
    REQUIRE_OK(board.transaction("Add", [&](auto& m) -> qicad::Result<void> {
        m.addItem(parsed(segment(3, "10 0", "10 10")).items().front());
        return {};
    }));
    CHECK(sizes(board) == Sizes({2, 1}));
    auto again = qicad::Board::parse(written(board));
    REQUIRE(again);
    CHECK(sizes(*again) == Sizes({2, 1}));
    CHECK(sizes(stitched(std::move(*again))) == Sizes({2, 1}));
}

TEST_CASE("traces: metadata that no longer fits is dropped, and the tracks stitched") {
    std::string text = written(stitched(parsed(bent)));
    const auto at = text.find("(start 20 0)");
    REQUIRE(at != std::string::npos);
    text.replace(at, 12, "(start 21 0)");
    auto moved = qicad::Board::parse(text);
    REQUIRE(moved);
    CHECK(sizes(*moved) == Sizes({1, 1, 1}));
    CHECK(sizes(stitched(std::move(*moved))) == Sizes({2, 1}));
}

TEST_CASE("traces: a track with no trace joins the one it runs on from") {
    auto board = stitched(parsed(segment(1, "0 0", "10 0") + segment(2, "10 0", "20 0")));
    REQUIRE_OK(board.transaction("Add", [&](auto& m) -> qicad::Result<void> {
        m.addItem(parsed(segment(3, "20 0", "20 10")).items().front());
        return {};
    }));
    CHECK(sizes(stitched(std::move(board))) == Sizes({3}));
}

namespace {

    /// `board` with all its traces made one bus, those of one track too.
    qicad::Board bussed(qicad::Board board) {
        auto items = board.items();
        const qicad::Uuid bus = qicad::newUuid();
        for (auto& item : items) {
            if (auto* segment = qicad::getIf<qicad::board::SegmentItem>(&item)) {
                if (!segment->trace) {
                    segment->trace = qicad::board::TracePlace{qicad::newUuid()};
                }
                segment->trace->bus = bus;
            }
        }
        REQUIRE_OK(board.transaction("Bus", [&](auto& m) -> qicad::Result<void> {
            m.setItems(items);
            return {};
        }));
        return board;
    }

    /// How many traces are in each bus.
    Sizes busSizes(const qicad::Board& board) {
        const auto traces = qicad::board::traces(board.items());
        Sizes out;
        for (const auto& bus : qicad::board::buses(board.items(), traces)) {
            out.push_back(bus.size());
        }
        return out;
    }

    const std::string two = segment(1, "0 0", "10 0", "D0") + segment(2, "10 0", "10 9", "D0") + segment(3, "0 1", "9 1", "D1");

}  // namespace

TEST_CASE("traces: buses are read back from the metadata, those of one track too") {
    const std::string text = written(bussed(stitched(parsed(two))));
    CHECK(text.find("(start 0 1)") != std::string::npos);
    auto board = qicad::Board::parse(text);
    REQUIRE(board);
    CHECK(board->embeddedFiles().empty());
    CHECK(sizes(*board) == Sizes({2, 1}));
    CHECK(busSizes(*board) == Sizes({2}));
    CHECK_EQ(written(*board), text);
    CHECK(busSizes(stitched(parsed(two))).empty());
}

TEST_CASE("traces: a bus with only one trace left is none, and what a trace of one is joined to is of it") {
    auto board = bussed(stitched(parsed(two)));
    REQUIRE_OK(board.transaction("Add", [&](auto& m) -> qicad::Result<void> {
        m.addItem(parsed(segment(4, "9 1", "9 9", "D1")).items().front());
        return {};
    }));
    board = stitched(std::move(board));
    CHECK(sizes(board) == Sizes({2, 2}));
    CHECK(busSizes(board) == Sizes({2}));
    std::string text = written(board);
    for (const int gone : {3, 4}) {
        const auto at = text.find("(uuid \"" + uuid(gone) + "\")");
        REQUIRE(at != std::string::npos);
        text.replace(at + 7, 1, "c");
    }
    auto left = qicad::Board::parse(text);
    REQUIRE(left);
    CHECK(busSizes(*left).empty());
}

TEST_CASE("traces: what a bus's meanders are like is kept") {
    auto board = bussed(stitched(parsed(two)));
    const qicad::board::BusMeanders meanders{1.5, 3.25, qicad::board::BusMeanders::Sides::Left, qicad::board::BusMeanders::Style::SlantedRound, 1.25,
                                              qicad::board::BusMeanders::Mode::Interleaved};
    auto items = board.items();
    for (auto& item : items) {
        if (auto* segment = qicad::getIf<qicad::board::SegmentItem>(&item)) {
            segment->trace->meanders = meanders;
        }
    }
    REQUIRE_OK(board.transaction("Meanders", [&](auto& m) -> qicad::Result<void> {
        m.setItems(items);
        return {};
    }));
    const std::string text = written(board);
    auto again = qicad::Board::parse(text);
    REQUIRE(again);
    CHECK(again->embeddedFiles().empty());
    CHECK(busSizes(*again) == Sizes({2}));
    for (const auto& item : again->items()) {
        if (const auto* segment = qicad::getIf<qicad::board::SegmentItem>(&item)) {
            REQUIRE(segment->trace);
            CHECK(segment->trace->meanders == meanders);
        }
    }
    CHECK_EQ(written(*again), text);
}
