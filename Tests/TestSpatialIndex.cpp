/// @file
/// The spatial index, and the jobs that keep it and the zones' fills up to date.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <random>
#include <ranges>
#include <string>
#include <vector>

#include "Detail/BoardJobs.hpp"
#include "Detail/Jobs.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Board/SpatialIndex.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Project.hpp"
#include "TestFramework.hpp"

namespace {

    using qicad::board::JobKind;
    using qicad::board::SpatialIndex;
    using qicad::geo::Box2d;

    const qicad::Environment environment;

    const char* const header =
        "(kicad_pcb (version 20260206)\n"
        "  (layers (0 \"F.Cu\" signal) (1 \"In1.Cu\" signal) (2 \"In2.Cu\" signal) (3 \"B.Cu\" signal)\n"
        "          (5 \"F.SilkS\" user) (7 \"B.SilkS\" user) (1 \"F.Mask\" user) (3 \"B.Mask\" user) (25 \"Edge.Cuts\" user))\n"
        "  (net 0 \"\") (net 1 \"GND\") (net 2 \"VCC\")\n";

    qicad::Board board(const std::string& body) {
        auto parsed = qicad::Board::parse(std::string(header) + body + ")");
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + parsed.error().message);
            return qicad::Board{};
        }
        return std::move(*parsed);
    }

    /// One of each thing an index holds: tracks, an arc, vias, a zone, graphics
    /// and text, and a footprint of pads with its own zone and text.
    const char* const varied = R"(
        (segment (start 0 0) (end 10 0) (width 0.2) (layer "F.Cu") (net "GND"))
        (segment (start 0 5) (end 10 5) (width 0.4) (layer "B.Cu") (net "VCC"))
        (arc (start 20 0) (mid 22 2) (end 24 0) (width 0.3) (layer "In1.Cu") (net "VCC"))
        (via (at 5 5) (size 0.8) (drill 0.4) (layers "F.Cu" "B.Cu") (net "GND"))
        (via blind (at 8 8) (size 0.6) (drill 0.3) (layers "F.Cu" "In1.Cu") (net "VCC"))
        (zone (net "GND") (layers "*.Cu") (name "all") (polygon (pts (xy 30 0) (xy 40 0) (xy 40 10) (xy 30 10))))
        (zone (net "VCC") (layer "F.Cu") (name "front") (polygon (pts (xy 50 0) (xy 60 0) (xy 60 10) (xy 50 10))))
        (gr_line (start 0 20) (end 10 20) (stroke (width 0.15)) (layer "F.SilkS"))
        (gr_rect (start 0 30) (end 5 35) (stroke (width 0.1)) (fill yes) (layer "F.Cu"))
        (gr_text "T" (at 15 20) (layer "F.Cu") (effects (font (size 1 1))))
        (gr_line (start -5 -5) (end 80 -5) (stroke (width 0.1)) (layer "Edge.Cuts"))
        (footprint "L:R" (layer "F.Cu") (at 70 20 30)
          (property "Reference" "R1" (at 0 -3) (layer "F.SilkS") (effects (font (size 1 1))))
          (property "Hidden" "x" (at 0 3) (layer "F.SilkS") (hide yes) (effects (font (size 1 1))))
          (fp_line (start -3 3) (end 3 3) (stroke (width 0.12)) (layer "F.SilkS"))
          (pad "1" smd rect (at -1 0) (size 1 2) (layers "F.Cu" "F.Mask") (net "GND"))
          (pad "2" thru_hole oval (at 1 0) (size 1.5 2) (drill oval 0.6 1.2) (layers "*.Cu" "*.Mask") (net "VCC"))
          (pad "3" np_thru_hole circle (at 0 2) (size 1 1) (drill 1) (layers "*.Mask"))
          (zone (net "GND") (layer "B.Cu") (name "inner") (polygon (pts (xy -2 -2) (xy 2 -2) (xy 2 2) (xy -2 2)))))
    )";

    const std::vector<std::filesystem::path>& fixtures() {
        static const std::vector<std::filesystem::path> paths = [] {
            std::vector<std::filesystem::path> out;
            for (const auto& entry : std::filesystem::recursive_directory_iterator(QICAD_TEST_DATA_DIR)) {
                if (entry.path().extension() == ".kicad_pcb") {
                    out.push_back(entry.path());
                }
            }
            std::ranges::sort(out);
            return out;
        }();
        return paths;
    }

    bool isAnywhere(const Box2d& box) { return std::isnan(box.start.x()); }

    bool overlaps(const Box2d& a, const Box2d& b) {
        return isAnywhere(a) || isAnywhere(b) ||
               !(a.max().x() < b.min().x() || b.max().x() < a.min().x() || a.max().y() < b.min().y() || b.max().y() < a.min().y());
    }

    /// Whether `inner` lies in `outer`, but for rounding.
    bool inside(const Box2d& inner, const Box2d& outer) {
        constexpr double rounding = 1e-6;
        return isAnywhere(outer) || (inner.min().x() >= outer.min().x() - rounding && inner.min().y() >= outer.min().y() - rounding &&
                                     inner.max().x() <= outer.max().x() + rounding && inner.max().y() <= outer.max().y() + rounding);
    }

    std::vector<qicad::board::ItemReference> referencesOf(const std::vector<SpatialIndex::Entry>& entries) {
        std::vector<qicad::board::ItemReference> out;
        for (const auto& entry : entries) {
            out.push_back(entry.reference);
        }
        return out;
    }

    bool sameEntries(const SpatialIndex& a, const std::vector<SpatialIndex::Entry>& x, const SpatialIndex& b, const std::vector<SpatialIndex::Entry>& y) {
        if (x.size() != y.size()) {
            return false;
        }
        for (std::size_t i = 0; i < x.size(); ++i) {
            const bool sameBox = (isAnywhere(x[i].box) && isAnywhere(y[i].box)) || (x[i].box.start == y[i].box.start && x[i].box.end == y[i].box.end);
            if (x[i].reference != y[i].reference || !sameBox || a.netName(x[i].net) != b.netName(y[i].net)) {
                return false;
            }
        }
        return true;
    }

    /// Whether two indexes answer alike, whatever order they met their layers in.
    bool sameIndex(const SpatialIndex& a, const SpatialIndex& b) {
        auto layersA = a.layers();
        auto layersB = b.layers();
        std::ranges::sort(layersA);
        std::ranges::sort(layersB);
        // A name once met stays known, with no items on it: ignore such layers.
        const auto occupied = [](const SpatialIndex& index, std::vector<std::string> names) {
            std::erase_if(names, [&](const std::string& name) { return index.entries(name).empty(); });
            return names;
        };
        if (occupied(a, layersA) != occupied(b, layersB)) {
            return false;
        }
        for (const auto& layer : occupied(a, layersA)) {
            if (!sameEntries(a, a.entries(layer), b, b.entries(layer))) {
                return false;
            }
        }
        const Box2d everywhere{{-1e6, -1e6}, {1e6, 1e6}};
        return sameEntries(a, a.overlappingHoles(everywhere), b, b.overlappingHoles(everywhere)) && a.overlappingItems(everywhere) == b.overlappingItems(everywhere);
    }

    qicad::board::Item track(double y, const std::string& layer, const std::string& net = "GND") {
        qicad::board::SegmentItem segment{qicad::geo::RigidTransform{{0, y}}, layer};
        segment.end = qicad::Vector2d{10, 0};
        segment.width = 0.2;
        segment.net = qicad::NetName{net};
        return segment;
    }

    const qicad::board::ZoneItem& zoneNamed(const qicad::Board& b, const std::string& name) {
        for (const auto& zone : b.zones()) {
            if (zone.name == name) {
                return zone;
            }
        }
        throw std::logic_error("no zone named " + name);
    }

    /// `b`'s fills found by a refill, as the ZoneFill job should find them.
    qicad::board::ZoneFills refilled(const qicad::Board& b, const qicad::Environment& under = environment) {
        qicad::Board copy{b};
        std::mutex mutex;
        std::condition_variable changed;
        std::vector<qicad::board::ZoneFillResult> results;
        std::optional<qicad::Error> failure;
        std::size_t expected = 0;
        for (const auto& zone : copy.zones()) {
            expected += !zone.keepout && !(zone.placement && zone.placement->enabled) ? 1U : 0U;
        }
        copy.refillZones(under, nullptr, [&](qicad::Result<qicad::board::ZoneFillResult> result) {
            const std::scoped_lock lock(mutex);
            if (result) {
                results.push_back(std::move(*result));
            } else {
                failure = result.error();
            }
            changed.notify_all();
        });
        std::unique_lock lock(mutex);
        changed.wait(lock, [&] { return results.size() == expected || failure; });
        REQUIRE(!failure);
        for (const auto& result : results) {
            REQUIRE_OK(copy.applyZoneFill(result));
        }
        return copy.zoneFills();
    }

}  // namespace

