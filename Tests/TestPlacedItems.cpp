/// @file
/// Finding a board's items wherever they are, the footprints they are in, copies of them in board
/// coordinates, tracks' centre lines, and the holes drilled.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <numbers>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Footprint.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/SimilarityTransform.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "TestFramework.hpp"

namespace {

    namespace board = qicad::board;
    using qicad::Angled;
    using qicad::Point2d;
    using qicad::Vector2d;
    using qicad::board::FootprintInstanceItem;
    using qicad::board::ItemType;
    using qicad::geo::BRep2d;
    using qicad::geo::SimilarityTransform;

    const qicad::Environment environment;

    qicad::Board parsed(const std::string& body) {
        auto read = qicad::Board::parse(
            "(kicad_pcb (version 20260206)\n"
            "  (layers (0 \"F.Cu\" signal) (4 \"In1.Cu\" signal) (6 \"In2.Cu\" signal) (2 \"B.Cu\" signal) (5 \"F.SilkS\" user))\n"
            "  (net 0 \"\") (net 1 \"GND\")\n" +
            body + ")");
        if (!read) {
            test::fail(__FILE__, __LINE__, "the board does not parse: " + read.error().message);
            return qicad::Board{};
        }
        return std::move(*read);
    }

    bool near(double a, double b, double tolerance = 1e-9) {
        return std::abs(a - b) <= tolerance;
    }

    bool near(const Point2d& a, const Point2d& b, double tolerance = 1e-9) {
        return near(a.x(), b.x(), tolerance) && near(a.y(), b.y(), tolerance);
    }

    double area(const BRep2d& shape) {
        return std::abs(shape.signedArea());
    }

    /// How much of either shape is not in the other.
    double difference(const BRep2d& a, const BRep2d& b) {
        return area(a.subtracted(b)) + area(b.subtracted(a));
    }

    const FootprintInstanceItem& footprintAt(const qicad::Board& b, std::size_t index) {
        return qicad::get<FootprintInstanceItem>(b.items().at(index));
    }

    /// Places the footprint at `index` by `transform`, on `layer`.
    void place(qicad::Board& b, std::size_t index, const SimilarityTransform& transform) {
        FootprintInstanceItem moved = footprintAt(b, index);
        moved.setTransform(transform);
        REQUIRE_OK(b.transaction("Place", [&](auto& m) { return m.replaceItem(b.itemIds()[index], board::Item(board::FootprintInstanceItemPtr(std::move(moved)))); }));
    }

    /// Whether every item of `b` has the parent it should, and how many are inside footprints.
    bool parentsRight(const qicad::Board& b) {
        bool right = true;
        for (const auto& item : b.items()) {
            qicad::visit(
                [&](const auto& value) {
                    using T = std::decay_t<decltype(value)>;
                    if constexpr (std::is_base_of_v<board::ParentedItem, T>) {
                        right = right && value.parent() == nullptr;
                    }
                    if constexpr (std::is_same_v<T, FootprintInstanceItem>) {
                        for (const auto& child : value.footprint.items) {
                            qicad::visit(
                                [&](const auto& inside) {
                                    if constexpr (std::is_base_of_v<board::ParentedItem, std::decay_t<decltype(inside)>>) {
                                        // Reading it too, for the address sanitizer.
                                        right = right && inside.parent() == &value && inside.parent()->footprint.items.size() == value.footprint.items.size();
                                    }
                                },
                                child);
                        }
                    }
                },
                item);
        }
        return right;
    }

    /// Placements: rotated, scaled evenly and unevenly, and all together.
    const std::vector<SimilarityTransform> placements = {
        {Point2d{0, 0}, Angled::degrees(0.0), Vector2d{1, 1}},     {Point2d{30, -7}, Angled::degrees(0.0), Vector2d{1, 1}},
        {Point2d{30, -7}, Angled::degrees(90.0), Vector2d{1, 1}},  {Point2d{30, -7}, Angled::degrees(33.0), Vector2d{1, 1}},
        {Point2d{30, -7}, Angled::degrees(200.0), Vector2d{2, 2}}, {Point2d{30, -7}, Angled::degrees(0.0), Vector2d{2, 0.75}},
        {Point2d{30, -7}, Angled::degrees(270.0), Vector2d{0.5, 3}}, {Point2d{30, -7}, Angled::degrees(-61.0), Vector2d{1.5, 2.5}},
        {Point2d{30, -7}, Angled::degrees(15.0), Vector2d{-1, 2}},  // a negative scale stands as 1
    };

    std::string replaced(std::string text, const std::string& from, const std::string& to) {
        for (std::size_t at = 0; (at = text.find(from, at)) != std::string::npos; at += to.size()) {
            text.replace(at, from.size(), to);
        }
        return text;
    }

    /// The copper of `item` on `layer`, its parts by footprint child.
    std::vector<board::CopperShape> copper(const qicad::Board& b, const board::Item& item, const std::string& layer) {
        auto shapes = b.copperShapes(item, layer, environment);
        if (!shapes) {
            test::fail(__FILE__, __LINE__, "no copper: " + shapes.error().message);
            return {};
        }
        return std::move(*shapes);
    }

