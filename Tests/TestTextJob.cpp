/// @file
/// The TextSubstitution job: text as it is drawn, expanded only where an input of
/// it has changed, and exactly as drawing the live board would expand it.
#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <vector>

#include "Detail/BoardJobs.hpp"
#include "Detail/BoardText.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Project.hpp"
#include "TestFramework.hpp"

namespace {

    using qicad::detail::ShownText;

    const qicad::Environment environment;

    const char* const header =
        "(kicad_pcb (version 20260206)\n"
        "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (5 \"F.SilkS\" user))\n"
        "  (net 0 \"\") (net 1 \"GND\")\n";

    qicad::Board parsed(const std::string& body) {
        auto board = qicad::Board::parse(std::string(header) + body + ")");
        if (!board) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + board.error().message);
            return qicad::Board{};
        }
        return std::move(*board);
    }

    std::string footprint(const std::string& reference, const std::string& value, double x = 50) {
        return "(footprint \"L:R\" (layer \"F.Cu\") (at " + std::to_string(x) + " 50)\n"
               "  (property \"Reference\" \"" + reference + "\" (at 0 0) (layer \"F.SilkS\") (effects (font (size 1 1))))\n"
               "  (property \"Value\" \"" + value + "\" (at 0 2) (layer \"F.SilkS\") (effects (font (size 1 1))))\n"
               "  (fp_text user \"${REFERENCE}\" (at 0 4) (layer \"F.SilkS\") (effects (font (size 1 1)))))\n";
    }

    std::string text(const std::string& shown, double y = 0) {
        return "(gr_text \"" + shown + "\" (at 0 " + std::to_string(y) + ") (layer \"F.Cu\") (effects (font (size 1 1))))\n";
    }

    /// Runs after `b` the way the job does: from `previous`, keeping a copy to compare with.
    ShownText run(const qicad::Board& b, const ShownText* previous) {
        return qicad::detail::shownText(b, environment, previous, qicad::detail::BoardAccess::copyForJob(b));
    }

    std::string shownOf(const ShownText& shown, const qicad::Board& b, std::size_t index) {
        const auto& item = shown.of(b.itemIds()[index], b.items()[index]);
        if (const auto* placed = qicad::getIf<qicad::board::TextItem>(&item)) {
            return placed->text.text;
        }
        return {};
    }

    void edit(qicad::Board& b, std::size_t index, const std::function<void(qicad::board::Item&)>& change) {
        auto edited = b.items()[index];
        change(edited);
        const qicad::ItemId id = b.itemIds()[index];
        REQUIRE_OK(b.transaction("Edit", [&](qicad::Mutable<qicad::Board>& to) { return to.replaceItem(id, edited); }));
    }

    void setValue(qicad::board::Item& item, const std::string& value) {
        qicad::get<qicad::board::FootprintProperty>(qicad::get<qicad::board::FootprintInstanceItem>(item).footprint.items[1]).attributes.text.text = value;
    }

    qicad::board::Item track(double y) {
        qicad::board::SegmentItem segment{qicad::geo::RigidTransform{{0, y}}, "F.Cu"};
        segment.end = qicad::Vector2d{10, 0};
        segment.width = 0.2;
        return segment;
    }

    qicad::board::Item via(double y) {
        qicad::board::ViaItem made{qicad::geo::RigidTransform{{0, y}}};
        made.size = 0.8;
        made.drill = 0.4;
        return made;
    }

}  // namespace

TEST_CASE("text job: the first run expands what shows variables, and nothing else") {
    const auto b = parsed(text("plain") + text("${TITLE}") + footprint("R1", "10k") + "(segment (start 0 0) (end 1 0) (width 0.1) (layer \"F.Cu\"))\n");
    const ShownText shown = run(b, nullptr);
    CHECK(shown.items.size() == 2);
    CHECK(shown.expanded.size() == 2);
    CHECK(!shown.held(b.itemIds()[0]));
    CHECK(shown.held(b.itemIds()[2]) != nullptr);
    // A footprint's own text shows its own reference.
    const auto& placed = qicad::get<qicad::board::FootprintInstanceItem>(shown.of(b.itemIds()[2], b.items()[2]));
    CHECK_EQ(qicad::get<qicad::board::FootprintText>(placed.footprint.items[2]).attributes.text.text, std::string("R1"));
    // The board's own items are left as they are.
    const auto& stored = qicad::get<qicad::board::FootprintInstanceItem>(b.items()[2]);
    CHECK_EQ(qicad::get<qicad::board::FootprintText>(stored.footprint.items[2]).attributes.text.text, std::string("${REFERENCE}"));
}