TEST_CASE("spatial index: items are on the layers they name, in board order") {
    const auto b = board(varied);
    const SpatialIndex index(b, environment);
    using Reference = qicad::board::ItemReference;
    const auto on = [&](const std::string& layer) { return referencesOf(index.entries(layer)); };

    // Top-level items 0 to 10, and the footprint at 11.
    CHECK((on("F.Cu") == std::vector<Reference>{{0, {}}, {3, {}}, {4, {}}, {5, {}}, {6, {}}, {8, {}}, {9, {}}, {11, 3}, {11, 4}}));
    CHECK((on("In1.Cu") == std::vector<Reference>{{2, {}}, {3, {}}, {4, {}}, {5, {}}, {11, 4}}));
    CHECK((on("In2.Cu") == std::vector<Reference>{{3, {}}, {5, {}}, {11, 4}}));
    CHECK((on("B.Cu") == std::vector<Reference>{{1, {}}, {3, {}}, {5, {}}, {11, 4}, {11, 6}}));
    CHECK((on("F.Mask") == std::vector<Reference>{{11, 3}, {11, 4}, {11, 5}}));
    CHECK((on("B.Mask") == std::vector<Reference>{{11, 4}, {11, 5}}));
    // A hidden field has no place.
    CHECK((on("F.SilkS") == std::vector<Reference>{{7, {}}, {11, 0}, {11, 2}}));
    CHECK((on("Edge.Cuts") == std::vector<Reference>{{10, {}}}));
    CHECK(on("B.SilkS").empty());
    CHECK(on("No.Such.Layer").empty());
}

TEST_CASE("spatial index: a name the board does not define is a layer too") {
    const auto b = board("(gr_line (start 0 0) (end 1 0) (stroke (width 0.1)) (layer \"User.9\"))");
    const SpatialIndex index(b, environment);
    REQUIRE(index.entries("User.9").size() == 1);
    CHECK(std::ranges::contains(index.layers(), std::string("User.9")));
}

TEST_CASE("spatial index: entries tell items' nets apart") {
    const auto b = board(varied);
    const SpatialIndex index(b, environment);
    const auto front = index.entries("F.Cu");
    REQUIRE(front.size() >= 2);
    CHECK_EQ(index.netName(front[0].net), std::string("GND"));  // the track
    CHECK_EQ(index.netName(front[2].net), std::string("VCC"));  // the blind via
    const auto silk = index.entries("F.SilkS");
    CHECK_EQ(index.netName(silk[0].net), std::string(""));
}