    /// `body` in a footprint on the front, and turned over to the back when `back`.
    std::string footprint(const std::string& body, bool back = false) {
        const std::string front = "(footprint \"X\" (layer \"F.Cu\") (at 0 0)\n" + body + ")\n";
        return back ? replaced(front, "F.Cu", "B.Cu") : front;
    }

    /// Compares each child's copper in a placed footprint with its copy in board space, alone.
    void checkPads(const std::string& pads) {
        for (const bool back : {false, true}) {
            qicad::Board b = parsed(footprint(pads, back));
            for (const auto& placement : placements) {
                place(b, 0, placement);
                // The same pads, placed on the board and held in a footprint that does nothing.
                FootprintInstanceItem still(SimilarityTransform{}, back ? "B.Cu" : "F.Cu");
                for (const auto& pad : b.pads()) {
                    still.footprint.items.emplace_back(pad.toBoardSpace());
                }
                const board::Item flat{board::FootprintInstanceItemPtr(std::move(still))};
                for (const std::string layer : {"F.Cu", "In1.Cu", "B.Cu"}) {
                    const auto expected = copper(b, b.items().front(), layer);
                    const auto found = copper(b, flat, layer);
                    CHECK(expected.size() == found.size());
                    for (std::size_t i = 0; i < std::min(expected.size(), found.size()); ++i) {
                        CHECK(expected[i].child == found[i].child);
                        const double apart = difference(expected[i].shape, found[i].shape);
                        if (apart > 1e-6) {
                            test::fail(__FILE__, __LINE__,
                                       "pad " + std::to_string(*expected[i].child) + " on " + layer + " is " + std::to_string(apart) + " mm2 off at " +
                                           std::to_string(placement.angle.degrees()) + " degrees, scale " + std::to_string(placement.scale.x()) + " by " +
                                           std::to_string(placement.scale.y()));
                        }
                    }
                    const auto hole = b.holeShape(b.items().front(), layer);
                    const auto flatHole = b.holeShape(flat, layer);
                    CHECK(hole && flatHole && difference(*hole, *flatHole) < 1e-6);
                }
            }
        }
    }

    const std::string solid = "(stroke (width 0.2) (type solid)) (fill no)";
    const std::string font = "(effects (font (size 1 1) (thickness 0.1)))";

    std::string stroked(const std::string& head, const std::string& rest) {
        return "(" + head + " " + rest + " (layer \"F.Cu\"))\n";
    }

    /// Compares each item's copper in a placed footprint with its board copy's, on the board itself.
    void checkItems(const std::vector<std::string>& bodies) {
        for (const auto& body : bodies) {
            qicad::Board b = parsed(footprint(body));
            REQUIRE(!b.items().empty());
            for (const auto& placement : placements) {
                place(b, 0, placement);
                const auto& child = footprintAt(b, 0).footprint.items.at(0);
                const auto expected = b.copperShape(b.items().front(), "F.Cu", environment);
                REQUIRE_OK(expected);
                std::optional<board::Item> flat;
                qicad::visit(
                    [&](const auto& value) {
                        if constexpr (requires { value.toBoardSpace(); } && std::is_constructible_v<board::Item, std::decay_t<decltype(value)>>) {
                            auto copy = value.toBoardSpace();
                            CHECK(copy.parent() == nullptr);
                            CHECK(copy.toBoardSpace() == copy);
                            flat.emplace(std::move(copy));
                        }
                    },
                    child);
                REQUIRE(flat.has_value());
                const auto found = b.copperShape(*flat, "F.Cu", environment);
                REQUIRE_OK(found);
                CHECK(!expected->loops.empty());
                // An orthogonal dimension not along the board's axes becomes an aligned one, whose extension
                // line to the second point starts elsewhere.
                const bool remade = body.starts_with("(dimension (type orthogonal)") && placement.scale == Vector2d{1, 1} && std::fmod(placement.angle.degrees(), 90.0) != 0.0;
                if (const double apart = difference(*expected, *found); !remade && apart > 1e-5) {
                    test::fail(__FILE__, __LINE__, std::to_string(apart) + " mm2 off at " + std::to_string(placement.angle.degrees()) + " degrees, scale " +
                                                       std::to_string(placement.scale.x()) + " by " + std::to_string(placement.scale.y()) + ": " + body);
                }
            }
        }
    }

}  // namespace