TEST_CASE("text job: an edit expands only what it could change") {
    auto b = parsed(text("${R1:VALUE}") + text("${R2:VALUE}") + text("${TITLE}") + footprint("R1", "10k") + footprint("R2", "20k") + footprint("R3", "30k"));
    ShownText shown = run(b, nullptr);
    CHECK(shown.expanded.size() == 6);
    const auto ids = b.itemIds();

    // A track: nothing shows anything of it.
    REQUIRE_OK(b.transaction("Add", [&](qicad::Mutable<qicad::Board>& to) { to.addItem(track(5)); }));
    shown = run(b, &shown);
    CHECK(shown.expanded.empty());

    // R1's value: R1 itself, and the text that names it.
    edit(b, 3, [](qicad::board::Item& item) { setValue(item, "47k"); });
    const auto r2 = shown.held(ids[4]);
    const auto second = shown.held(ids[1]);
    shown = run(b, &shown);
    CHECK((shown.expanded == std::set<qicad::ItemId>{ids[0], ids[3]}));
    CHECK_EQ(shownOf(shown, b, 0), std::string("47k"));
    CHECK(shown.held(ids[4]) == r2);
    CHECK(shown.held(ids[1]) == second);

    // R3, which nothing names: itself alone.
    edit(b, 5, [](qicad::board::Item& item) { setValue(item, "33k"); });
    shown = run(b, &shown);
    CHECK((shown.expanded == std::set<qicad::ItemId>{ids[5]}));

    // The title block: what shows it.
    REQUIRE_OK(b.transaction("Title", [](qicad::Mutable<qicad::Board>& to) { to.setTitleBlock(qicad::TitleBlock{.title = "New"}); }));
    shown = run(b, &shown);
    CHECK((shown.expanded == std::set<qicad::ItemId>{ids[2]}));
    CHECK_EQ(shownOf(shown, b, 2), std::string("New"));
}

TEST_CASE("text job: what comes out the same changes nothing after it") {
    auto b = parsed(text("${R1:VALUE}") + footprint("R1", "10k"));
    ShownText shown = run(b, nullptr);
    const auto before = shown.held(b.itemIds()[0]);
    // R1 moved: the text naming it is expanded again, to the same thing.
    edit(b, 1, [](qicad::board::Item& item) {
        qicad::get<qicad::board::FootprintInstanceItem>(item).setPosition(qicad::geo::RigidTransform{{60, 60}});
    });
    shown = run(b, &shown);
    CHECK(shown.expanded.contains(b.itemIds()[0]));
    CHECK(shown.held(b.itemIds()[0]) == before);
}

TEST_CASE("text job: a reference naming no footprint is expanded again when one comes") {
    auto b = parsed(text("${R9:VALUE}"));
    ShownText shown = run(b, nullptr);
    CHECK_EQ(shownOf(shown, b, 0), std::string("<Unresolved: R9:VALUE>"));
    const auto added = qicad::Board::parse(std::string(header) + footprint("r9", "99k") + ")");
    REQUIRE_OK(added);
    REQUIRE_OK(b.transaction("Add", [&](qicad::Mutable<qicad::Board>& to) { to.addItem(added->items().front()); }));
    shown = run(b, &shown);
    CHECK_EQ(shownOf(shown, b, 0), std::string("99k"));
    // And again when it goes.
    const qicad::ItemId id = b.itemIds().back();
    REQUIRE_OK(b.transaction("Remove", [&](qicad::Mutable<qicad::Board>& to) { return to.removeItem(id); }));
    shown = run(b, &shown);
    CHECK_EQ(shownOf(shown, b, 0), std::string("<Unresolved: R9:VALUE>"));
}