TEST_CASE("spatial index: every part's copper and shapes lie within its box, on every fixture") {
    std::vector<qicad::Board> boards;
    boards.push_back(board(varied));
    boards.push_back(board(R"(
        (footprint "L:Scaled" (layer "F.Cu") (transform (translate 10 10) (rotate 30) (scale 2 0.5))
          (property "Reference" "R1" (at 1 1) (layer "F.SilkS") (effects (font (size 1 1))))
          (fp_line (start -3 3) (end 3 3) (stroke (width 0.5)) (layer "F.SilkS"))
          (pad "1" smd rect (at -1 0 45) (size 1 2) (layers "F.Cu" "F.Mask"))
          (pad "2" thru_hole circle (at 2 1) (size 1.5 1.5) (drill 0.6) (layers "*.Cu" "*.Mask")))
        (footprint "L:Back" (layer "B.Cu") (at 30 30 90)
          (fp_text user "text" (at 1 1) (layer "B.SilkS") (effects (font (size 1 1)) (justify mirror)))
          (pad "1" smd roundrect (at 1 0) (size 2 1) (roundrect_rratio 0.25) (layers "B.Cu" "B.Mask")))
    )"));
    for (const auto& path : fixtures()) {
        auto read = qicad::Board::read(path);
        REQUIRE_OK(read);
        boards.push_back(std::move(*read));
    }
    std::size_t checked = 0;
    for (const auto& b : boards) {
        const SpatialIndex index(b, environment);
        for (const auto& layer : b.layers()) {
            const auto entries = index.entries(layer.name);
            for (std::size_t i = 0; i < b.items().size(); ++i) {
                const auto parts = qicad::detail::BoardAccess::drawnShapes(b, b.items()[i], layer.name, environment);
                if (!parts) {
                    continue;
                }
                for (const auto& part : *parts) {
                    const qicad::board::ItemReference reference{i, part.child};
                    const auto found = std::ranges::find(entries, reference, &SpatialIndex::Entry::reference);
                    // A zone's stored fill may have been left outside its outline.
                    const bool zone = part.child ? qicad::holdsAlternative<qicad::board::ZoneItem>(qicad::get<qicad::board::FootprintInstanceItem>(b.items()[i]).footprint.items[*part.child])
                                                 : qicad::holdsAlternative<qicad::board::ZoneItem>(b.items()[i]);
                    if (zone) {
                        continue;
                    }
                    REQUIRE(found != entries.end());
                    if (!inside(part.shape.boundingBox(), found->box)) {
                        test::fail(__FILE__, __LINE__, "item " + std::to_string(i) + " has copper outside its box on " + layer.name);
                    }
                    ++checked;
                }
            }
        }
    }
    CHECK(checked > 50);
}

TEST_CASE("spatial index: text's box is around it as it is drawn, its variables expanded") {
    auto parsed = qicad::Board::parse(std::string(header) + R"(
        (title_block (title "A very long title indeed, much longer than its variable"))
        (gr_text "${TITLE}" (at 0 0) (layer "F.Cu") (effects (font (size 1 1)) (justify left)))
        (gr_text "${R1:VALUE}" (at 0 10) (layer "F.Cu") (effects (font (size 1 1)) (justify left)))
        (gr_text "${V}" (at 0 20) (layer "F.Cu") (effects (font (size 1 1)) (justify left)))
        (footprint "L:R" (layer "F.Cu") (at 50 50)
          (property "Reference" "R1" (at 0 0) (layer "F.SilkS") (effects (font (size 1 1))))
          (property "Value" "a very long value, much longer than its reference" (at 0 2) (layer "F.SilkS") (effects (font (size 1 1))))
          (fp_text user "${VALUE}" (at 0 4) (layer "F.Cu") (effects (font (size 1 1)) (justify left))))
        ))");
    REQUIRE_OK(parsed);
    auto& b = *parsed;
    qicad::Environment under;
    under.textVariables.push_back({{"V", "a very long variable, much longer than its name"}});
    const SpatialIndex index(b, under);
    const auto entries = index.entries("F.Cu");
    REQUIRE(entries.size() == 4);
    for (const auto& entry : entries) {
        const auto parts = b.copperShapes(b.items()[entry.reference.item], "F.Cu", under);
        REQUIRE_OK(parts);
        REQUIRE(!parts->empty());
        const auto part = std::ranges::find(*parts, entry.reference.child, &qicad::board::CopperShape::child);
        REQUIRE(part != parts->end());
        CHECK(inside(part->shape.boundingBox(), entry.box));
        CHECK(part->shape.boundingBox().max().x() > entry.box.min().x() + 20);  // much more than the name
    }

    // A value changing elsewhere changes what the box holds, though that item
    // is not the one edited.
    const SpatialIndex before(b, under);
    const std::size_t footprint = b.items().size() - 1;
    auto edited = b.items()[footprint];
    qicad::get<qicad::board::FootprintProperty>(qicad::get<qicad::board::FootprintInstanceItem>(edited).footprint.items[1]).attributes.text.text = "short";
    const qicad::ItemId id = b.itemIds()[footprint];
    REQUIRE_OK(b.transaction("Value", [&](qicad::Mutable<qicad::Board>& change) { return change.replaceItem(id, edited); }));
    const SpatialIndex updated(before, b, under);
    CHECK(sameIndex(updated, SpatialIndex(b, under)));
    CHECK(updated.entries("F.Cu")[1].box.max().x() < before.entries("F.Cu")[1].box.max().x());
}

TEST_CASE("spatial index: every drilled hole is found, whatever layers it goes through") {
    const auto b = board(varied);
    const SpatialIndex index(b, environment);
    const Box2d everywhere{{-1e6, -1e6}, {1e6, 1e6}};
    const auto holes = index.overlappingHoles(everywhere);
    using Reference = qicad::board::ItemReference;
    CHECK((referencesOf(holes) == std::vector<Reference>{{3, {}}, {4, {}}, {11, 4}, {11, 5}}));
    // Each around the drill, not the land.
    CHECK(std::abs(holes[0].box.max().x() - 5.2) < 1e-9);
    CHECK(index.overlappingHoles(Box2d{{5.3, 5.3}, {5.31, 5.31}}).empty());
    CHECK((referencesOf(index.overlappingHoles(Box2d{{8, 8}, {8, 8}})) == std::vector<Reference>{{4, {}}}));
    CHECK_EQ(index.netName(holes[0].net), std::string("GND"));
    CHECK_EQ(index.netName(holes[1].net), std::string("VCC"));
    CHECK_EQ(index.netName(holes[2].net), std::string("VCC"));
}

TEST_CASE("spatial index: looking in a region finds what looking at every box would") {
    const auto b = board(varied);
    const SpatialIndex index(b, environment);
    std::mt19937 random(1);
    std::uniform_real_distribution<double> at(-10, 90);
    std::uniform_real_distribution<double> size(0, 30);
    for (int i = 0; i < 300; ++i) {
        const double x = at(random);
        const double y = at(random);
        const Box2d region{{x, y}, {x + size(random), y + size(random)}};
        for (const auto& layer : index.layers()) {
            std::vector<qicad::board::ItemReference> expected;
            for (const auto& entry : index.entries(layer)) {
                if (overlaps(entry.box, region)) {
                    expected.push_back(entry.reference);
                }
            }
            CHECK((referencesOf(index.overlapping(layer, region)) == expected));
        }
    }
}