TEST_CASE("placed items: allItems goes into footprints, in board order") {
    const auto b = parsed(
        "(gr_line (start 0 0) (end 1 0) (stroke (width 0.1)) (layer \"F.Cu\"))\n"
        "(footprint \"X\" (layer \"F.Cu\") (at 10 0) (fp_text user \"hi\" (at 0 0) (layer \"F.SilkS\")) (fp_line (start 0 0) (end 2 0) (stroke (width 0.1)) (layer \"F.Cu\"))\n"
        "  (pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\")) (fp_circle (center 0 0) (end 3 0) (stroke (width 0.1)) (layer \"F.Cu\"))\n"
        "  (zone (net 0) (net_name \"\") (layer \"F.Cu\") (hatch edge 0.5) (polygon (pts (xy 0 0) (xy 1 0) (xy 1 1)))))\n"
        "(gr_text \"board\" (at 0 0) (layer \"F.SilkS\"))\n"
        "(segment (start 0 0) (end 1 0) (width 0.1) (layer \"F.Cu\") (net 1))\n"
        "(footprint \"Empty\" (layer \"F.Cu\") (at 20 0))\n"
        "(gr_line (start 0 0) (end 4 0) (stroke (width 0.1)) (layer \"F.Cu\"))");

    std::vector<const FootprintInstanceItem*> parents;
    std::vector<board::ItemReference> references;
    const auto graphics = b.allItems<ItemType::Graphic>();
    for (auto at = graphics.begin(); at != graphics.end(); ++at) {
        parents.push_back(at->parent());
        references.push_back(at.itemReference());
    }
    const auto* x = &footprintAt(b, 1);
    CHECK((parents == std::vector<const FootprintInstanceItem*>{nullptr, x, x, nullptr}));
    CHECK(references.size() == 4 && references[0] == (board::ItemReference{0, {}}) && references[3] == (board::ItemReference{5, {}}));
    CHECK(references.size() == 4 && references[1].item == 1 && references[1].child && references[2].item == 1 && references[1] < references[2]);
    CHECK(graphics.size() == 4);

    // Items only ever on boards, and the board's own text, not the footprint's.
    CHECK(b.allItems<ItemType::Segment>().size() == 1);
    CHECK(b.allItems<ItemType::Text>().size() == 1);
    CHECK(b.allItems<ItemType::FootprintInstance>().size() == 2);
    CHECK(b.allItems<ItemType::Via>().empty());
    // Zones as zones() finds them.
    CHECK(b.allItems<ItemType::Zone>().size() == 1 && &*b.allItems<ItemType::Zone>().begin() == &*b.zones().begin());

    // Several types at once, a footprint before what is in it.
    std::vector<ItemType> types;
    std::size_t inside = 0;
    for (const board::ItemView& item : b.allItems({ItemType::Graphic, ItemType::FootprintInstance, ItemType::Zone})) {
        types.push_back(item.type());
        inside += item.child() ? 1U : 0U;
        CHECK((item.child() == nullptr) == (item.topLevel() != nullptr));
        CHECK((item.getIf<board::ShapeItem>() != nullptr) == (item.type() == ItemType::Graphic));
        CHECK(item.getIf<board::ViaItem>() == nullptr);
        CHECK(item.visit([](const auto& value) { return std::is_same_v<std::decay_t<decltype(value)>, board::ZoneItem>; }) == (item.type() == ItemType::Zone));
    }
    CHECK((types == std::vector{ItemType::Graphic, ItemType::FootprintInstance, ItemType::Graphic, ItemType::Graphic, ItemType::Zone, ItemType::FootprintInstance,
                                ItemType::Graphic}));
    CHECK(inside == 3);
    CHECK(b.allItems(std::vector<ItemType>{}).empty());
    CHECK(qicad::Board{}.allItems({ItemType::Graphic}).empty());
}

TEST_CASE("placed items: parents follow copies, moves and edits") {
    const std::string contents = "(pad \"1\" smd rect (at 1 0) (size 1 1) (layers \"F.Cu\")) (fp_line (start 0 0) (end 2 0) (stroke (width 0.1)) (layer \"F.Cu\"))";
    qicad::Board b = parsed("(footprint \"A\" (layer \"F.Cu\") (at 10 0) " + contents + ")\n(footprint \"B\" (layer \"F.Cu\") (at 20 0) " + contents + ")");
    CHECK(parentsRight(b));

    // A copy has footprints of its own, and outlives what it was made from.
    std::optional<qicad::Board> copied;
    {
        qicad::Board other{b};
        copied.emplace(other);
        CHECK(parentsRight(other));
    }
    CHECK(parentsRight(*copied));
    CHECK(copied->pads().begin()->parent() != b.pads().begin()->parent());
    CHECK(*copied == b);  // the parent is not content
    qicad::Board moved = std::move(*copied);
    copied.reset();
    CHECK(parentsRight(moved));
    b = std::move(moved);
    CHECK(parentsRight(b));

    // Adding until the list has grown, replacing, removing, and each undone and redone.
    for (int i = 0; i < 20; ++i) {
        REQUIRE_OK(b.transaction("Add", [&](auto& m) { m.addItem(b.items().front()); }));
        CHECK(parentsRight(b));
    }
    place(b, 3, {Point2d{5, 5}, Angled::degrees(45.0)});
    CHECK(parentsRight(b));
    REQUIRE_OK(b.transaction("Remove", [&](auto& m) { return m.removeItem(b.itemIds().front()); }));
    CHECK(parentsRight(b));
    REQUIRE_OK(b.transaction("Set", [&](auto& m) { m.setItems({b.items()[4], b.items()[1]}); }));
    CHECK(parentsRight(b));
    while (b.undo()) {
        CHECK(parentsRight(b));
    }
    while (b.redo()) {
        CHECK(parentsRight(b));
    }
    // A transaction that fails is rolled back.
    CHECK(!b.transaction("Fail", [&](auto& m) -> qicad::Result<void> {
        m.setItems({});
        return std::unexpected(qicad::Error{qicad::ErrorCode::InvalidArgument, "no"});
    }));
    CHECK(parentsRight(b));
}

