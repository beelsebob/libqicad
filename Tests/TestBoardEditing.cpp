// Changing boards through transactions: item identifiers, undo and redo,
// rollback, and the saved point documentModificationState compares with.
#include <algorithm>
#include <cmath>
#include <concepts>
#include <filesystem>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

#include "QiCad/Board.hpp"
#include "QiCad/Board/Footprint.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Board/Item.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Board/Layers.hpp"
#include "QiCad/Board/PadItem.hpp"
#include "QiCad/Board/TextItem.hpp"
#include "QiCad/Board/TrackItems.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Footprint.hpp"
#include "QiCad/Geometry/RigidTransform.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Item.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Unrecognized.hpp"
#include "TestFramework.hpp"

namespace {

    namespace fs = std::filesystem;

    qicad::Board fixtureBoard() {
        auto board = qicad::Board::read(fs::path(QICAD_TEST_DATA_DIR) / "full.kicad_pcb");
        REQUIRE_OK(board);
        return std::move(*board);
    }

    qicad::board::Item segment(double x, std::optional<qicad::Uuid> uuid = std::nullopt) {
        qicad::board::SegmentItem s(qicad::geo::RigidTransform{{0, 0}}, "F.Cu");
        s.uuid() = std::move(uuid);
        s.end = {x, 0};
        s.width = 0.25;
        return s;
    }