TEST_CASE("spatial index: the items near a region are those a look at each box would find") {
    const auto b = board(varied);
    const SpatialIndex index(b, environment);
    std::mt19937 random(2);
    std::uniform_real_distribution<double> at(-10, 90);
    for (int i = 0; i < 300; ++i) {
        const double x = at(random);
        const double y = at(random);
        const Box2d region{{x, y}, {x + 5, y + 5}};
        std::vector<std::size_t> expected;
        for (std::size_t k = 0; k < b.items().size(); ++k) {
            const auto box = qicad::visit(
                [&](const auto& value) -> std::optional<Box2d> {
                    if constexpr (requires { value.boundingBox(environment); }) {
                        const auto bound = value.boundingBox(environment);
                        return bound ? std::optional(*bound) : std::nullopt;
                    } else {
                        return std::nullopt;
                    }
                },
                b.items()[k]);
            if (!box || overlaps(*box, region)) {
                expected.push_back(k);
            }
        }
        const auto found = index.overlappingItems(region);
        // All it would find, and only more where a footprint's children reach
        // beyond the box it gives itself.
        for (const std::size_t k : expected) {
            CHECK(std::ranges::contains(found, k));
        }
        CHECK(std::ranges::is_sorted(found));
    }
}

TEST_CASE("spatial index: candidate pairs are those within the distance, once each, in order") {
    const auto b = board(varied);
    const SpatialIndex index(b, environment);
    for (const double distance : {0.0, 0.5, 5.0, 100.0}) {
        for (const auto& layer : index.layers()) {
            const auto entries = index.entries(layer);
            std::vector<std::pair<qicad::board::ItemReference, qicad::board::ItemReference>> expected;
            for (std::size_t i = 0; i < entries.size(); ++i) {
                for (std::size_t j = i + 1; j < entries.size(); ++j) {
                    const Box2d grown{entries[i].box.min() - qicad::Vector2d{distance, distance}, entries[i].box.max() + qicad::Vector2d{distance, distance}};
                    if (overlaps(grown, entries[j].box)) {
                        expected.emplace_back(entries[i].reference, entries[j].reference);
                    }
                }
            }
            std::vector<std::pair<qicad::board::ItemReference, qicad::board::ItemReference>> found;
            index.forEachPair(layer, distance, [&](const SpatialIndex::Entry& a, const SpatialIndex::Entry& c) { found.emplace_back(a.reference, c.reference); });
            CHECK(found == expected);
        }
    }
}

TEST_CASE("spatial index: built from an earlier one, it is the index built afresh, through any edits") {
    auto b = board(varied);
    SpatialIndex index(b, environment);
    std::mt19937 random(3);
    const std::array<std::string, 4> layers{"F.Cu", "In1.Cu", "B.Cu", "F.SilkS"};
    const auto pick = [&](std::size_t count) { return std::uniform_int_distribution<std::size_t>(0, count - 1)(random); };
    for (int step = 0; step < 400; ++step) {
        const std::size_t action = pick(9);
        const double y = 100.0 + static_cast<double>(pick(50));
        qicad::Result<void> done;
        if (action <= 1) {
            done = b.transaction("Add", [&](qicad::Mutable<qicad::Board>& change) { change.addItem(track(y, layers[pick(layers.size())])); });
        } else if (action == 2) {
            done = b.transaction("Insert", [&](qicad::Mutable<qicad::Board>& change) -> qicad::Result<void> {
                auto inserted = change.insertItem(pick(b.items().size() + 1), track(y, layers[pick(layers.size())], "VCC"));
                return inserted ? qicad::Result<void>{} : std::unexpected(inserted.error());
            });
        } else if (action == 3 && !b.items().empty()) {
            const qicad::ItemId id = b.itemIds()[pick(b.items().size())];
            done = b.transaction("Remove", [&](qicad::Mutable<qicad::Board>& change) { return change.removeItem(id); });
        } else if (action == 4 && !b.items().empty()) {
            const qicad::ItemId id = b.itemIds()[pick(b.items().size())];
            done = b.transaction("Replace", [&](qicad::Mutable<qicad::Board>& change) { return change.replaceItem(id, track(y, layers[pick(layers.size())])); });
        } else if (action == 5) {
            (void)b.undo();
        } else if (action == 6) {
            (void)b.redo();
        } else if (action == 7 && pick(8) == 0) {
            done = b.transaction("Reorder", [&](qicad::Mutable<qicad::Board>& change) {
                auto items = b.items();
                std::ranges::reverse(items);
                change.setItems(std::move(items));
            });
        } else if (action == 8 && pick(16) == 0) {
            // What is not an item can change what items are on.
            done = b.transaction("Layers", [&](qicad::Mutable<qicad::Board>& change) {
                auto table = b.layers();
                table.push_back({40, "User.1", qicad::board::LayerType::User, false, std::nullopt});
                change.setLayers(std::move(table));
            });
        }
        REQUIRE_OK(done);
        SpatialIndex updated(index, b, environment);
        const SpatialIndex fresh(b, environment);
        REQUIRE(sameIndex(updated, fresh));
        index = std::move(updated);
    }
}

