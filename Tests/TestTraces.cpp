/// @file
/// Traces: tracks that are one polyline, kept in the board's embedded metadata, or found by their ends.
#include <string>
#include <utility>
#include <vector>

#include "Detail/EmbeddedData.hpp"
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

    using qicad::GroupItem;
    using qicad::board::LengthMatching;

    qicad::Uuid uuidOf(int n) {
        return qicad::Uuid(uuid(n));
    }

    GroupItem group(int n, const std::vector<int>& members, std::optional<LengthMatching> matching = std::nullopt) {
        GroupItem made;
        made.uuid = uuidOf(n);
        for (const int member : members) {
            made.members.push_back(uuidOf(member));
        }
        made.matching = std::move(matching);
        return made;
    }

    /// `board` with `groups` on it too.
    qicad::Board grouped(qicad::Board board, const std::vector<GroupItem>& groups) {
        REQUIRE_OK(board.transaction("Group", [&](auto& m) -> qicad::Result<void> {
            for (const GroupItem& each : groups) {
                m.addItem(each);
            }
            return {};
        }));
        return board;
    }

    std::vector<qicad::board::TraceGroup> groupsOf(const qicad::Board& board) {
        return qicad::board::traceGroups(board.items(), qicad::board::traces(board.items()));
    }

    /// How many traces are in each group itself.
    Sizes groupSizes(const qicad::Board& board) {
        Sizes out;
        for (const auto& each : groupsOf(board)) {
            out.push_back(each.traces.size());
        }
        return out;
    }

    const std::string two = segment(1, "0 0", "10 0", "D0") + segment(2, "10 0", "10 9", "D0") + segment(3, "0 1", "9 1", "D1");
    const std::string four = two + segment(4, "0 2", "8 2", "D2") + segment(5, "0 3", "7 3", "D3");

    LengthMatching someMatching() {
        using qicad::board::BusMeanders;
        return {.within = 0.5,
                .meanders = {1.5, 3.25, BusMeanders::Sides::Left, BusMeanders::Style::SlantedRound, 1.25, BusMeanders::Mode::Interleaved},
                .leastSeparation = 0.8,
                .mostSeparation = 1.5};
    }

}  // namespace

TEST_CASE("traces: groups of traces are KiCad's, with how they are matched in the metadata") {
    const auto board = grouped(stitched(parsed(four)), {group(6, {1, 2, 7, 5}, someMatching()), group(7, {3, 4}, LengthMatching{.within = 0.0})});
    const auto found = groupsOf(board);
    REQUIRE(found.size() == 2);
    CHECK(found[0].traces == Sizes({0, 3}));
    CHECK(found[0].groups == Sizes({1}));
    CHECK(!found[0].parent);
    CHECK(found[1].traces == Sizes({1, 2}));
    CHECK(found[1].parent == std::optional<std::size_t>(0));

    const std::string text = written(board);
    CHECK(text.find("(group") != std::string::npos);
    auto again = qicad::Board::parse(text);
    REQUIRE(again);
    CHECK(again->embeddedFiles().empty());
    CHECK(groupsOf(*again) == found);
    CHECK(qicad::getIf<GroupItem>(&again->items()[found[0].item])->matching == someMatching());
    CHECK(qicad::getIf<GroupItem>(&again->items()[found[1].item])->matching == LengthMatching{.within = 0.0});
    CHECK_EQ(written(*again), text);
}

TEST_CASE("traces: a group is only of traces if all that it holds is, unless it says how they are matched") {
    const std::string text = "(gr_line (start 0 5) (end 9 5) (stroke (width 0.1) (type default)) (layer \"F.SilkS\") (uuid \"" + uuid(8) + "\"))";
    CHECK(groupSizes(grouped(parsed(four), {group(6, {1, 3})})) == Sizes({2}));
    CHECK(groupSizes(grouped(parsed(four + text), {group(6, {1, 3, 8})})).empty());
    CHECK(groupSizes(grouped(parsed(four + text), {group(6, {1, 3, 8}, LengthMatching{})})) == Sizes({2}));
    CHECK(groupSizes(grouped(parsed(four), {group(6, {1})})).empty());
    // One round in itself is no matter.
    CHECK(groupSizes(grouped(parsed(four), {group(6, {1, 3, 7}), group(7, {4, 5, 6})})).size() == 2);
}

