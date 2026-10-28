// Changing boards through transactions: item identifiers, undo and redo,
// rollback, and the saved point documentModificationState compares with.
#include <algorithm>
#include <filesystem>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "KiCad/KiCad.hpp"
#include "TestFramework.hpp"

namespace {

    namespace fs = std::filesystem;

    kicad::Board fixtureBoard() {
        auto board = kicad::Board::read(fs::path(KICAD_RW_TEST_DATA_DIR) / "full.kicad_pcb");
        REQUIRE_OK(board);
        return std::move(*board);
    }

    kicad::board::Item segment(double x, std::optional<kicad::Uuid> uuid = std::nullopt) {
        kicad::board::SegmentItem s;
        s.uuid = std::move(uuid);
        s.start = {0, 0};
        s.end = {x, 0};
        s.width = 0.25;
        s.layer = "F.Cu";
        return s;
    }

    /// A board's file in a fresh directory, removed when the test ends.
    class TempBoardPath {
    public:
        TempBoardPath() : _path(fs::temp_directory_path() / "kicad_rw_board_editing_test.kicad_pcb") { fs::remove(_path); }

        ~TempBoardPath() {
            std::error_code ignored;
            fs::remove(_path, ignored);
        }

        TempBoardPath(const TempBoardPath&) = delete;
        TempBoardPath& operator=(const TempBoardPath&) = delete;

        [[nodiscard]] const fs::path& path() const { return _path; }

    private:
        fs::path _path;
    };

}  // namespace

TEST_CASE("board editing: items read are numbered uniquely") {
    const auto board = fixtureBoard();
    REQUIRE(!board.items().empty());
    CHECK_EQ(board.itemIds().size(), board.items().size());
    const std::set<kicad::ItemId> unique(board.itemIds().begin(), board.itemIds().end());
    CHECK_EQ(unique.size(), board.items().size());
    for (std::size_t i = 0; i < board.items().size(); ++i) {
        CHECK(board.indexOf(board.itemIds()[i]) == i);
        CHECK(board.find(board.itemIds()[i]) == &board.items()[i]);
    }
    CHECK(board.find(kicad::ItemId{}) == nullptr);
}

TEST_CASE("board editing: add, replace and remove, then undo and redo") {
    auto board = fixtureBoard();
    const kicad::Board original{board};
    const auto firstId = board.itemIds().front();

    kicad::ItemId added;
    REQUIRE_OK(board.transaction("Edit", [&](kicad::Mutable<kicad::Board>& m) -> kicad::Result<void> {
        added = m.addItem(segment(5));
        if (auto r = m.replaceItem(firstId, segment(7)); !r) {
            return r;
        }
        CHECK(m.document().items().front() == segment(7));
        return {};
    }));
    CHECK(*board.find(added) == segment(5));
    CHECK(*board.find(firstId) == segment(7));
    CHECK_EQ(board.items().size(), original.items().size() + 1);

    REQUIRE_OK(board.transaction("Edit", [&](auto& m) { return m.removeItem(firstId); }));
    CHECK(board.find(firstId) == nullptr);

    // Undo returns every item, with its identifier, to where it was.
    CHECK(board.undo());
    CHECK(*board.find(firstId) == segment(7));
    CHECK(board.undo());
    CHECK(board == original);
    CHECK(board.itemIds() == original.itemIds());
    CHECK(!board.undo());

    CHECK(board.redo());
    CHECK(board.redo());
    CHECK(!board.redo());
    CHECK(board.find(firstId) == nullptr);
    CHECK(*board.find(added) == segment(5));
}

TEST_CASE("board editing: field changes are recorded") {
    auto board = fixtureBoard();
    const auto nets = board.nets();
    const auto comments = board.leadingComments();
    REQUIRE_OK(board.transaction("Edit", [](auto& m) {
        m.setNets({});
        m.setPaper(std::nullopt);
        m.setLeadingComments({kicad::Comment{"# added"}});
    }));
    CHECK(board.nets().empty());
    CHECK(!board.paper());
    CHECK_EQ(board.leadingComments().size(), 1U);
    board.undo();
    CHECK(board.nets() == nets);
    CHECK(board.leadingComments() == comments);
}