TEST_CASE("spatial index: only layers where a box changed have their trees built again") {
    auto b = board(varied);
    const SpatialIndex before(b, environment);
    const std::size_t all = before.layers().size();

    // Nothing changed: every tree is shared.
    const SpatialIndex same(before, b, environment);
    CHECK(same.treesSharedWith(before) == all);

    // A track on F.Cu changes F.Cu alone.
    REQUIRE_OK(b.transaction("Add", [&](qicad::Mutable<qicad::Board>& change) { change.addItem(track(100, "F.Cu")); }));
    const SpatialIndex added(before, b, environment);
    CHECK(added.treesSharedWith(before) == all - 1);
    CHECK(sameIndex(added, SpatialIndex(b, environment)));

    // Changing what no box shows changes nothing.
    const qicad::ItemId id = b.itemIds().back();
    auto renamed = b.items().back();
    qicad::get<qicad::board::SegmentItem>(renamed).locked() = true;
    REQUIRE_OK(b.transaction("Lock", [&](qicad::Mutable<qicad::Board>& change) { return change.replaceItem(id, renamed); }));
    const SpatialIndex locked(added, b, environment);
    CHECK(locked.treesSharedWith(added) == all);

    // An insertion early on moves later items without changing their layers.
    REQUIRE_OK(b.transaction("Insert", [&](qicad::Mutable<qicad::Board>& change) -> qicad::Result<void> {
        auto inserted = change.insertItem(0, track(200, "B.Cu"));
        return inserted ? qicad::Result<void>{} : std::unexpected(inserted.error());
    }));
    const SpatialIndex inserted(locked, b, environment);
    CHECK(inserted.treesSharedWith(locked) == all - 1);
    CHECK(sameIndex(inserted, SpatialIndex(b, environment)));
    CHECK(inserted.entries("F.Cu").front().reference.item == 1);
    CHECK(locked.entries("F.Cu").front().reference.item == 0);

    // A comment changes nothing an index looks at.
    REQUIRE_OK(b.transaction("Comment", [&](qicad::Mutable<qicad::Board>& change) { change.addLeadingComment(qicad::Comment{"note"}); }));
    CHECK(SpatialIndex(inserted, b, environment).treesSharedWith(inserted) == all);
}

TEST_CASE("spatial index: it outlives its board, and is unmoved by later edits") {
    std::optional<SpatialIndex> index;
    {
        auto b = board(varied);
        index.emplace(b, environment);
        const auto before = referencesOf(index->entries("F.Cu"));
        REQUIRE_OK(b.transaction("Add", [&](qicad::Mutable<qicad::Board>& change) { change.addItem(track(100, "F.Cu")); }));
        CHECK(referencesOf(index->entries("F.Cu")) == before);
    }
    CHECK(!index->entries("F.Cu").empty());
    CHECK(SpatialIndex{}.layers().empty());
    CHECK(SpatialIndex{}.entries("F.Cu").empty());
    CHECK(SpatialIndex{}.overlappingItems(Box2d{{0, 0}, {1, 1}}).empty());
}

TEST_CASE("board jobs: the spatial index is made when asked for, for the board as it stands") {
    auto b = board(varied);
    CHECK(b.spatialIndex() == nullptr);
    b.startJob<JobKind::SpatialIndex>();
    b.waitForJobs();
    CHECK(!b.jobsPending());
    const auto first = b.spatialIndex();
    REQUIRE(first != nullptr);
    CHECK(sameIndex(*first, SpatialIndex(b, environment)));
    CHECK(b.jobCurrent(JobKind::SpatialIndex));

    // Asking again makes nothing new.
    b.startJob<JobKind::SpatialIndex>();
    b.waitForJobs();
    CHECK(b.spatialIndex() == first);

    // An edit makes it out of date at once, but nothing runs until asked for.
    REQUIRE_OK(b.transaction("Add", [&](qicad::Mutable<qicad::Board>& change) { change.addItem(track(100, "F.Cu")); }));
    CHECK(b.spatialIndex() == nullptr);
    CHECK(!b.jobCurrent(JobKind::SpatialIndex));
    b.commitJobs();
    CHECK(!b.jobsPending());
    b.startJob<JobKind::SpatialIndex>();
    b.waitForJobs();
    const auto second = b.spatialIndex();
    REQUIRE(second != nullptr);
    CHECK(sameIndex(*second, SpatialIndex(b, environment)));
    // Built from the first: only F.Cu's tree is new.
    CHECK(second->treesSharedWith(*first) == first->layers().size() - 1);
    // Undoing is an edit like any other.
    REQUIRE(b.undo());
    b.startJob<JobKind::SpatialIndex>();
    b.waitForJobs();
    CHECK(sameIndex(*b.spatialIndex(), SpatialIndex(b, environment)));
}

TEST_CASE("board jobs: a job's copy of a board has what it needs, but no fills unless given them") {
    const auto b = board(R"(
        (zone (net "GND") (layer "F.Cu") (polygon (pts (xy 0 0) (xy 10 0) (xy 10 10) (xy 0 10)))
          (filled_polygon (layer "F.Cu") (pts (xy 1 1) (xy 9 1) (xy 9 9) (xy 1 9)))))");
    const auto copy = qicad::detail::BoardAccess::copyForJob(b);
    CHECK(copy->itemIds() == b.itemIds());
    CHECK(qicad::detail::BoardAccess::revision(*copy) == qicad::detail::BoardAccess::revision(b));
    CHECK(!copy->canUndo());
    const auto refused = copy->copperShapes(copy->items().front(), "F.Cu", environment);
    REQUIRE(!refused);
    CHECK(refused.error().code == qicad::ErrorCode::InvalidArgument);
    const auto given = copy->copperShapes(copy->items().front(), "F.Cu", environment, b.zoneFills());
    REQUIRE_OK(given);
    CHECK(given->size() == 1);
    CHECK(b.copperShapes(b.items().front(), "F.Cu", environment)->size() == 1);
}

TEST_CASE("board jobs: a copy keeps its items' identifiers though earlier ones have gone") {
    auto b = board(varied);
    const qicad::ItemId first = b.itemIds().front();
    REQUIRE_OK(b.transaction("Remove", [&](qicad::Mutable<qicad::Board>& change) { return change.removeItem(first); }));
    const auto copy = qicad::detail::BoardAccess::copyForJob(b);
    CHECK(copy->itemIds() == b.itemIds());
    CHECK(copy->itemIds().front() != qicad::ItemId{1});
}