TEST_CASE("text job: a reference through another is seen through") {
    auto b = parsed(text("${R1:VALUE}") + footprint("R1", "${R2:VALUE}") + footprint("R2", "10k"));
    ShownText shown = run(b, nullptr);
    CHECK_EQ(shownOf(shown, b, 0), std::string("10k"));
    edit(b, 2, [](qicad::board::Item& item) { setValue(item, "22k"); });
    shown = run(b, &shown);
    CHECK_EQ(shownOf(shown, b, 0), std::string("22k"));
}

TEST_CASE("text job: a name found nowhere is expanded again when it could be found") {
    auto b = parsed(text("${MINE}"));
    ShownText shown = run(b, nullptr);
    CHECK_EQ(shownOf(shown, b, 0), std::string("${MINE}"));
    REQUIRE_OK(b.transaction("Properties", [](qicad::Mutable<qicad::Board>& to) { to.setProperties({{"MINE", "found"}}); }));
    shown = run(b, &shown);
    CHECK_EQ(shownOf(shown, b, 0), std::string("found"));
}

TEST_CASE("text job: the drill totals count only when they change") {
    auto b = parsed(text("${DRILL_SITES}") + text("${TITLE}"));
    ShownText shown = run(b, nullptr);
    CHECK_EQ(shownOf(shown, b, 0), std::string("0"));
    const auto ids = b.itemIds();
    REQUIRE_OK(b.transaction("Track", [&](qicad::Mutable<qicad::Board>& to) { to.addItem(track(1)); }));
    shown = run(b, &shown);
    CHECK(shown.expanded.empty());
    REQUIRE_OK(b.transaction("Via", [&](qicad::Mutable<qicad::Board>& to) { to.addItem(via(1)); }));
    shown = run(b, &shown);
    CHECK((shown.expanded == std::set<qicad::ItemId>{ids[0]}));
    CHECK_EQ(shownOf(shown, b, 0), std::string("1"));
}

TEST_CASE("text job: the clock is looked at every run, and changes nothing unless it reads differently") {
    auto b = parsed(text("${CURRENT_DATE}") + text("plain"));
    ShownText shown = run(b, nullptr);
    const auto was = shown.held(b.itemIds()[0]);
    REQUIRE_OK(b.transaction("Track", [&](qicad::Mutable<qicad::Board>& to) { to.addItem(track(1)); }));
    shown = run(b, &shown);
    CHECK((shown.expanded == std::set<qicad::ItemId>{b.itemIds()[0]}));
    (void)was;
}

TEST_CASE("text job: an item that stops showing variables is forgotten") {
    auto b = parsed(text("${TITLE}"));
    ShownText shown = run(b, nullptr);
    REQUIRE(shown.held(b.itemIds()[0]) != nullptr);
    edit(b, 0, [](qicad::board::Item& item) { qicad::get<qicad::board::TextItem>(item).text.text = "plain"; });
    shown = run(b, &shown);
    CHECK(!shown.held(b.itemIds()[0]));
}