TEST_CASE("board editing: a failed transaction changes nothing") {
    auto board = fixtureBoard();
    const kicad::Board original{board};

    // An error returned.
    const auto failed = board.transaction("Edit", [](auto& m) -> kicad::Result<void> {
        m.setNets({});
        return m.removeItem(kicad::ItemId{});  // no such item
    });
    REQUIRE(!failed);
    CHECK(failed.error().code == kicad::ErrorCode::InvalidArgument);
    CHECK(board == original);
    CHECK(!board.canUndo());

    // An exception thrown.
    bool thrown = false;
    try {
        (void)board.transaction("Edit", [](auto& m) {
            (void)m.addItem(segment(1));
            throw std::runtime_error("stop");
        });
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    CHECK(thrown);
    CHECK(board == original);
    CHECK(board.itemIds() == original.itemIds());
    CHECK(!board.canUndo());
    CHECK(!board.documentModificationState());
}

TEST_CASE("board editing: a transaction that changes nothing is no step") {
    auto board = fixtureBoard();
    REQUIRE_OK(board.transaction("Edit", [](auto&) {}));
    CHECK(!board.canUndo());
    CHECK(!board.documentModificationState());
}

TEST_CASE("board editing: the saved point") {
    TempBoardPath file;
    auto board = fixtureBoard();
    CHECK(!board.documentModificationState());

    REQUIRE_OK(board.transaction("Edit", [](auto& m) { m.setNets({}); }));
    CHECK(board.documentModificationState());
    board.undo();
    CHECK(!board.documentModificationState());  // back where it was read
    board.redo();
    CHECK(board.documentModificationState());

    REQUIRE_OK(board.write(file.path()));
    CHECK(!board.documentModificationState());
    board.undo();
    CHECK(board.documentModificationState());

    // Revert redoes to the saved point.
    board.revert();
    CHECK(!board.documentModificationState());
    CHECK(board.nets().empty());

    // A new transaction after undoing past the saved point discards it.
    board.undo();
    REQUIRE_OK(board.transaction("Edit", [](auto& m) { m.setPaper(std::nullopt); }));
    CHECK(board.documentModificationState());
    CHECK(!board.canRedo());
    board.undo();
    CHECK(board.documentModificationState());
    const kicad::Board before{board};
    board.revert();
    CHECK(board == before);
}

TEST_CASE("board editing: a new or parsed board has no saved point") {
    kicad::Board board;
    CHECK(board.documentModificationState());
    auto parsed = kicad::Board::parse("(kicad_pcb (version 20260206))");
    REQUIRE_OK(parsed);
    CHECK(parsed->documentModificationState());
}

TEST_CASE("board editing: copies carry their own history") {
    auto board = fixtureBoard();
    REQUIRE_OK(board.transaction("Edit", [](auto& m) { m.setNets({}); }));
    kicad::Board copy{board};
    CHECK(copy.documentModificationState());
    CHECK(copy.undo());
    CHECK(!copy.nets().empty());
    CHECK(board.nets().empty());
    CHECK(board.canUndo());
}

TEST_CASE("board editing: items are found by their own UUID") {
    auto board = fixtureBoard();
    const kicad::Uuid uuid("0b6b1f9a-0000-4c1e-8b7a-0000000000aa");
    kicad::ItemId added;
    REQUIRE_OK(board.transaction("Edit", [&](auto& m) { added = m.addItem(segment(5, uuid)); }));
    const auto found = board.find(uuid);
    REQUIRE_OK(found);
    CHECK(*found == board.find(added));
    CHECK(**found == segment(5, uuid));

    REQUIRE_OK(board.transaction("Edit", [&](auto& m) { return m.replaceItem(uuid, segment(9, uuid)); }));
    CHECK(*board.find(added) == segment(9, uuid));
    REQUIRE_OK(board.transaction("Edit", [&](auto& m) { return m.removeItem(uuid); }));
    CHECK(board.find(added) == nullptr);

    // Missing: an error, and the transaction changes nothing.
    const auto missing = board.find(uuid);
    REQUIRE(!missing);
    CHECK(missing.error().code == kicad::ErrorCode::InvalidArgument);
    const kicad::Board before{board};
    const auto removed = board.transaction("Edit", [&](auto& m) { return m.removeItem(uuid); });
    REQUIRE(!removed);
    CHECK(board == before);
}

TEST_CASE("board editing: a UUID two items share finds neither") {
    auto board = fixtureBoard();
    const kicad::Uuid uuid("0b6b1f9a-0000-4c1e-8b7a-0000000000bb");
    REQUIRE_OK(board.transaction("Edit", [&](auto& m) {
        m.addItem(segment(1, uuid));
        m.addItem(segment(2, uuid));
    }));
    const auto found = board.find(uuid);
    REQUIRE(!found);
    CHECK(found.error().code == kicad::ErrorCode::DuplicateEntry);
    const auto replaced = board.transaction("Edit", [&](auto& m) { return m.replaceItem(uuid, segment(3)); });
    REQUIRE(!replaced);
    CHECK(replaced.error().code == kicad::ErrorCode::DuplicateEntry);
}

TEST_CASE("board editing: items without a UUID are not found by one") {
    auto board = fixtureBoard();
    REQUIRE_OK(board.transaction("Edit", [](auto& m) { m.addItem(segment(1)); }));
    CHECK(!board.find(kicad::Uuid()));
    CHECK(!board.find(kicad::Uuid("not-present")));
}

TEST_CASE("board editing: transactions are named for undo and redo") {
    auto board = fixtureBoard();
    CHECK(!board.undoName());
    CHECK(!board.redoName());
    REQUIRE_OK(board.transaction("Clear nets", [](auto& m) { m.setNets({}); }));
    REQUIRE_OK(board.transaction("Add segment", [](auto& m) { m.addItem(segment(1)); }));
    CHECK(board.undoName() == "Add segment");
    REQUIRE(board.undo());
    CHECK(board.undoName() == "Clear nets");
    CHECK(board.redoName() == "Add segment");

    // A failed or empty transaction adds no step, so takes no name.
    (void)board.transaction("Fails", [](auto& m) { return m.removeItem(kicad::ItemId{}); });
    REQUIRE_OK(board.transaction("Nothing", [](auto&) {}));
    CHECK(board.undoName() == "Clear nets");
    CHECK(board.redoName() == "Add segment");
}

TEST_CASE("board editing: origin reads and sets the auxiliary axis origin") {
    kicad::Board board;
    CHECK(board.origin() == kicad::Point2d{});
    REQUIRE_OK(board.transaction("Origin", [](auto& m) -> kicad::Result<void> {
        m.setOrigin({10, 20});
        return {};
    }));
    CHECK((board.origin() == kicad::Point2d{10, 20}));
    REQUIRE(board.setup().has_value());
    CHECK((board.setup()->auxiliaryAxisOrigin == kicad::Point2d{10, 20}));
    REQUIRE(board.undo());
    CHECK(board.origin() == kicad::Point2d{});
    CHECK(!board.setup().has_value());
}

TEST_CASE("board editing: flipping a footprint mirrors it onto the other side") {
    kicad::Board board;
    REQUIRE_OK(board.transaction("Layers", [&](kicad::Mutable<kicad::Board>& m) -> kicad::Result<void> {
        std::vector<kicad::board::LayerDefinition> layers;
        for (const auto* name : {"F.Cu", "In1.Cu", "In2.Cu", "B.Cu", "F.SilkS", "B.SilkS"}) {
            kicad::board::LayerDefinition def;
            def.id = static_cast<std::int64_t>(layers.size());
            def.name = name;
            layers.push_back(def);
        }
        m.setLayers(std::move(layers));
        return {};
    }));

    kicad::board::Pad pad;
    pad.number = "1";
    pad.shape = kicad::board::PadShape::Trapezoid;
    pad.at = kicad::geometry::RigidTransform{{1, 2}, kicad::Angled::degrees(30)};
    pad.size = kicad::Vector2d{1, 2};
    pad.rectangleDelta = kicad::Point2d{0.2, 0.3};
    pad.chamfer = kicad::board::ChamferCorners{.topLeft = true, .bottomLeft = true};
    pad.layers = {"F.Cu", "F.Mask", "In1.Cu"};
    kicad::board::GraphicItem line;
    line.start = kicad::Point2d{1, 1};
    line.end = kicad::Point2d{3, -1};
    line.layer = "F.SilkS";
    kicad::board::FootprintText text;
    text.attributes.text.text = "REF";
    text.attributes.text.placement = {{2, 0}, kicad::Angled::degrees(90)};
    text.attributes.layer = "F.SilkS";

    kicad::board::FootprintInstanceItem footprint;
    footprint.layer = "F.Cu";
    footprint.transform = kicad::board::FootprintTransform{{10, 20}, kicad::Angled::degrees(45)};
    footprint.footprint.items = {pad, line, text};
    const auto uuid = kicad::newUuid();
    footprint.uuid = uuid;

    kicad::ItemId id;
    REQUIRE_OK(board.transaction("Add", [&](kicad::Mutable<kicad::Board>& m) -> kicad::Result<void> {
        id = m.addItem(footprint);
        return {};
    }));
    REQUIRE_OK(board.transaction("Flip", [&](kicad::Mutable<kicad::Board>& m) { return m.flip(id); }));

    const auto& flipped = std::get<kicad::board::FootprintInstanceItem>(*board.find(id));
    CHECK(flipped.layer == "B.Cu");
    CHECK(flipped.transform->translate == kicad::Point2d(10, 20));
    CHECK(flipped.transform->rotate.degrees() == -45);
    const auto& p = std::get<kicad::board::Pad>(flipped.footprint.items[0]);
    CHECK(p.at->position == kicad::Point2d(-1, 2));
    CHECK(p.at->angle->degrees() == -30);
    CHECK(*p.rectangleDelta == kicad::Point2d(-0.2, 0.3));
    CHECK(p.chamfer->topRight && p.chamfer->bottomRight && !p.chamfer->topLeft && !p.chamfer->bottomLeft);
    CHECK((p.layers == kicad::StringList{"B.Cu", "B.Mask", "In2.Cu"}));
    const auto& l = std::get<kicad::board::GraphicItem>(flipped.footprint.items[1]);
    CHECK(*l.start == kicad::Point2d(-1, 1));
    CHECK(*l.end == kicad::Point2d(-3, -1));
    CHECK(l.layer == "B.SilkS");
    const auto& t = std::get<kicad::board::FootprintText>(flipped.footprint.items[2]).attributes;
    CHECK(t.text.placement.position == kicad::Point2d(-2, 0));
    CHECK(t.text.placement.angle->degrees() == -90);
    CHECK(t.text.justification && t.text.justification->mirror);
    CHECK(t.layer == "B.SilkS");

    // Flipping back, found by UUID, restores the footprint.
    REQUIRE_OK(board.transaction("Flip back", [&](kicad::Mutable<kicad::Board>& m) { return m.flip(uuid); }));
    CHECK(*board.find(id) == kicad::board::Item{footprint});

    // Only footprints flip.
    kicad::ItemId trackId;
    REQUIRE_OK(board.transaction("Track", [&](kicad::Mutable<kicad::Board>& m) -> kicad::Result<void> {
        trackId = m.addItem(segment(1));
        return {};
    }));
    const auto refused = board.transaction("Flip track", [&](kicad::Mutable<kicad::Board>& m) { return m.flip(trackId); });
    CHECK(!refused);
}

TEST_CASE("board editing: flipping every footprint twice changes nothing") {
    auto board = fixtureBoard();
    const kicad::Board original{board};
    std::size_t footprints = 0;
    for (std::size_t i = 0; i < board.items().size(); ++i) {
        if (const auto* footprint = std::get_if<kicad::board::FootprintInstanceItem>(&board.items()[i]); footprint && !footprint->unresolvedFrame) {
            ++footprints;
            const auto id = board.itemIds()[i];
            REQUIRE_OK(board.transaction("Flip", [&](kicad::Mutable<kicad::Board>& m) { return m.flip(id); }));
            CHECK(!(*board.find(id) == original.items()[i]));
            REQUIRE_OK(board.transaction("Flip back", [&](kicad::Mutable<kicad::Board>& m) { return m.flip(id); }));
        }
    }
    CHECK(footprints > 0);
    CHECK(board.items() == original.items());
    REQUIRE_OK(board.serialize());
}

TEST_CASE("board editing: flipping board items mirrors them across a line") {
    kicad::Board board;
    kicad::board::SegmentItem track;
    track.start = {1, 0};
    track.end = {4, 2};
    track.layer = "F.Cu";
    kicad::board::ViaItem via;
    via.type = kicad::board::ViaType::Blind;
    via.at = {3, 3};
    via.layers = kicad::board::ViaLayers{"F.Cu", "In1.Cu"};
    kicad::board::TextItem text;
    text.text.text = "T";
    text.text.placement = {{6, 1}, kicad::Angled::degrees(20)};
    text.layer = "F.SilkS";
    kicad::board::FootprintInstanceItem footprint;
    footprint.layer = "F.Cu";
    footprint.transform = kicad::board::FootprintTransform{{8, 5}, kicad::Angled::degrees(10)};

    const auto fixture = kicad::Board::parse("(kicad_pcb (version 20260206) (barcode (x 1)))");
    REQUIRE_OK(fixture);
    const auto kept = std::ranges::find_if(fixture->items(), [](const kicad::board::Item& item) { return std::holds_alternative<kicad::Unrecognized>(item); });
    REQUIRE(kept != fixture->items().end());

    std::vector<kicad::ItemId> ids;
    REQUIRE_OK(board.transaction("Add", [&](kicad::Mutable<kicad::Board>& m) -> kicad::Result<void> {
        for (const kicad::board::Item& item : std::vector<kicad::board::Item>{track, via, text, footprint, *kept}) {
            ids.push_back(m.addItem(item));
        }
        return {};
    }));
    const std::vector<kicad::board::Item> original = board.items();

    REQUIRE_OK(board.transaction("Flip", [&](kicad::Mutable<kicad::Board>& m) { return m.flip(std::span(ids).first(4), 5.0); }));
    const auto& t = std::get<kicad::board::SegmentItem>(*board.find(ids[0]));
    CHECK(t.start == kicad::Point2d(9, 0));
    CHECK(t.end == kicad::Point2d(6, 2));
    CHECK(t.layer == "B.Cu");
    // With no inner layers defined, inner layer names are kept.
    const auto& v = std::get<kicad::board::ViaItem>(*board.find(ids[1]));
    CHECK(v.at == kicad::Point2d(7, 3));
    CHECK(v.layers->start == "In1.Cu");
    CHECK(v.layers->end == "B.Cu");
    const auto& x = std::get<kicad::board::TextItem>(*board.find(ids[2]));
    CHECK(x.text.placement.position == kicad::Point2d(4, 1));
    CHECK(x.text.placement.angle->degrees() == -20);
    CHECK(x.text.justification->mirror);
    CHECK(x.layer == "B.SilkS");
    const auto& f = std::get<kicad::board::FootprintInstanceItem>(*board.find(ids[3]));
    CHECK(f.transform->translate == kicad::Point2d(2, 5));
    CHECK(f.transform->rotate.degrees() == -10);
    CHECK(f.layer == "B.Cu");

    REQUIRE_OK(board.transaction("Flip back", [&](kicad::Mutable<kicad::Board>& m) { return m.flip(std::span(ids).first(4), 5.0); }));
    CHECK(board.items() == original);

    // An item kept as read cannot be flipped, and the transaction changes nothing.
    CHECK(!board.transaction("Flip all", [&](kicad::Mutable<kicad::Board>& m) { return m.flip(ids, 5.0); }));
    CHECK(board.items() == original);
}

TEST_CASE("board editing: flipping every board item twice changes nothing") {
    auto board = fixtureBoard();
    const kicad::Board original{board};
    for (std::size_t i = 0; i < board.items().size(); ++i) {
        const auto& item = board.items()[i];
        const auto* footprint = std::get_if<kicad::board::FootprintInstanceItem>(&item);
        if (std::holds_alternative<kicad::Unrecognized>(item) || (footprint && footprint->unresolvedFrame)) {
            continue;
        }
        const auto id = board.itemIds()[i];
        REQUIRE_OK(board.transaction("Flip", [&](kicad::Mutable<kicad::Board>& m) { return m.flip(id, 0.0); }));
        REQUIRE_OK(board.transaction("Flip back", [&](kicad::Mutable<kicad::Board>& m) { return m.flip(id, 0.0); }));
    }
    CHECK(board.items() == original.items());
}