TEST_CASE("placed items: a detached copy has no parent") {
    qicad::Board b = parsed(footprint("(pad \"1\" smd rect (at 1 0) (size 1 1) (layers \"F.Cu\")) (pad \"2\" smd rect (at 2 0) (size 1 1) (layers \"F.Cu\"))"));
    const board::PadItem& held = *b.pads().begin();
    const board::PadItem pad = held;
    CHECK(held.parent() != nullptr);
    CHECK(pad.parent() == nullptr);
    CHECK(pad == held);
    CHECK(pad.parentTransform() == qicad::Matrix3x3d::identity());

    // One footprint held by hand: copied, moved, assigned to, and changed.
    FootprintInstanceItem one = footprintAt(b, 0);
    const auto own = [](const FootprintInstanceItem& footprint) {
        bool all = true;
        for (const auto& item : footprint.footprint.items) {
            if (const auto* found = qicad::getIf<board::PadItem>(&item)) {
                all = all && found->parent() == &footprint;
            }
        }
        return all;
    };
    CHECK(own(one));
    FootprintInstanceItem two = std::move(one);
    CHECK(own(two));
    one = two;
    CHECK(own(one) && own(two));
    std::vector<FootprintInstanceItem> several{one};
    several.push_back(two);  // moves the first
    several.insert(several.begin(), two);
    CHECK(own(several[0]) && own(several[1]) && own(several[2]));
    // Assigning to a child leaves it where it is.
    qicad::get<board::PadItem>(one.footprint.items.back()) = pad;
    CHECK(own(one));
    one.footprint.items.emplace_back(pad);
    one.adoptChildren();
    CHECK(own(one));

    // Content put in a footprint file is on no board.
    const qicad::Footprint file(std::move(two.footprint));
    CHECK(file.pads().begin()->parent() == nullptr);
}

TEST_CASE("placed items: parentTransform is the footprint's placement now") {
    qicad::Board b = parsed(footprint("(pad \"1\" smd rect (at 1 2) (size 1 1) (layers \"F.Cu\"))"));
    for (const auto& placement : placements) {
        place(b, 0, placement);
        const board::PadItem& pad = *b.pads().begin();
        SimilarityTransform drawn = placement;
        drawn.scale = Vector2d{std::abs(placement.scale.x()), placement.scale.y()};
        CHECK(near(qicad::transformPoint(pad.parentTransform(), Point2d{3, 4}), qicad::transformPoint(drawn.matrix(), Point2d{3, 4})));
        CHECK(near(pad.toBoardSpace().position().position, qicad::transformPoint(drawn.matrix(), Point2d{1, 2})));
    }
    b.undo();
    CHECK(near(b.pads().begin()->toBoardSpace().position().position, qicad::transformPoint(placements[placements.size() - 2].matrix(), Point2d{1, 2})));
}

TEST_CASE("placed items: a simple pad's board copy has the same copper") {
    checkPads(
        "(pad \"1\" smd rect (at 0 0 30) (size 2 1) (layers \"F.Cu\"))\n"
        "(pad \"2\" smd circle (at 5 0 20) (size 1.5 1.5) (layers \"F.Cu\"))\n"
        "(pad \"3\" smd oval (at 10 0 45) (size 3 1) (layers \"F.Cu\"))\n"
        "(pad \"4\" smd roundrect (at 15 0 90) (size 3 2) (roundrect_rratio 0.25) (layers \"F.Cu\"))\n"
        "(pad \"5\" smd trapezoid (at 20 0 10) (size 3 2) (rect_delta 0 0.5) (layers \"F.Cu\"))\n"
        "(pad \"6\" smd roundrect (at 25 0 70) (size 3 2) (roundrect_rratio 0.1) (chamfer_ratio 0.3) (chamfer top_left bottom_right) (layers \"F.Cu\"))");
}

TEST_CASE("placed items: a drilled pad's board copy has the same copper and hole") {
    checkPads(
        "(pad \"1\" thru_hole circle (at 0 0 30) (size 2 2) (drill 1) (layers \"*.Cu\"))\n"
        "(pad \"2\" thru_hole oval (at 8 0 20) (size 4 2) (drill oval 3 1 (offset 0.3 0.2)) (layers \"*.Cu\"))\n"
        "(pad \"3\" np_thru_hole circle (at 16 0) (size 1.2 1.2) (drill 1.2) (layers \"*.Cu\"))\n"
        "(pad \"4\" np_thru_hole oval (at 24 0 35) (size 3 1) (drill oval 3 1) (layers \"*.Cu\"))\n"
        "(pad \"5\" thru_hole rect (at 32 0 15) (size 3 2) (drill 1 (offset 0.5 0)) (layers \"*.Cu\"))");
}