TEST_CASE("board jobs: the ZoneFill job fills every zone as a refill does, leaving the items alone") {
    auto b = board(R"(
        (gr_line (start 0 0) (end 30 0) (stroke (width 0.1)) (layer "Edge.Cuts"))
        (gr_line (start 30 0) (end 30 30) (stroke (width 0.1)) (layer "Edge.Cuts"))
        (gr_line (start 30 30) (end 0 30) (stroke (width 0.1)) (layer "Edge.Cuts"))
        (gr_line (start 0 30) (end 0 0) (stroke (width 0.1)) (layer "Edge.Cuts"))
        (segment (start 5 15) (end 25 15) (width 0.5) (layer "F.Cu") (net "VCC"))
        (via (at 15 15) (size 1) (drill 0.5) (layers "F.Cu" "B.Cu") (net "VCC"))
        (zone (net "GND") (layer "F.Cu") (name "low") (priority 0) (polygon (pts (xy 1 1) (xy 29 1) (xy 29 29) (xy 1 29))))
        (zone (net "VCC") (layer "F.Cu") (name "high") (priority 1) (polygon (pts (xy 2 2) (xy 12 2) (xy 12 12) (xy 2 12))))
        (zone (net "GND") (layer "B.Cu") (name "back") (polygon (pts (xy 1 1) (xy 29 1) (xy 29 29) (xy 1 29))))
        (zone (net "") (layer "F.Cu") (name "keepout") (keepout (tracks allowed) (vias allowed) (pads allowed) (copperpour allowed) (footprints allowed))
          (polygon (pts (xy 20 20) (xy 22 20) (xy 22 22) (xy 20 22))))
    )");
    CHECK(b.filledPolygons(zoneNamed(b, "low")).empty());
    const auto expected = refilled(b);
    b.startJob<JobKind::SpatialIndex>();
    b.waitForJobs();
    const auto index = b.spatialIndex();

    b.startJob<JobKind::ZoneFill>();
    b.waitForJobs();
    CHECK(b.jobCurrent(JobKind::ZoneFill));
    REQUIRE(!b.jobError(JobKind::ZoneFill).has_value());
    CHECK(b.zoneFills() == expected);
    CHECK(!b.filledPolygons(zoneNamed(b, "low")).empty());
    CHECK(!b.filledPolygons(zoneNamed(b, "back")).empty());
    CHECK(b.zoneFilled(zoneNamed(b, "high")));
    CHECK(b.filledPolygons(zoneNamed(b, "keepout")).empty());

    // The revision has not moved, nor the history, so the index is still good.
    CHECK(!b.canUndo());
    CHECK(b.spatialIndex() == index);
    // It is a change to what would be written, all the same.
    CHECK(b.documentModificationState());
    const auto copper = b.copperShapes(b.items()[6], "F.Cu", environment);
    REQUIRE_OK(copper);
    CHECK(copper->size() == 1);
}

TEST_CASE("board jobs: fills are only made again when what they depend on changes") {
    auto b = board(R"(
        (segment (start 5 15) (end 25 15) (width 0.5) (layer "F.Cu") (net "VCC"))
        (zone (net "GND") (layer "F.Cu") (name "z") (polygon (pts (xy 1 1) (xy 29 1) (xy 29 29) (xy 1 29))))
    )");
    const qicad::ItemId zone = b.itemIds()[1];
    b.startJob<JobKind::ZoneFill>();
    b.waitForJobs();
    const auto* first = b.zoneFills().find(zone);
    REQUIRE(first != nullptr);

    // A comment leaves them standing: the very same fill, not one made again.
    REQUIRE_OK(b.transaction("Comment", [&](qicad::Mutable<qicad::Board>& change) { change.addLeadingComment(qicad::Comment{"note"}); }));
    CHECK(!b.jobCurrent(JobKind::ZoneFill));
    b.startJob<JobKind::ZoneFill>();
    b.waitForJobs();
    CHECK(b.jobCurrent(JobKind::ZoneFill));
    CHECK(b.zoneFills().find(zone) == first);

    // A track does not.
    REQUIRE_OK(b.transaction("Add", [&](qicad::Mutable<qicad::Board>& change) { change.addItem(track(20, "F.Cu", "VCC")); }));
    b.startJob<JobKind::ZoneFill>();
    b.waitForJobs();
    CHECK(b.zoneFills().find(zone) != first);
    CHECK(b.zoneFills() == refilled(b));
}

TEST_CASE("board jobs: an edit while a fill runs gives fills of the board as edited") {
    auto b = board(R"(
        (zone (net "GND") (layer "F.Cu") (name "z") (polygon (pts (xy 1 1) (xy 29 1) (xy 29 29) (xy 1 29))))
    )");
    b.startJob<JobKind::ZoneFill>();
    REQUIRE_OK(b.transaction("Add", [&](qicad::Mutable<qicad::Board>& change) { change.addItem(track(15, "F.Cu", "VCC")); }));
    b.commitJobs();
    REQUIRE_OK(b.transaction("Add", [&](qicad::Mutable<qicad::Board>& change) { change.addItem(track(25, "F.Cu", "VCC")); }));
    b.waitForJobs();
    CHECK(b.jobCurrent(JobKind::ZoneFill));
    CHECK(b.zoneFills() == refilled(b));
}

TEST_CASE("board jobs: a board may be destroyed or moved with jobs running") {
    const std::string body = R"(
        (segment (start 5 15) (end 25 15) (width 0.5) (layer "F.Cu") (net "VCC"))
        (zone (net "GND") (layer "F.Cu") (name "z") (polygon (pts (xy 1 1) (xy 29 1) (xy 29 29) (xy 1 29))))
    )";
    {
        auto b = board(body);
        b.startJob<JobKind::ZoneFill>();
    }
    auto from = board(body);
    from.startJob<JobKind::ZoneFill>();
    qicad::Board moved = std::move(from);
    moved.waitForJobs();
    CHECK(moved.jobCurrent(JobKind::ZoneFill));
    CHECK(moved.zoneFills() == refilled(moved));
}

TEST_CASE("board jobs: the ready handler reports results for the board's thread to commit") {
    auto b = board(varied);
    std::mutex mutex;
    std::condition_variable changed;
    int ready = 0;
    b.setJobsReadyHandler([&] {
        const std::scoped_lock lock(mutex);
        ++ready;
        changed.notify_all();
    });
    b.startJob<JobKind::SpatialIndex>();
    while (b.jobsPending()) {
        std::unique_lock lock(mutex);
        REQUIRE(changed.wait_for(lock, std::chrono::seconds(60), [&] { return ready > 0; }));
        ready = 0;
        lock.unlock();
        b.commitJobs();
    }
    CHECK(b.spatialIndex() != nullptr);
}