TEST_CASE("traces: what a trace of a group is joined to is of that, and a group with only one left is none") {
    auto board = grouped(stitched(parsed(two)), {group(6, {1, 2, 3}, LengthMatching{})});
    REQUIRE_OK(board.transaction("Add", [&](auto& m) -> qicad::Result<void> {
        m.addItem(parsed(segment(4, "9 1", "9 9", "D1")).items().front());
        return {};
    }));
    board = stitched(std::move(board));
    CHECK(sizes(board) == Sizes({2, 2}));
    CHECK(groupSizes(board) == Sizes({2}));
    CHECK(qicad::getIf<GroupItem>(&board.items()[groupsOf(board)[0].item])->members.size() == 4);
    auto items = board.items();
    std::erase_if(items, [](const auto& item) {
        const auto* segment = qicad::getIf<qicad::board::SegmentItem>(&item);
        return segment && segment->net && segment->net->name == "D1";
    });
    CHECK(qicad::board::traceGroups(items, qicad::board::traces(items)).empty());
}

TEST_CASE("traces: buses of files from before those were groups become groups") {
    const std::string json = "{\"traces\": [[\"" + uuid(1) + "\", \"" + uuid(2) + "\"]], \"buses\": [[\"" + uuid(1) + "\", \"" + uuid(3) +
                             "\"]], \"bus_meanders\": {\"" + uuid(1) + "\": {\"furthest\": 1.5, \"mode\": \"centred\"}}}";
    const auto file = qicad::detail::embeddedFile("qicad_metadata.json", qicad::EmbeddedFileType::Other, json);
    std::string data;
    for (const auto& chunk : *file.data) {
        data += chunk + " ";
    }
    const auto read = parsed(two + "(embedded_files (file (name \"qicad_metadata.json\") (type other) (data |" + data + "|) (checksum \"" + *file.checksum + "\")))");
    CHECK(sizes(read) == Sizes({2, 1}));
    CHECK(groupSizes(read) == Sizes({2}));
    const auto* made = qicad::getIf<GroupItem>(&read.items()[groupsOf(read)[0].item]);
    REQUIRE(made->matching);
    CHECK(made->matching->meanders.furthest == 1.5);
    CHECK(made->matching->meanders.mode == qicad::board::BusMeanders::Mode::Centred);
    CHECK(made->members.size() == 3);
    CHECK(written(read).find("\"buses\"") == std::string::npos);
}

TEST_CASE("traces: how long a trace is to be is kept, for one of one track too") {
    const LengthMatching wanted{.length = 25, .within = 0.25};
    auto board = stitched(parsed(two));
    auto items = board.items();
    for (auto& item : items) {
        if (auto* segment = qicad::getIf<qicad::board::SegmentItem>(&item)) {
            if (!segment->trace) {
                segment->trace = qicad::board::TracePlace{qicad::newUuid()};
            }
            segment->trace->length = wanted;
        }
    }
    REQUIRE_OK(board.transaction("Length", [&](auto& m) -> qicad::Result<void> {
        m.setItems(items);
        return {};
    }));
    const std::string text = written(board);
    auto again = qicad::Board::parse(text);
    REQUIRE(again);
    CHECK(sizes(*again) == Sizes({2, 1}));
    for (const auto& item : again->items()) {
        if (const auto* segment = qicad::getIf<qicad::board::SegmentItem>(&item)) {
            REQUIRE(segment->trace);
            CHECK(segment->trace->length == wanted);
        }
    }
    CHECK_EQ(written(*again), text);
}