TEST_CASE("placed items: a padstack's board copy has the same copper on each layer") {
    checkPads(
        "(pad \"1\" thru_hole roundrect (at 0 0 30) (size 3 2) (roundrect_rratio 0.2) (drill 0.8 (offset 0.1 0)) (layers \"*.Cu\")\n"
        "  (padstack (mode front_inner_back) (layer \"Inner\" (shape circle) (size 1.5 1.5)) (layer \"B.Cu\" (size 2 4) (offset 0.2 0.3))))\n"
        "(pad \"2\" thru_hole circle (at 10 0 20) (size 2 2) (drill 1) (layers \"*.Cu\")\n"
        "  (padstack (mode custom) (layer \"In1.Cu\" (shape rect)) (layer \"B.Cu\" (shape oval) (size 3 2))))");
}

TEST_CASE("placed items: a custom pad's board copy has the same copper") {
    checkPads(
        "(pad \"1\" smd custom (at 0 0 25) (size 1 1) (layers \"F.Cu\") (options (clearance outline) (anchor circle)) (primitives\n"
        "  (gr_line (start 0 0) (end 2 1) (width 0.2)) (gr_rect (start 1 -1) (end 2 -0.25) (width 0.1) (fill yes))\n"
        "  (gr_poly (pts (xy -1 0) (xy -2 1) (xy -2 -1)) (width 0.1) (fill yes))))\n"
        "(pad \"2\" smd custom (at 10 0) (size 1 2) (layers \"F.Cu\") (options (clearance outline) (anchor rect)) (primitives\n"
        "  (gr_circle (center 2 0) (end 2.5 0) (width 0.1) (fill yes)) (gr_arc (start 0 2) (mid 1 3) (end 2 2) (width 0.2))))");
}

TEST_CASE("placed items: straight shapes' board copies draw the same copper") {
    checkItems({
        stroked("fp_line", "(start 1 1) (end 4 2) (stroke (width 0.2) (type dash))"),
        stroked("fp_rect", "(start 1 1) (end 4 3) (stroke (width 0.2) (type dash)) (fill no)"),
        stroked("fp_rect", "(start 1 1) (end 4 3) (stroke (width 0.1) (type solid)) (fill hatch)"),
        stroked("fp_rect", "(start 1 1) (end 4 3) (radius 0.5) " + solid),
        stroked("fp_poly", "(pts (xy 0 0) (xy 3 1) (xy 1 3)) (stroke (width 0.2) (type solid)) (fill yes)"),
    });
}

TEST_CASE("placed items: circles' board copies draw the same copper") {
    checkItems({stroked("fp_circle", "(center 1 1) (end 3 2) " + solid)});
}

TEST_CASE("placed items: filled circles' board copies draw the same copper") {
    checkItems({stroked("fp_circle", "(center 1 1) (end 3 2) (stroke (width 0.2) (type solid)) (fill yes)")});
}

TEST_CASE("placed items: arcs' and curves' board copies draw the same copper") {
    checkItems({
        stroked("fp_arc", "(start 3 0) (mid 2 2) (end 0 3) (stroke (width 0.2) (type solid))"),
        stroked("fp_curve", "(pts (xy 0 0) (xy 2 2) (xy 3 2) (xy 5 0)) (stroke (width 0.2) (type solid))"),
    });
}

TEST_CASE("placed items: text boxes' board copies draw the same copper") {
    checkItems({
        "(fp_text_box \"\" (start 1 1) (end 5 3) (stroke (width 0.2)) (layer \"F.Cu\") " + font + ")",
        "(fp_text_box \"box\" (start 0 0) (end -5 10) (angle 90) (stroke (width 0.2)) (layer \"F.Cu\") " + font + ")",
    });
}

TEST_CASE("placed items: tables' board copies draw the same copper") {
    checkItems({
        "(table (column_count 1) (layer \"F.Cu\") (border (external yes) (header no) (stroke (width 0.2))) (separators (rows no) (cols no)) (column_widths 10)"
        " (row_heights 5) (cells (table_cell \"cell\" (start 1 1) (end 11 6) (span 1 1) (layer \"F.Cu\") " + font + ")))",
    });
}

TEST_CASE("placed items: a barcode's board copy draws the same copper") {
    checkItems({
        "(barcode (at 1 1 30) (layer \"F.Cu\") (size 10.1 5) (text \"AIM1234\") (text_height 1) (type code128) (hide yes) (knockout no))",
    });
}

TEST_CASE("placed items: dimensions' board copies draw the same copper") {
    const std::string style = "(style (thickness 0.2) (arrow_length 1) (text_position_mode 2) (extension_offset 0.5) (extension_height 0.5) (keep_text_aligned no))";
    checkItems({
        "(dimension (type aligned) (layer \"F.Cu\") (pts (xy 0 0) (xy 5 1)) (height 2) " + style + ")",
        "(dimension (type orthogonal) (layer \"F.Cu\") (pts (xy 0 0) (xy 5 1)) (height 2) (orientation 0) " + style + ")",
        "(dimension (type orthogonal) (layer \"F.Cu\") (pts (xy 5 1) (xy 0 0)) (height 2) (orientation 1) " + style + ")",
    });
}