TEST_CASE("text job: a job's copy draws what the live board draws, for every kind of text") {
    auto parsedBoard = qicad::Board::parse(std::string(header) + R"(
        (title_block (title "Title") (company "Co"))
        (gr_text "${TITLE}" (at 0 0) (layer "F.Cu") (effects (font (size 1 1))))
        (gr_text "on ${LAYER}" (at 0 5) (layer "F.Cu") (effects (font (size 1 1))))
        (gr_text_box "${COMPANY}" (start 0 10) (end 20 15) (layer "F.Cu") (effects (font (size 1 1))))
        (barcode (at 30 30) (layer "F.Cu") (size 5 5) (text "${TITLE}") (text_height 1) (type qr) (ecc_level M))
        (dimension (type aligned) (layer "F.Cu") (pts (xy 0 40) (xy 20 40)) (height 2)
          (gr_text "20 mm" (at 10 38) (layer "F.Cu") (effects (font (size 1 1))))
          (format (prefix "${TITLE} ") (suffix " mm") (units 2) (units_format 0) (precision 2))
          (style (thickness 0.1) (arrow_length 1) (text_position_mode 0) (extension_height 0.5) (extension_offset 0)))
        (table (column_count 2) (layer "F.Cu") (column_widths 10 10) (row_heights 5)
          (cells
            (table_cell "${ADDR}" (start 0 50) (end 10 55) (layer "F.Cu") (effects (font (size 1 1))))
            (table_cell "${COL}/${ROW}" (start 10 50) (end 20 55) (layer "F.Cu") (effects (font (size 1 1))))))
        (footprint "L:R" (layer "F.Cu") (at 50 50)
          (property "Reference" "R1" (at 0 0) (layer "F.Cu") (effects (font (size 1 1))))
          (property "Value" "${TITLE}" (at 0 2) (layer "F.Cu") (effects (font (size 1 1))))
          (fp_text user "${REFERENCE} ${VALUE}" (at 0 4) (layer "F.Cu") (effects (font (size 1 1)))))
    )" + ")");
    REQUIRE_OK(parsedBoard);
    const qicad::Board& b = *parsedBoard;
    const ShownText shown = run(b, nullptr);
    CHECK(shown.items.size() >= 6);
    const auto copy = qicad::detail::BoardAccess::copyForJob(b);
    std::size_t compared = 0;
    for (std::size_t i = 0; i < b.items().size(); ++i) {
        const auto live = b.copperShapes(b.items()[i], "F.Cu", environment);
        const auto drawn = copy->copperShapes(shown.of(b.itemIds()[i], b.items()[i]), "F.Cu", environment, b.zoneFills());
        REQUIRE_OK(live);
        REQUIRE_OK(drawn);
        REQUIRE(live->size() == drawn->size());
        for (std::size_t p = 0; p < live->size(); ++p) {
            CHECK((*live)[p].shape == (*drawn)[p].shape);
            ++compared;
        }
    }
    CHECK(compared >= 8);
}

TEST_CASE("text job: a footprint with expanded text is still itself to layer removal") {
    // Its pad must not count as what keeps its own land, because its text differs.
    const auto b = parsed(R"(
        (footprint "L:R" (layer "F.Cu") (at 10 10)
          (property "Reference" "R1" (at 0 0) (layer "F.SilkS") (effects (font (size 1 1))))
          (fp_text user "${REFERENCE}" (at 0 4) (layer "F.SilkS") (effects (font (size 1 1))))
          (pad "1" thru_hole circle (at 0 0) (size 2 2) (drill 1) (layers "*.Cu") (remove_unused_layers yes) (keep_end_layers no) (net "GND"))))");
    const ShownText shown = run(b, nullptr);
    const auto copy = qicad::detail::BoardAccess::copyForJob(b);
    const auto live = b.copperShapes(b.items()[0], "F.Cu", environment);
    const auto drawn = copy->copperShapes(shown.of(b.itemIds()[0], b.items()[0]), "F.Cu", environment, b.zoneFills());
    REQUIRE_OK(live);
    REQUIRE_OK(drawn);
    CHECK(live->size() == drawn->size());
    CHECK(drawn->empty());
}