TEST_CASE("board jobs: the standard inputs decide what jobs make, and changing them makes it again") {
    auto b = board(R"(
        (segment (start 5 15) (end 25 15) (width 0.5) (layer "F.Cu") (net "VCC"))
        (zone (net "GND") (layer "F.Cu") (name "z") (polygon (pts (xy 1 1) (xy 29 1) (xy 29 29) (xy 1 29))))
    )");
    const auto projectWith = [](const std::string& clearance) {
        auto parsed = qicad::Project::parse(R"({"net_settings": {"classes": [{"name": "Default", "clearance": )" + clearance + "}]}}");
        REQUIRE_OK(parsed);
        return std::move(*parsed);
    };
    const qicad::Project narrow = projectWith("0.1");
    qicad::Environment underNarrow;
    underNarrow.project = &narrow;
    b.setStandardInputs(underNarrow, nullptr);
    b.startJob<JobKind::ZoneFill>();
    b.waitForJobs();
    const auto narrowFills = b.zoneFills();
    CHECK(narrowFills == refilled(b, underNarrow));

    // The same inputs again leave everything current.
    const qicad::Project same = projectWith("0.1");
    qicad::Environment underSame;
    underSame.project = &same;
    b.setStandardInputs(underSame, nullptr);
    CHECK(b.jobCurrent(JobKind::ZoneFill));

    // Others do not, though nothing runs until asked for.
    const qicad::Project wide = projectWith("2");
    qicad::Environment underWide;
    underWide.project = &wide;
    b.setStandardInputs(underWide, nullptr);
    CHECK(!b.jobCurrent(JobKind::ZoneFill));
    CHECK(b.zoneFills() == narrowFills);
    b.startJob<JobKind::ZoneFill>();
    b.waitForJobs();
    CHECK(!(b.zoneFills() == narrowFills));
    CHECK(b.zoneFills() == refilled(b, underWide));
}

TEST_CASE("board jobs: fills from a file are readable but not authoritative, and go back to the file") {
    const std::string text = std::string(header) + R"(
        (zone (net "GND") (layer "F.Cu") (name "z") (fill yes (thermal_gap 0.5)) (polygon (pts (xy 0 0) (xy 10 0) (xy 10 10) (xy 0 10)))
          (filled_polygon (layer "F.Cu") (pts (xy 1 1) (xy 9 1) (xy 9 9) (xy 1 9))))
        (zone (net "GND") (layer "B.Cu") (name "unfilled") (fill (thermal_gap 0.5)) (polygon (pts (xy 0 0) (xy 10 0) (xy 10 10) (xy 0 10))))
        (zone (net "") (layer "F.Cu") (name "rule") (keepout (tracks allowed) (vias allowed) (pads allowed) (copperpour allowed) (footprints allowed))
          (polygon (pts (xy 0 0) (xy 1 0) (xy 1 1)))
          (filled_polygon (layer "F.Cu") (pts (xy 0 0) (xy 1 0) (xy 1 1))))
        (footprint "L:R" (layer "F.Cu") (at 5 5)
          (zone (net "GND") (layer "F.Cu") (name "child") (fill yes) (polygon (pts (xy 0 0) (xy 1 0) (xy 1 1) (xy 0 1)))
            (filled_polygon (layer "F.Cu") (pts (xy 5 5) (xy 6 5) (xy 6 6) (xy 5 6)))))
    )" + ")";
    auto b = qicad::Board::parse(text);
    REQUIRE_OK(b);
    CHECK(b->filledPolygons(zoneNamed(*b, "z")).size() == 1);
    CHECK(b->zoneFilled(zoneNamed(*b, "z")));
    CHECK(!b->zoneFilled(zoneNamed(*b, "unfilled")));
    CHECK(b->filledPolygons(zoneNamed(*b, "unfilled")).empty());
    CHECK(b->filledPolygons(zoneNamed(*b, "child")).size() == 1);
    CHECK(!b->jobCurrent(JobKind::ZoneFill));
    // Nothing of them stays in the content.
    CHECK(b->content().zoneFills.empty());

    // They survive reading and writing.
    const auto written = b->serialize();
    REQUIRE_OK(written);
    const std::string flat = test::flat(*written);
    CHECK(flat.find("(name \"z\") (fill yes") != std::string::npos);
    CHECK(flat.find("(name \"unfilled\") (fill yes") == std::string::npos);
    auto reread = qicad::Board::parse(*written);
    REQUIRE_OK(reread);
    CHECK(*reread == *b);

    // As a value holding all a file has, they make an equal board.
    const qicad::board::Content content = b->contentWithFills();
    CHECK(content.zoneFills.size() == 2);  // "z" and "rule"; a footprint's are its own
    CHECK(qicad::Board(content) == *b);

    // Equality looks at them.
    auto other = qicad::Board::parse(text);
    REQUIRE_OK(other);
    REQUIRE_OK(other->setZoneFill(zoneNamed(*other, "z"), {}));
    CHECK(!(*other == *b));

    // The job replaces what it fills, and keeps what it does not.
    b->startJob<JobKind::ZoneFill>();
    b->waitForJobs();
    CHECK(b->jobCurrent(JobKind::ZoneFill));
    CHECK(b->zoneFilled(zoneNamed(*b, "unfilled")));
    CHECK(b->filledPolygons(zoneNamed(*b, "rule")).size() == 1);
}

TEST_CASE("board jobs: a refill's result is the latest fill, but not authoritative") {
    auto b = board(R"(
        (zone (net "GND") (layer "F.Cu") (name "z") (polygon (pts (xy 1 1) (xy 29 1) (xy 29 29) (xy 1 29))))
    )");
    b.startJob<JobKind::ZoneFill>();
    b.waitForJobs();
    REQUIRE(b.jobCurrent(JobKind::ZoneFill));
    REQUIRE_OK(b.setZoneFill(zoneNamed(b, "z"), {}));
    CHECK(!b.jobCurrent(JobKind::ZoneFill));
    CHECK(b.filledPolygons(zoneNamed(b, "z")).empty());
    b.startJob<JobKind::ZoneFill>();
    b.waitForJobs();
    CHECK(!b.filledPolygons(zoneNamed(b, "z")).empty());
    // A reference to no zone of this board is refused.
    const qicad::board::ZoneItem stranger;
    CHECK(!b.setZoneFill(stranger, {}));
    CHECK(b.filledPolygons(stranger).empty());
}