TEST_CASE("placed items: shapes stay what they can, and become what they must") {
    qicad::Board b = parsed(footprint(
        "(fp_circle (center 1 1) (end 2 1) (stroke (width 0.1)) (layer \"F.Cu\")) (fp_rect (start 0 0) (end 2 1) (stroke (width 0.1)) (layer \"F.Cu\"))\n"
        "(fp_arc (start 1 0) (mid 0 1) (end -1 0) (stroke (width 0.1)) (layer \"F.Cu\"))\n"
        "(zone (net 0) (net_name \"\") (layer \"F.Cu\") (hatch edge 0.5) (polygon (pts (xy 0 0) (xy 2 0) (xy 2 1) (xy 0 1))))\n"
        "(point (at 1 1) (size 1) (layer \"F.Cu\"))"));
    const auto shapes = [&] {
        std::vector<board::ShapeItem> out;
        for (const auto& graphic : b.allItems<ItemType::Graphic>()) {
            out.push_back(graphic.toBoardSpace());
        }
        REQUIRE(out.size() == 3);
        return out;
    };
    place(b, 0, {Point2d{10, 0}, Angled::degrees(30.0), Vector2d{2, 2}});
    auto found = shapes();
    CHECK(std::holds_alternative<qicad::geo::Circle2d>(found[0].shape));
    CHECK(std::holds_alternative<qicad::geo::Box2d>(found[1].shape));
    CHECK(std::holds_alternative<qicad::geo::Arc2d>(found[2].shape));
    CHECK(near(*found[0].stroke->width, 0.2));

    // A rectangle turned a right angle in the stretched footprint would still be one; here it is square to it.
    place(b, 0, {Point2d{10, 0}, Angled::degrees(30.0), Vector2d{2, 3}});
    found = shapes();
    const auto* ellipse = std::get_if<qicad::geo::Ellipse2d>(&found[0].shape);
    REQUIRE(ellipse != nullptr);
    CHECK(near(ellipse->radii.x(), 3.0) && near(ellipse->radii.y(), 2.0));
    CHECK(std::holds_alternative<qicad::geo::Box2d>(found[1].shape));
    CHECK(std::holds_alternative<qicad::geo::EllipseArc2d>(found[2].shape));

    // A zone's outline is stretched, though its own fill stays the board's.
    const board::ZoneItem zone = b.allItems<ItemType::Zone>().begin()->toBoardSpace();
    REQUIRE(zone.polygons.size() == 1);
    CHECK(near(area(zone.polygons[0].shape), 2.0 * 1.0 * 6.0));
    const auto box = zone.boundingBox(environment);
    const auto whole = b.allItems<ItemType::Zone>().begin()->boundingBox(environment);
    CHECK(box && whole && box->size().x() > whole->size().x());
    const board::ReferencePointItem point = b.allItems<ItemType::ReferencePoint>().begin()->toBoardSpace();
    CHECK(near(point.position().position, qicad::transformPoint(footprintAt(b, 0).transform().matrix(), Point2d{1, 1})));
    CHECK(point.size == std::optional(1.0));
}

TEST_CASE("placed items: board space changes nothing already in it") {
    const auto read = qicad::Board::read(std::string(QICAD_TEST_DATA_DIR) + "/full.kicad_pcb");
    REQUIRE_OK(read);
    CHECK(parentsRight(*read));
    std::size_t children = 0;
    std::size_t tops = 0;
    const auto check = [&](const auto& value) {
        if constexpr (requires { value.toBoardSpace(); }) {
            const auto once = value.toBoardSpace();
            CHECK(once.parent() == nullptr);
            CHECK(once.toBoardSpace() == once);
            if (value.parent()) {
                ++children;
            } else {
                ++tops;
                CHECK(once == value);
            }
        }
    };
    for (const auto& item : read->items()) {
        qicad::visit(check, item);
        if (const auto* footprint = qicad::getIf<FootprintInstanceItem>(&item)) {
            for (const auto& child : footprint->footprint.items) {
                qicad::visit(check, child);
            }
        }
    }
    CHECK(children > 0 && tops > 0);
}