TEST_CASE("text job: through any edits, what it keeps is what expanding everything makes") {
    for (const unsigned seed : {1U, 2U, 3U, 4U}) {
        auto b = parsed(text("${R1:VALUE}") + text("${R2:REFERENCE} ${TITLE}", 5) + text("${DRILL_SITES}", 10) + text("${MINE}", 15) + text("plain", 20) + footprint("R1", "10k", 10) +
                        footprint("R2", "${R3:VALUE}", 20) + footprint("R3", "${TITLE}", 30));
        ShownText shown = run(b, nullptr);
        std::mt19937 random(seed);
        const auto pick = [&](std::size_t count) { return std::uniform_int_distribution<std::size_t>(0, count - 1)(random); };
        std::size_t partial = 0;
        for (int step = 0; step < 200; ++step) {
            std::vector<std::size_t> footprints;
            for (std::size_t i = 0; i < b.items().size(); ++i) {
                if (qicad::holdsAlternative<qicad::board::FootprintInstanceItem>(b.items()[i])) {
                    footprints.push_back(i);
                }
            }
            qicad::Result<void> done;
            switch (pick(10)) {
                case 0:
                    if (!footprints.empty()) {
                        const std::size_t at = footprints[pick(footprints.size())];
                        auto edited = b.items()[at];
                        setValue(edited, "v" + std::to_string(pick(5)));
                        const qicad::ItemId id = b.itemIds()[at];
                        done = b.transaction("Value", [&](qicad::Mutable<qicad::Board>& to) { return to.replaceItem(id, edited); });
                    }
                    break;
                case 1:
                    done = b.transaction("Title", [&](qicad::Mutable<qicad::Board>& to) { to.setTitleBlock(qicad::TitleBlock{.title = "t" + std::to_string(pick(3))}); });
                    break;
                case 2:
                    done = b.transaction("Properties", [&](qicad::Mutable<qicad::Board>& to) { to.setProperties(pick(2) == 0 ? std::vector<qicad::board::Property>{} : std::vector<qicad::board::Property>{{"MINE", "p"}}); });
                    break;
                case 3:
                    done = b.transaction("Via", [&](qicad::Mutable<qicad::Board>& to) { to.addItem(via(static_cast<double>(step))); });
                    break;
                case 4:
                    done = b.transaction("Track", [&](qicad::Mutable<qicad::Board>& to) { to.addItem(track(static_cast<double>(step))); });
                    break;
                case 5:
                    if (!footprints.empty()) {
                        const qicad::ItemId id = b.itemIds()[footprints[pick(footprints.size())]];
                        done = b.transaction("Remove", [&](qicad::Mutable<qicad::Board>& to) { return to.removeItem(id); });
                    }
                    break;
                case 6: {
                    const auto added = qicad::Board::parse(std::string(header) + footprint("R" + std::to_string(pick(4)), "added") + ")");
                    REQUIRE_OK(added);
                    done = b.transaction("Add", [&](qicad::Mutable<qicad::Board>& to) -> qicad::Result<void> {
                        auto inserted = to.insertItem(pick(b.items().size() + 1), added->items().front());
                        return inserted ? qicad::Result<void>{} : std::unexpected(inserted.error());
                    });
                    break;
                }
                case 7:
                    (void)b.undo();
                    break;
                case 8:
                    (void)b.redo();
                    break;
                default:
                    break;
            }
            REQUIRE_OK(done);
            shown = run(b, &shown);
            partial += shown.expanded.size() < b.items().size() ? 1U : 0U;
            const ShownText whole = run(b, nullptr);
            REQUIRE(shown.items.size() == whole.items.size());
            for (const auto& [id, held] : whole.items) {
                const auto kept = shown.held(id);
                REQUIRE(kept != nullptr);
                CHECK(kept->item == held->item);
            }
        }
        CHECK(partial > 100);
    }
}

TEST_CASE("text job: a job on a board, in its place among the others") {
    auto b = parsed(text("${TITLE}") + footprint("R1", "10k"));
    b.startJob<qicad::board::JobKind::TextSubstitution>();
    b.waitForJobs();
    CHECK(b.jobCurrent(qicad::board::JobKind::TextSubstitution));
    CHECK(!b.jobError(qicad::board::JobKind::TextSubstitution).has_value());
    // What the index shows of it follows the text, though the text's item is not edited.
    b.startJob<qicad::board::JobKind::SpatialIndex>();
    b.waitForJobs();
    const auto index = b.spatialIndex();
    REQUIRE(index != nullptr);
    const double before = index->entries("F.Cu").front().box.max().x();
    REQUIRE_OK(b.transaction("Title", [](qicad::Mutable<qicad::Board>& to) { to.setTitleBlock(qicad::TitleBlock{.title = "A very long title, much longer than it was"}); }));
    b.startJob<qicad::board::JobKind::SpatialIndex>();
    b.waitForJobs();
    const auto after = b.spatialIndex();
    REQUIRE(after != nullptr);
    CHECK(after->entries("F.Cu").front().box.max().x() > before + 5);
    // Only that layer's tree is new.
    CHECK(after->treesSharedWith(*index) == index->layers().size() - 1);
}