TEST_CASE("board: a board counts as modified when its fills differ from those read or saved") {
    const auto path = std::filesystem::temp_directory_path() / "qicad_test_saved_fills.kicad_pcb";
    auto b = board(R"(
        (zone (net "GND") (layer "F.Cu") (name "z") (polygon (pts (xy 1 1) (xy 29 1) (xy 29 29) (xy 1 29))))
    )");
    REQUIRE_OK(b.write(path));
    auto read = qicad::Board::read(path);
    REQUIRE_OK(read);
    CHECK(!read->documentModificationState());
    read->startJob<JobKind::ZoneFill>();
    read->waitForJobs();
    CHECK(read->documentModificationState());
    REQUIRE_OK(read->write(path));
    CHECK(!read->documentModificationState());
    REQUIRE_OK(read->setZoneFill(zoneNamed(*read, "z"), {}));
    CHECK(read->documentModificationState());
    std::filesystem::remove(path);
}

TEST_CASE("board: an item added to a board brings no zone fills with it") {
    auto file = qicad::Footprint::parse(R"((footprint "L:R" (version 20260206) (layer "F.Cu")
        (zone (net "GND") (layer "F.Cu") (name "child") (fill yes) (polygon (pts (xy 0 0) (xy 1 0) (xy 1 1) (xy 0 1)))
          (filled_polygon (layer "F.Cu") (pts (xy 0 0) (xy 1 0) (xy 1 1) (xy 0 1))))))");
    REQUIRE_OK(file);
    CHECK(file->content().zoneFills.size() == 1);
    qicad::Board b;
    REQUIRE_OK(b.transaction("Place", [&](qicad::Mutable<qicad::Board>& change) { change.placeFootprint(*file, {}); }));
    const auto& placed = qicad::get<qicad::board::FootprintInstanceItem>(b.items().front());
    CHECK(placed.footprint.zoneFills.empty());
    CHECK(b.zoneFills().size() == 0);
}

TEST_CASE("footprint: changing which items it has forgets its zones' fills, which go by position") {
    auto file = qicad::Footprint::parse(R"((footprint "L:R" (version 20260206) (layer "F.Cu")
        (zone (net "GND") (layer "F.Cu") (name "child") (polygon (pts (xy 0 0) (xy 1 0) (xy 1 1) (xy 0 1)))
          (filled_polygon (layer "F.Cu") (pts (xy 0 0) (xy 1 0) (xy 1 1) (xy 0 1))))))");
    REQUIRE_OK(file);
    REQUIRE(file->content().zoneFills.size() == 1);
    REQUIRE_OK(file->transaction("Insert", [&](qicad::Mutable<qicad::Footprint>& change) -> qicad::Result<void> {
        auto inserted = change.insertItem(0, qicad::Comment{"first"});
        return inserted ? qicad::Result<void>{} : std::unexpected(inserted.error());
    }));
    CHECK(file->content().zoneFills.empty());
    // Undoing brings them back with the items they were for.
    REQUIRE(file->undo());
    CHECK(file->content().zoneFills.size() == 1);
}

// A job of another family, shaped as the design rule check will be: what it
// needs arrives as arguments, the spatial index among them.

namespace {

    enum class Checking : std::size_t { Snapshot, Text, SpatialIndex, Checks, count };

    struct CheckResult {
        std::size_t pairs = 0;
        std::size_t expected = 0;
    };

}  // namespace

namespace qicad::detail {

    template <>
    struct JobTraits<Checking::Snapshot> {
        using Output = BoardSnapshot;
        static constexpr std::array<Checking, 0> needs{};
        static constexpr bool fromOwner = true;
    };

    template <>
    struct JobTraits<Checking::Text> {
        using Output = ShownText;
        static constexpr std::array needs{Checking::Snapshot};

        static Result<Output> run(const JobRun<Output>& job, const BoardSnapshot& snapshot) { return JobTraits<board::JobKind::TextSubstitution>::run(job, snapshot); }
    };

    template <>
    struct JobTraits<Checking::SpatialIndex> {
        using Output = board::SpatialIndex;
        static constexpr std::array needs{Checking::Snapshot, Checking::Text};

        static Result<Output> run(const JobRun<Output>& job, const BoardSnapshot& snapshot, const ShownText& shown) {
            return JobTraits<board::JobKind::SpatialIndex>::run(job, snapshot, shown);
        }
    };

    template <>
    struct JobTraits<Checking::Checks> {
        using Output = CheckResult;
        static constexpr std::array needs{Checking::Snapshot, Checking::SpatialIndex};

        static Result<Output> run(const JobRun<Output>& /*job*/, const BoardSnapshot& snapshot, const board::SpatialIndex& index) {
            CheckResult out;
            for (const auto& layer : snapshot.board->layers()) {
                index.forEachPair(layer.name, 0.5, [&](const board::SpatialIndex::Entry&, const board::SpatialIndex::Entry&) { ++out.pairs; });
                const auto entries = index.entries(layer.name);
                for (std::size_t i = 0; i < entries.size(); ++i) {
                    const geo::Box2d grown{entries[i].box.min() - Vector2d{0.5, 0.5}, entries[i].box.max() + Vector2d{0.5, 0.5}};
                    for (std::size_t j = i + 1; j < entries.size(); ++j) {
                        out.expected += overlaps(grown, entries[j].box) ? 1U : 0U;
                    }
                }
            }
            return out;
        }
    };

}  // namespace qicad::detail

TEST_CASE("board jobs: a job needing the spatial index gets it, for the board it is checking") {
    const auto b = board(varied);
    qicad::detail::JobEngine<Checking> engine;
    const qicad::detail::JobTag now{1, 0};
    const auto inputs = std::make_shared<qicad::detail::JobInputs>();
    engine.want(Checking::Checks);
    for (;;) {
        engine.commit(now);
        if (engine.wantsFresh<Checking::Snapshot>()) {
            engine.store<Checking::Snapshot>(now, std::make_shared<const qicad::detail::BoardSnapshot>(qicad::detail::BoardSnapshot{qicad::detail::BoardAccess::copyForJob(b), inputs}));
        }
        engine.startReady();
        if (!engine.pending()) {
            break;
        }
        engine.waitForFinished();
    }
    REQUIRE(!engine.errorOf(Checking::Checks).has_value());
    const auto result = engine.slot<Checking::Checks>().value;
    REQUIRE(result != nullptr);
    CHECK(result->pairs > 0);
    CHECK(result->pairs == result->expected);
}