TEST_CASE("placed items: tracks that meet have equal ends, flattened or not") {
    // Places whose differences are not exact in binary: a run of segments and arcs, end to end, through each.
    std::string body;
    std::vector<Point2d> places;
    const auto at = [](const Point2d& p) { return std::to_string(p.x()) + " " + std::to_string(p.y()); };
    const auto onGrid = [](double value) { return std::stod(std::to_string(value)); };
    for (int i = 0; i < 400; ++i) {
        places.push_back({onGrid(100.1 + 13.7 * std::sin(i * 1.3) + i * 0.317), onGrid(-57.3 + 21.9 * std::cos(i * 0.7))});
    }
    for (std::size_t i = 0; i + 1 < places.size(); ++i) {
        const Point2d& a = places[i];
        const Point2d& b = places[i + 1];
        if (i % 2 == 0) {
            body += "(segment (start " + at(a) + ") (end " + at(b) + ") (width 0.2) (layer \"F.Cu\") (net 1))\n";
        } else {
            const Point2d middle = (a + b) / 2.0 + Vector2d{a.y() - b.y(), b.x() - a.x()} * 0.2;
            body += "(arc (start " + at(a) + ") (mid " + at({onGrid(middle.x()), onGrid(middle.y())}) + ") (end " + at(b) + ") (width 0.2) (layer \"F.Cu\") (net 1))\n";
        }
        body += "(via (at " + at(a) + ") (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net 1))\n";
    }
    const auto b = parsed(body);
    std::size_t track = 0;
    const auto check = [&](const auto& item) {
        // Exactly the file's points, and so the vias'.
        CHECK(item.startPoint() == places[track]);
        CHECK(item.endPoint() == places[track + 1]);
        const BRep2d line = item.centreline();
        REQUIRE(line.loops.size() == 1 && line.loops[0].edges.size() == 1);
        const auto& edge = line.loops[0].edges[0];
        CHECK(near(BRep2d::startPoint(edge), places[track]));
        CHECK(near(BRep2d::endPoint(edge), places[track + 1]));
        const BRep2d flat = line.flattened(0.01);
        REQUIRE(flat.loops.size() == 1 && !flat.loops[0].edges.empty());
        CHECK(BRep2d::startPoint(flat.loops[0].edges.front()) == BRep2d::startPoint(edge));
        CHECK(BRep2d::endPoint(flat.loops[0].edges.back()) == BRep2d::endPoint(edge));
        ++track;
    };
    for (const auto& item : b.items({ItemType::Segment, ItemType::TrackArc})) {
        if (const auto* segment = qicad::getIf<board::SegmentItem>(&item)) {
            check(*segment);
            CHECK(std::holds_alternative<qicad::geo::Line2d>(segment->centreline().loops[0].edges[0]));
            CHECK(BRep2d::endPoint(segment->centreline().loops[0].edges[0]) == segment->endPoint());
        } else {
            const auto& arc = qicad::get<board::TrackArcItem>(item);
            check(arc);
            CHECK(std::holds_alternative<qicad::geo::Arc2d>(arc.centreline().loops[0].edges[0]));
            CHECK(arc.centreline().flattened(0.001).loops[0].edges.size() > 1);
        }
    }
    CHECK(track + 1 == places.size());
    // A turned track, as an editor may hold one.
    board::SegmentItem turned(qicad::geo::RigidTransform{Point2d{1, 1}, Angled::degrees(90.0)});
    turned.end = Vector2d{2, 0};
    CHECK((turned.endPoint() == Point2d{1, -1}));
}

TEST_CASE("placed items: drilled holes are holeShape()'s, with their layers") {
    qicad::Board b = parsed(
        "(via (at 1 1) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net 1))\n"
        "(via blind (at 2 1) (size 0.6) (drill 0.3) (layers \"In1.Cu\" \"F.Cu\") (net 1))\n"
        "(via buried (at 3 1) (size 0.6) (drill 0.25) (layers \"In1.Cu\" \"In2.Cu\") (net 0))\n"
        "(via micro (at 4 1) (size 0.3) (drill 0.1) (layers \"In2.Cu\" \"B.Cu\") (net 1))\n"
        "(via (at 5 1) (size 0.6) (drill 0) (layers \"F.Cu\" \"B.Cu\") (net 1))\n" +  // no drill
        footprint("(pad \"1\" thru_hole circle (at 1 0) (size 2 2) (drill 1 (offset 0.2 0)) (layers \"*.Cu\") (net \"GND\"))\n"
                  "(pad \"2\" np_thru_hole oval (at 8 0 20) (size 4 2) (drill oval 3 1) (layers \"*.Cu\"))\n"
                  "(pad \"3\" smd rect (at 4 0) (size 1 1) (layers \"F.Cu\"))"));
    const std::size_t last = b.items().size() - 1;
    const auto holes = b.drilledHoles();
    REQUIRE(holes.size() == 6);
    const auto layers = [&](std::size_t i) { return holes[i].startLayer + " " + holes[i].endLayer; };
    CHECK(layers(0) == "F.Cu B.Cu");
    CHECK(layers(1) == "F.Cu In1.Cu");  // from the front, however the file has it
    CHECK(layers(2) == "In1.Cu In2.Cu");
    CHECK(layers(3) == "In2.Cu B.Cu");
    CHECK(layers(4) == "F.Cu B.Cu" && layers(5) == "F.Cu B.Cu");
    CHECK(holes[0].plated && holes[4].plated && !holes[5].plated);
    CHECK(holes[0].net == b.items<ItemType::Via>().begin()->net);
    CHECK(holes[4].net == b.pads().begin()->net && holes[4].net.has_value());
    CHECK(holes[0].reference == (board::ItemReference{0, {}}) && holes[4].reference.item == last && holes[4].reference.child.has_value());

    const std::vector<std::string> stack = {"F.Cu", "In1.Cu", "In2.Cu", "B.Cu"};
    for (const auto& placement : placements) {
        place(b, last, placement);
        const auto placed = b.drilledHoles();
        for (std::size_t l = 0; l < stack.size(); ++l) {
            for (std::size_t i = 0; i < b.items().size(); ++i) {
                // The item's holes on this layer, drawn from what drilledHoles() says of them.
                std::vector<BRep2d> drawn;
                for (const auto& hole : placed) {
                    const auto position = [&](const std::string& name) { return static_cast<std::size_t>(std::ranges::find(stack, name) - stack.begin()); };
                    if (hole.reference.item != i || l < position(hole.startLayer) || l > position(hole.endLayer)) {
                        continue;
                    }
                    const Vector2d half = hole.size / 2.0;
                    const qicad::geo::RoundBox2d slot{{half * -1.0, half}, std::min(half.x(), half.y())};
                    drawn.push_back(slot.brep().transformed(qicad::geo::RigidTransform(hole.centre, hole.angle).matrix()));
                }
                const auto expected = b.holeShape(b.items()[i], stack[l]);
                REQUIRE_OK(expected);
                CHECK(difference(*expected, BRep2d::united(drawn)) < 1e-6);
            }
        }
    }
}