    /// A board's file in a fresh directory, removed when the test ends.
    class TempBoardPath {
    public:
        TempBoardPath() : _path(fs::temp_directory_path() / "qicad_board_editing_test.kicad_pcb") { fs::remove(_path); }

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
    const std::set<qicad::ItemId> unique(board.itemIds().begin(), board.itemIds().end());
    CHECK_EQ(unique.size(), board.items().size());
    for (std::size_t i = 0; i < board.items().size(); ++i) {
        CHECK(board.indexOf(board.itemIds()[i]) == i);
        CHECK(board.find(board.itemIds()[i]) == &board.items()[i]);
    }
    CHECK(board.find(qicad::ItemId{}) == nullptr);
}

TEST_CASE("board editing: add, replace and remove, then undo and redo") {
    auto board = fixtureBoard();
    const qicad::Board original{board};
    const auto firstId = board.itemIds().front();

    qicad::ItemId added;
    REQUIRE_OK(board.transaction("Edit", [&](qicad::Mutable<qicad::Board>& m) -> qicad::Result<void> {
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
    const auto properties = board.properties();
    const auto comments = board.leadingComments();
    REQUIRE_OK(board.transaction("Edit", [](auto& m) {
        m.setProperties({});
        m.setPageSetup(std::nullopt);
        m.setLeadingComments({qicad::Comment{"# added"}});
    }));
    CHECK(board.properties().empty());
    CHECK(!board.pageSetup());
    CHECK_EQ(board.leadingComments().size(), 1U);
    board.undo();
    CHECK(board.properties() == properties);
    CHECK(board.leadingComments() == comments);
}

TEST_CASE("board editing: a failed transaction changes nothing") {
    auto board = fixtureBoard();
    const qicad::Board original{board};

    // An error returned.
    const auto failed = board.transaction("Edit", [](auto& m) -> qicad::Result<void> {
        m.setProperties({});
        return m.removeItem(qicad::ItemId{});  // no such item
    });
    REQUIRE(!failed);
    CHECK(failed.error().code == qicad::ErrorCode::InvalidArgument);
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

    REQUIRE_OK(board.transaction("Edit", [](auto& m) { m.setProperties({}); }));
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
    CHECK(board.properties().empty());

    // A new transaction after undoing past the saved point discards it.
    board.undo();
    REQUIRE_OK(board.transaction("Edit", [](auto& m) { m.setPageSetup(std::nullopt); }));
    CHECK(board.documentModificationState());
    CHECK(!board.canRedo());
    board.undo();
    CHECK(board.documentModificationState());
    const qicad::Board before{board};
    board.revert();
    CHECK(board == before);
}

TEST_CASE("board editing: a new or parsed board has no saved point") {
    qicad::Board board;
    CHECK(board.documentModificationState());
    auto parsed = qicad::Board::parse("(kicad_pcb (version 20260206))");
    REQUIRE_OK(parsed);
    CHECK(parsed->documentModificationState());
}

TEST_CASE("board editing: copies carry their own history") {
    auto board = fixtureBoard();
    REQUIRE_OK(board.transaction("Edit", [](auto& m) { m.setProperties({}); }));
    qicad::Board copy{board};
    CHECK(copy.documentModificationState());
    CHECK(copy.undo());
    CHECK(!copy.properties().empty());
    CHECK(board.properties().empty());
    CHECK(board.canUndo());
}

TEST_CASE("board editing: items are found by their own UUID") {
    auto board = fixtureBoard();
    const qicad::Uuid uuid("0b6b1f9a-0000-4c1e-8b7a-0000000000aa");
    qicad::ItemId added;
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
    CHECK(missing.error().code == qicad::ErrorCode::InvalidArgument);
    const qicad::Board before{board};
    const auto removed = board.transaction("Edit", [&](auto& m) { return m.removeItem(uuid); });
    REQUIRE(!removed);
    CHECK(board == before);
}

TEST_CASE("board editing: a UUID two items share finds neither") {
    auto board = fixtureBoard();
    const qicad::Uuid uuid("0b6b1f9a-0000-4c1e-8b7a-0000000000bb");
    REQUIRE_OK(board.transaction("Edit", [&](auto& m) {
        m.addItem(segment(1, uuid));
        m.addItem(segment(2, uuid));
    }));
    const auto found = board.find(uuid);
    REQUIRE(!found);
    CHECK(found.error().code == qicad::ErrorCode::DuplicateEntry);
    const auto replaced = board.transaction("Edit", [&](auto& m) { return m.replaceItem(uuid, segment(3)); });
    REQUIRE(!replaced);
    CHECK(replaced.error().code == qicad::ErrorCode::DuplicateEntry);
}

TEST_CASE("board editing: items without a UUID are not found by one") {
    auto board = fixtureBoard();
    REQUIRE_OK(board.transaction("Edit", [](auto& m) { m.addItem(segment(1)); }));
    CHECK(!board.find(qicad::Uuid()));
    CHECK(!board.find(qicad::Uuid("not-present")));
}

TEST_CASE("board editing: transactions are named for undo and redo") {
    auto board = fixtureBoard();
    CHECK(!board.undoName());
    CHECK(!board.redoName());
    REQUIRE_OK(board.transaction("Clear properties", [](auto& m) { m.setProperties({}); }));
    REQUIRE_OK(board.transaction("Add segment", [](auto& m) { m.addItem(segment(1)); }));
    CHECK(board.undoName() == "Add segment");
    REQUIRE(board.undo());
    CHECK(board.undoName() == "Clear properties");
    CHECK(board.redoName() == "Add segment");

    // A failed or empty transaction adds no step, so takes no name.
    (void)board.transaction("Fails", [](auto& m) { return m.removeItem(qicad::ItemId{}); });
    REQUIRE_OK(board.transaction("Nothing", [](auto&) {}));
    CHECK(board.undoName() == "Clear properties");
    CHECK(board.redoName() == "Add segment");
}

TEST_CASE("board editing: flipItems mirrors items to the other side and replaces them by UUID") {
    using qicad::Angled;
    using qicad::Point2d;
    auto board = fixtureBoard();
    REQUIRE_OK(board.transaction("Layers", [&](auto& m) {
        auto layers = m.document().layers();
        layers.push_back({1, "In1.Cu", qicad::board::LayerType::Signal, false, std::nullopt});
        layers.push_back({2, "In2.Cu", qicad::board::LayerType::Signal, false, std::nullopt});
        m.setLayers(std::move(layers));
    }));

    qicad::board::SegmentItem track = qicad::get<qicad::board::SegmentItem>(segment(4));
    track.setPosition(qicad::geo::RigidTransform{{2, 1}});
    track.end = {4, 2};  // relative to the start
    track.maskLayer = "F.Mask";
    qicad::board::ViaItem via(qicad::geo::RigidTransform{{2, 1}});
    via.size = 0.6;
    via.layers = qicad::board::ViaLayers{"F.Cu", "In1.Cu"};
    via.padstack = qicad::board::ViaPadstack{qicad::board::PadstackMode::Custom, {{"In1.Cu", 0.4}, {"B.Cu", 0.8}}};
    via.frontPostMachining = qicad::board::PostMachining{qicad::board::PostMachiningKind::Counterbore, 1.0, 0.2, std::nullopt, {}};
    qicad::board::TextItem text(qicad::geo::RigidTransform{Point2d{6, 3}, Angled::degrees(30)}, "F.SilkS");
    text.text.text = "X";
    std::vector<qicad::ItemId> ids;
    REQUIRE_OK(board.transaction("Add", [&](auto& m) { ids = {m.addItem(track), m.addItem(via), m.addItem(text)}; }));

    // The board's copies carry their identifiers, which find the items again
    // without UUIDs.
    std::vector<qicad::board::Item> items;
    for (const auto id : ids) {
        items.push_back(*board.find(id));
    }
    CHECK(qicad::get<qicad::board::SegmentItem>(items[0]).id == ids[0]);
    REQUIRE_OK(board.transaction("Flip", [&](auto& m) { m.flipItems(items, qicad::Axis::vertical({10, 0})); }));
    const auto& flippedTrack = qicad::get<qicad::board::SegmentItem>(items[0]);
    CHECK((flippedTrack.position().position == Point2d{18, 1}));
    CHECK((flippedTrack.position().position + flippedTrack.end == Point2d{14, 3}));
    CHECK(flippedTrack.layer() == "B.Cu");
    // Its copper still shows through its own side's mask.
    CHECK(flippedTrack.maskLayer == std::optional<std::string>("B.Mask"));
    const auto& flippedVia = qicad::get<qicad::board::ViaItem>(items[1]);
    CHECK((flippedVia.layers == qicad::board::ViaLayers{"In2.Cu", "B.Cu"}));
    CHECK(flippedVia.diameter("F.Cu") == 0.8);
    CHECK(flippedVia.diameter("In2.Cu") == 0.4);
    CHECK(flippedVia.diameter("B.Cu") == 0.6);
    CHECK(!flippedVia.frontPostMachining.has_value());
    REQUIRE(flippedVia.backPostMachining.has_value());
    CHECK(flippedVia.backPostMachining->size == 1.0);
    const auto& flippedText = qicad::get<qicad::board::TextItem>(items[2]);
    CHECK(flippedText.layer() == "B.SilkS");
    CHECK(flippedText.text.justification->mirror);
    CHECK(std::abs(flippedText.position().angle.degrees() - 330) < 1e-9);
    for (std::size_t i = 0; i < items.size(); ++i) {
        CHECK(*board.find(ids[i]) == items[i]);
    }

    // Without an axis, the items flip about the middle of their box, which
    // stays where it is.
    std::vector<qicad::board::Item> tracks{*board.find(ids[0])};
    REQUIRE_OK(board.transaction("Flip", [&](auto& m) { m.flipItems(tracks); }));
    const auto& about = qicad::get<qicad::board::SegmentItem>(tracks[0]);
    CHECK(std::abs(about.position().position.x() - 14) < 1e-9);
    CHECK(std::abs(about.position().position.x() + about.end.x() - 18) < 1e-9);
    CHECK((qicad::get<qicad::board::SegmentItem>(*board.find(ids[0])).position() == about.position()));
    CHECK(board.undo());
    CHECK(board.undo());
    CHECK(*board.find(ids[0]) == qicad::board::Item{track});
    CHECK(qicad::get<qicad::board::SegmentItem>(*board.find(ids[0])).id == ids[0]);
}

TEST_CASE("board editing: flipItems keeps a zone's fill orientations and hatch positions") {
    using qicad::Angled;
    using qicad::Point2d;
    auto board = fixtureBoard();
    qicad::board::ZoneItem zone;
    zone.layers = {"F.Cu"};
    zone.fill = qicad::board::ZoneFill{.mode = qicad::board::ZoneFillMode::Hatch, .hatchOrientation = Angled::degrees(30)};
    zone.fill->thieving = qicad::board::ZoneThieving{.orientation = Angled::degrees(45)};
    zone.layerProperties.push_back({"F.Cu", Point2d{2, 1}, {}});
    qicad::ItemId id;
    REQUIRE_OK(board.transaction("Add", [&](auto& m) { id = m.addItem(zone); }));
    std::vector<qicad::board::Item> items{*board.find(id)};
    REQUIRE_OK(board.transaction("Flip", [&](auto& m) { m.flipItems(items, qicad::Axis::vertical({10, 0})); }));
    const auto& flipped = qicad::get<qicad::board::ZoneItem>(items[0]);
    CHECK((flipped.layers == qicad::StringList{"B.Cu"}));
    // The stored orientations are unchanged.
    CHECK_EQ(*flipped.fill->hatchOrientation, Angled::degrees(30));
    CHECK_EQ(flipped.fill->thieving->orientation, Angled::degrees(45));
    CHECK(flipped.layerProperties.at(0).layer == "B.Cu");
    CHECK((flipped.layerProperties.at(0).hatchPosition == Point2d{2, 1}));  // board coordinates
}

TEST_CASE("board editing: flipItems turns a footprint over, mirroring its children in its own frame") {
    using qicad::Angled;
    using qicad::Point2d;
    auto board = fixtureBoard();
    qicad::board::FootprintInstanceItem footprint(qicad::geo::SimilarityTransform{Point2d{5, 5}, Angled::degrees(90)}, "F.Cu");
    footprint.uuid() = qicad::newUuid();
    qicad::board::PadItem pad(qicad::geo::RigidTransform{Point2d{1, 2}});
    pad.layers = {"F.Cu", "F.Mask"};
    pad.chamfer = qicad::board::ChamferCorners{true, false, false, false};
    footprint.footprint.items.push_back(pad);

    qicad::ItemId id;
    REQUIRE_OK(board.transaction("Add", [&](auto& m) { id = m.addItem(footprint); }));
    std::vector<qicad::board::Item> items{*board.find(id)};
    REQUIRE_OK(board.transaction("Flip", [&](auto& m) { m.flipItems(items, qicad::Axis::Y); }));
    const auto& flipped = qicad::get<qicad::board::FootprintInstanceItem>(items[0]);
    CHECK(flipped.layer() == "B.Cu");
    CHECK((flipped.transform().position == Point2d{-5, 5}));
    // Its angle is as seen from the front: across a vertical line, 180° less it.
    CHECK(std::abs(flipped.transform().angle.degrees() - 90) < 1e-9);
    const auto& flippedPad = qicad::get<qicad::board::PadItem>(flipped.footprint.items[0]);
    CHECK((flippedPad.position().position == Point2d{1, -2}));
    CHECK(std::abs(flippedPad.position().angle.degrees()) < 1e-9);
    CHECK((flippedPad.layers == qicad::StringList{"B.Cu", "B.Mask"}));
    CHECK(flippedPad.chamfer->bottomLeft);
    CHECK(*board.find(id) == items[0]);

    // The pad lands where reflecting its old board position puts it.
    const auto before = qicad::transformPoint(qicad::translationMatrix(Point2d{5, 5}) * qicad::rotationMatrix(Angled::degrees(90)), Point2d{1, 2});
    const auto after = qicad::transformPoint(qicad::translationMatrix(flipped.transform().position) * qicad::rotationMatrix(flipped.transform().angle),
                                             flippedPad.position().position);
    CHECK(std::abs(after.x() + before.x()) < 1e-9);
    CHECK(std::abs(after.y() - before.y()) < 1e-9);
}

TEST_CASE("board editing: items carry their identifiers") {
    auto board = fixtureBoard();
    const auto idOf = [](const qicad::board::Item& item) {
        return qicad::visit(
            [](const auto& i) {
                if constexpr (std::derived_from<std::remove_cvref_t<decltype(i)>, qicad::Item>) {
                    return i.id;
                } else {
                    return qicad::ItemId{};
                }
            },
            item);
    };
    const auto check = [&] {
        for (std::size_t i = 0; i < board.items().size(); ++i) {
            const auto id = idOf(board.items()[i]);
            CHECK((id == qicad::ItemId{} || id == board.itemIds()[i]));
        }
    };
    CHECK(std::ranges::any_of(board.items(), [&](const auto& item) { return idOf(item) != qicad::ItemId{}; }));
    check();

    // A value given with another identifier takes the one it is stored under.
    auto moved = qicad::get<qicad::board::SegmentItem>(segment(3));
    moved.id = qicad::ItemId{999};
    qicad::ItemId added;
    REQUIRE_OK(board.transaction("Edit", [&](auto& m) -> qicad::Result<void> {
        added = m.addItem(moved);
        return m.replaceItem(board.itemIds().front(), moved);
    }));
    CHECK(idOf(*board.find(added)) == added);
    check();
    REQUIRE_OK(board.transaction("Edit", [&](auto& m) { m.setItems({segment(1), segment(2)}); }));
    check();
    CHECK(board.undo());
    check();
    const qicad::Board copy{board};
    CHECK(copy.items() == board.items());
}

TEST_CASE("board editing: origin reads and sets the auxiliary axis origin") {
    qicad::Board board;
    CHECK(board.origin() == qicad::Point2d{});
    REQUIRE_OK(board.transaction("Origin", [](auto& m) -> qicad::Result<void> {
        m.setOrigin({10, 20});
        return {};
    }));
    CHECK((board.origin() == qicad::Point2d{10, 20}));
    REQUIRE(board.setup().has_value());
    CHECK((board.setup()->auxiliaryAxisOrigin == qicad::Point2d{10, 20}));
    REQUIRE(board.undo());
    CHECK(board.origin() == qicad::Point2d{});
    CHECK(!board.setup().has_value());
}

TEST_CASE("board editing: placeFootprint adds a copy of the definition at the placement") {
    using qicad::Angled;
    using qicad::Point2d;
    auto board = fixtureBoard();
    qicad::Footprint definition{"Lib:Part"};
    qicad::board::PadItem pad(qicad::geo::RigidTransform{Point2d{1, 2}});
    REQUIRE_OK(definition.transaction("Pad", [&](auto& m) { m.addItem(pad); }));

    const auto before = board.items().size();
    std::optional<qicad::board::FootprintInstanceItem> placed;
    REQUIRE_OK(board.transaction(
        "Place", [&](auto& m) { placed = m.placeFootprint(definition, qicad::geo::RigidTransform{Point2d{10, 20}, Angled::degrees(90)}); }));
    CHECK_EQ(board.items().size(), before + 1);
    CHECK(placed->footprint.libraryId == "Lib:Part");
    CHECK(placed->layer() == "F.Cu");
    CHECK(placed->uuid().has_value());
    CHECK((placed->transform().position == Point2d{10, 20}));
    CHECK(std::abs(placed->transform().angle.degrees() - 90) < 1e-9);
    CHECK_EQ(placed->footprint.items.size(), 1U);
    CHECK(qicad::get<qicad::board::FootprintInstanceItem>(board.items().back()) == *placed);
}