TEST_CASE("placed items: footprints by reference, and their pads by number and function") {
    const auto named = [](const std::string& reference, const std::string& layer, const std::string& at, const std::string& more) {
        return "(footprint \"X\" (layer \"" + layer + "\") (at " + at + ") (property \"Reference\" \"" + reference + "\" (at 0 0) (layer \"F.SilkS\"))\n" + more + ")\n";
    };
    const auto pad = [](const std::string& number, const std::string& at, const std::string& function, const std::string& layer) {
        return "(pad \"" + number + "\" smd rect (at " + at + ") (size 1 0.5) (layers \"" + layer + "\")" +
               (function.empty() ? "" : " (pinfunction \"" + function + "\")") + ")\n";
    };
    const qicad::Board b = parsed(
        named("U1", "F.Cu", "0 0", pad("1", "1 0", "GND", "F.Cu") + pad("EP", "2 0", "GND", "F.Cu") + pad("EP", "3 0", "", "F.Cu") + pad("", "4 0", "", "F.Cu") +
                                       pad("2", "5 0", "1", "F.Cu")) +
        named("J1", "B.Cu", "10 20 90", pad("A", "3 1 90", "D+", "B.Cu")) + named("U1", "F.Cu", "30 0", "") + named("", "F.Cu", "40 0", "") +
        named("${PREFIX}7", "F.Cu", "50 0",
              "(property \"PREFIX\" \"R\" (at 0 0) (layer \"F.SilkS\"))\n(variant (name \"Lite\") (field (name \"PREFIX\") (value \"C\")))\n"));
    using Footprints = std::vector<const FootprintInstanceItem*>;

    // Every one sharing a reference, in order, and exactly matched.
    CHECK((b.footprints("U1", environment) == Footprints{&footprintAt(b, 0), &footprintAt(b, 2)}));
    CHECK((b.footprints("J1", environment) == Footprints{&footprintAt(b, 1)}));
    CHECK(b.footprints("u1", environment).empty());
    CHECK(b.footprints("U", environment).empty());
    CHECK(b.footprints("", environment).empty());

    // As reference() shows them.
    qicad::Environment shown = environment.forBoard(b, "");
    CHECK((b.footprints("R7", shown) == Footprints{&footprintAt(b, 4)}));
    CHECK(b.footprints("${PREFIX}7", shown).empty());
    shown.variant = "Lite";
    CHECK((b.footprints("C7", shown) == Footprints{&footprintAt(b, 4)}));
    CHECK(b.footprints("R7", shown).empty());

    const FootprintInstanceItem& u1 = footprintAt(b, 0);
    const auto xs = [](const std::vector<const board::PadItem*>& pads) {
        std::vector<double> out;
        for (const auto* found : pads) {
            out.push_back(found->position().position.x());
        }
        return out;
    };
    CHECK((xs(u1.pads("1")) == std::vector<double>{1}));
    CHECK((xs(u1.pads("EP")) == std::vector<double>{2, 3}));
    CHECK((xs(u1.padsWithFunction("GND")) == std::vector<double>{1, 2}));
    CHECK((xs(u1.padsWithFunction("1")) == std::vector<double>{5}));  // another pad's number
    CHECK(u1.pads("GND").empty() && u1.pads("ep").empty() && u1.pads("").empty());
    CHECK(u1.padsWithFunction("EP").empty() && u1.padsWithFunction("").empty());

    // On a turned footprint on the back, a pad found is where its copper is.
    const FootprintInstanceItem& j1 = footprintAt(b, 1);
    const auto found = j1.pads("A");
    REQUIRE(found.size() == 1);
    CHECK(found == j1.padsWithFunction("D+"));
    CHECK(found[0]->parent() == &j1);
    const board::PadItem placed = found[0]->toBoardSpace();
    const auto shapes = copper(b, b.items()[1], "B.Cu");
    REQUIRE(shapes.size() == 1);
    const auto box = shapes[0].shape.boundingBox();
    CHECK(near(placed.position().position, (box.min() + box.max()) / 2.0));
    CHECK(near(placed.position().position, Point2d{11, 17}));
}
