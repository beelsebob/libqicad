/// @file
/// Choosing and changing items other than placed symbols and footprints:
/// Schematic::modifyItems() and Board::modifyItems() on wires, junctions,
/// labels, graphics, tracks and groups, `@type`, and the rule that a predicate
/// reading an attribute an item lacks does not choose it.
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <numbers>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Board/ItemModification.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/ItemModification.hpp"
#include "QiCad/Schematic/Items.hpp"
#include "TestFramework.hpp"

namespace fs = std::filesystem;

namespace {

    bool near(double a, double b) {
        return std::abs(a - b) < 1e-9;
    }

    std::string uuid(int n) {
        char text[64];
        std::snprintf(text, sizeof text, "b0000000-0000-4000-8000-%012d", n);
        return text;
    }

    // --- schematics ------------------------------------------------------------------

    std::string schematicText(const std::string& body) {
        return "(kicad_sch (version 20250114) (generator test) (uuid \"" + uuid(1) + "\") (paper \"A4\") (lib_symbols)\n" + body + "\n)";
    }

    std::string wire(double x1, double y1, double x2, double y2, int id, double width = 0) {
        return std::format("(wire (pts (xy {} {}) (xy {} {})) (stroke (width {}) (type default)) (uuid \"{}\"))\n", x1, y1, x2, y2, width, uuid(id));
    }

    std::string junction(double x, double y, int id) {
        return std::format("(junction (at {} {}) (diameter 0) (color 0 0 0 0) (uuid \"{}\"))\n", x, y, uuid(id));
    }

    std::string label(const std::string& text, double x, double y, int id) {
        return std::format("(label \"{}\" (at {} {} 0) (effects (font (size 1.27 1.27)) (justify left bottom)) (uuid \"{}\"))\n", text, x, y, uuid(id));
    }

    qicad::Schematic schematic(const std::string& body) {
        auto parsed = qicad::Schematic::parse(schematicText(body));
        REQUIRE_OK(parsed);
        return std::move(*parsed);
    }

    qicad::Result<qicad::schematic::ItemModificationReport> modified(qicad::Schematic& document, const std::string& predicate, const std::string& transform,
                                                                     const qicad::Environment& environment = {}) {
        auto test = qicad::schematic::parseItemPredicate(predicate);
        REQUIRE_OK(test);
        auto change = qicad::schematic::parseItemTransform(transform);
        REQUIRE_OK(change);
        return document.modifyItems(environment, *test, *change);
    }

    template <class T>
    std::vector<const T*> all(const auto& document) {
        std::vector<const T*> out;
        for (const auto& item : document.items()) {
            if (const auto* each = qicad::getIf<T>(&item)) {
                out.push_back(each);
            }
        }
        return out;
    }

    qicad::Point2d pointOf(const qicad::schematic::WireItem& wire, std::size_t index) {
        std::size_t seen = 0;
        for (const auto& element : wire.points) {
            if (const auto* point = qicad::getIf<qicad::Point2d>(&element)) {
                if (seen++ == index) {
                    return *point;
                }
            }
        }
        CHECK(false);  // the wire has too few points
        return {};
    }

    // --- boards ----------------------------------------------------------------------

    std::string boardText(const std::string& body) {
        return "(kicad_pcb (version 20260206) (generator \"test\") (net 1 \"GND\") (net 2 \"VCC\")\n" + body + "\n)";
    }

    qicad::Board board(const std::string& body) {
        auto parsed = qicad::Board::parse(boardText(body));
        REQUIRE_OK(parsed);
        return std::move(*parsed);
    }

    qicad::Result<qicad::board::ItemModificationReport> modified(qicad::Board& document, const std::string& predicate, const std::string& transform) {
        auto test = qicad::board::parseItemPredicate(predicate);
        REQUIRE_OK(test);
        auto change = qicad::board::parseItemTransform(transform);
        REQUIRE_OK(change);
        return document.modifyItems({}, *test, *change);
    }

    const std::string tracks = "(segment (start 0 0) (end 10 0) (width 0.2) (layer \"F.Cu\") (net \"GND\") (uuid \"" + uuid(11) +
                               "\"))\n"
                               "(segment (start 0 5) (end 0 15) (width 0.25) (layer \"F.Cu\") (net \"VCC\") (uuid \"" +
                               uuid(12) +
                               "\"))\n"
                               "(via (at 10 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (net \"GND\") (uuid \"" +
                               uuid(13) +
                               "\"))\n"
                               "(gr_circle (center 20 20) (end 23 20) (stroke (width 0.1) (type solid)) (layer \"Edge.Cuts\") (uuid \"" +
                               uuid(14) +
                               "\"))\n"
                               "(gr_line (start 30 30) (end 33 34) (stroke (width 0.1) (type solid)) (layer \"F.SilkS\") (uuid \"" +
                               uuid(15) + "\"))\n";

}  // namespace

TEST_CASE("item modification: @type names each type, and the languages hold every type's attributes") {
    CHECK(qicad::schematic::itemTypeName(qicad::schematic::ItemType::Wire) == "Wire");
    CHECK(qicad::board::itemTypeName(qicad::board::ItemType::Via) == "Via");
    const auto& schematicItems = qicad::schematic::itemLanguage();
    CHECK(schematicItems.attribute("type").has_value());
    CHECK(schematicItems.attribute("diameter").has_value());
    CHECK(schematicItems.attribute("symbol").has_value());
    const auto& boardItems = qicad::board::itemLanguage();
    CHECK(boardItems.attribute("drill").has_value());
    CHECK(boardItems.attribute("footprint").has_value());
    // A type's own language has only its attributes.
    CHECK(!qicad::schematic::itemLanguage(qicad::schematic::ItemType::Wire).attribute("diameter").has_value());
    CHECK(!qicad::board::itemLanguage(qicad::board::ItemType::Segment).attribute("drill").has_value());
}

TEST_CASE("Schematic::modifyItems changes wires, junctions and labels by @type") {
    qicad::Schematic document = schematic(wire(0, 0, 10, 0, 10) + wire(10, 0, 10, 10, 11) + junction(10, 0, 12) + label("A", 0, 0, 13));
    const auto widened = modified(document, "@type == 'Wire'", "@lineWidth = 0.3");
    REQUIRE_OK(widened);
    CHECK_EQ(widened->matched, std::size_t{2});
    CHECK_EQ(widened->changed, std::size_t{2});
    REQUIRE(widened->changes.size() == 2);
    CHECK_EQ(widened->changes[0].type, std::string("Wire"));
    CHECK_EQ(widened->changes[0].field, std::string("@lineWidth"));
    CHECK(widened->changes[0].after == std::optional<std::string>("0.3"));
    for (const auto* each : all<qicad::schematic::WireItem>(document)) {
        REQUIRE(each->stroke.has_value());
        CHECK(near(each->stroke->width.value_or(0), 0.3));
    }
    CHECK_EQ(document.undoName().value_or(""), std::string("Modify items"));

    // A wire made longer along its own direction, from its start.
    const auto longer = modified(document, "@type == 'Wire' && @startY == 0 && @endY == 0", "@length = 20");
    REQUIRE_OK(longer);
    CHECK_EQ(longer->matched, std::size_t{1});
    const auto wires = all<qicad::schematic::WireItem>(document);
    CHECK(near(pointOf(*wires[0], 1).x(), 20));
    CHECK(near(pointOf(*wires[0], 1).y(), 0));

    // Labels: their text is @text.
    const auto relabelled = modified(document, "@type == 'Text' && @text == 'A'", "@text = 'B'");
    REQUIRE_OK(relabelled);
    CHECK_EQ(relabelled->matched, std::size_t{1});
    CHECK_EQ(all<qicad::schematic::TextItem>(document).at(0)->text.text, std::string("B"));
}

TEST_CASE("Schematic::modifyItems leaves out items lacking an attribute the predicate reads") {
    qicad::Schematic document = schematic(wire(0, 0, 10, 0, 10) + junction(10, 0, 12) + label("A", 0, 0, 13));
    // Only a junction has a diameter, so only it is chosen.
    const auto sized = modified(document, "@diameter == 0", "@diameter = 1");
    REQUIRE_OK(sized);
    CHECK_EQ(sized->matched, std::size_t{1});
    CHECK(near(all<qicad::schematic::JunctionItem>(document).at(0)->diameter.value_or(0), 1));
    // A transform setting an attribute an item chosen lacks fails, naming it.
    const auto lacking = modified(document, "@type == 'Wire' || @type == 'Junction'", "@diameter = 2");
    REQUIRE(!lacking);
    CHECK(lacking.error().message.find("@diameter") != std::string::npos);
    CHECK(near(all<qicad::schematic::JunctionItem>(document).at(0)->diameter.value_or(0), 1));
    // Setting a field where the item has none but has an attribute of that
    // name points at the attribute, and the item is named by its UUID.
    const auto field = modified(document, "@type == 'Junction'", "diameter = 2");
    REQUIRE(!field);
    CHECK(field.error().message.find("Junction " + uuid(12) + " on /") != std::string::npos);
    CHECK(field.error().message.find("has no fields (its attribute is written @diameter") != std::string::npos);
}

TEST_CASE("Board::modifyItems changes tracks, vias and graphics by @type") {
    qicad::Board document = board(tracks);
    const auto widened = modified(document, "@type == 'Segment' && @net == 'GND'", "@lineWidth = 0.5");
    REQUIRE_OK(widened);
    CHECK_EQ(widened->matched, std::size_t{1});
    REQUIRE(widened->changes.size() == 1);
    CHECK_EQ(widened->changes[0].type, std::string("Segment"));
    CHECK_EQ(widened->changes[0].name, std::string("GND"));
    CHECK(widened->changes[0].before == std::optional<std::string>("0.2"));
    CHECK(widened->changes[0].after == std::optional<std::string>("0.5"));
    const auto segments = all<qicad::board::SegmentItem>(document);
    CHECK(near(segments[0]->width.value_or(0), 0.5));
    CHECK(near(segments[1]->width.value_or(0), 0.25));
    CHECK_EQ(document.undoName().value_or(""), std::string("Modify items"));

    const auto drilled = modified(document, "@type == 'Via'", "[@drill = 0.4, @diameter = 0.8]");
    REQUIRE_OK(drilled);
    const auto via = all<qicad::board::ViaItem>(document).at(0);
    CHECK(near(via->drill.value_or(0), 0.4));
    CHECK(near(via->size.value_or(0), 0.8));

    // A line's end moves to make it 10 long, along its own direction.
    const auto line = modified(document, "@type == 'Graphic' && @shape == 'line'", "@length = 10");
    REQUIRE_OK(line);
    CHECK_EQ(line->matched, std::size_t{1});
    const auto longer = modified(document, "@type == 'Graphic' && @shape == 'line'", "@length = @length");
    REQUIRE_OK(longer);
    CHECK_EQ(longer->changed, std::size_t{0});
    const auto check = qicad::board::parseItemPredicate("@length > 9.999999 && @length < 10.000001 && @endX > 35.99 && @endX < 36.01");
    REQUIRE_OK(check);
    const auto again = document.modifyItems({}, *check, *qicad::board::parseItemTransform("@locked = @locked"));
    REQUIRE_OK(again);
    CHECK_EQ(again->matched, std::size_t{1});
}

TEST_CASE("Board::modifyItems leaves out items lacking an attribute the predicate reads") {
    qicad::Board document = board(tracks);
    // The circle has a radius; the line, the tracks and the via have none.
    const auto round = modified(document, "@radius > 0", "@radius = 5");
    REQUIRE_OK(round);
    CHECK_EQ(round->matched, std::size_t{1});
    CHECK_EQ(round->changes.at(0).type, std::string("Graphic"));
    CHECK_EQ(round->changes.at(0).field, std::string("@radius"));
    CHECK(round->changes.at(0).after == std::optional<std::string>("5"));
    // Setting what a chosen item lacks fails, and nothing changes.
    const auto lacking = modified(document, "@type == 'Via' || @type == 'Segment'", "@drill = 0.2");
    REQUIRE(!lacking);
    CHECK(lacking.error().message.find("@drill") != std::string::npos);
    CHECK(near(all<qicad::board::ViaItem>(document).at(0)->drill.value_or(0), 0.3));
}

TEST_CASE("Board::modifyItems moves a group's members with it") {
    qicad::Board document = board(tracks + "(group \"G\" (uuid \"" + uuid(20) + "\") (members \"" + uuid(11) + "\" \"" + uuid(13) + "\"))\n");
    const auto moved = modified(document, "@type == 'Group'", "@centreX = @centreX + 5");
    REQUIRE_OK(moved);
    CHECK_EQ(moved->matched, std::size_t{1});
    CHECK_EQ(moved->changed, std::size_t{1});
    const auto segments = all<qicad::board::SegmentItem>(document);
    CHECK(near(segments[0]->position().position.x(), 5));
    CHECK(near(segments[1]->position().position.x(), 0));  // not a member
    CHECK(near(all<qicad::board::ViaItem>(document).at(0)->position().position.x(), 15));
    // One step undoes it all.
    REQUIRE(document.undo());
    CHECK(near(all<qicad::board::SegmentItem>(document)[0]->position().position.x(), 0));
}

// --- graphics: attributes worked out from the shape --------------------------------

namespace {

    /// The number attribute `name` of the board item with UUID `id`.
    double boardNumber(const qicad::Board& document, int id, const std::string& name) {
        for (const auto& item : document.items()) {
            const qicad::board::ItemUse use(item);
            const auto own = use.attribute("uuid");
            if (own && *own == qicad::modification::Value(uuid(id))) {
                const auto value = use.attribute(name);
                REQUIRE_OK(value);
                const auto* number = std::get_if<qicad::modification::Number>(&*value);
                REQUIRE(number != nullptr);
                return number->value;
            }
        }
        CHECK(false);  // no such item
        return 0;
    }

    /// Sets the attributes `transform` gives on the board item with UUID `id`.
    void change(qicad::Board& document, int id, const std::string& transform) {
        const auto done = modified(document, "@uuid == '" + uuid(id) + "'", transform);
        REQUIRE_OK(done);
        CHECK_EQ(done->matched, std::size_t{1});
    }

    std::string stroke() {
        return "(stroke (width 0.1) (type solid)) (layer \"F.SilkS\")";
    }

    std::string withUuid(const std::string& form, int id) {
        return form.substr(0, form.size() - 1) + " (uuid \"" + uuid(id) + "\"))\n";
    }

}  // namespace

TEST_CASE("graphics: a rectangle's centre, width and height are worked out from its corners") {
    // Drawn from its right, lower corner to its left, upper one.
    qicad::Board document = board(withUuid("(gr_rect (start 10 10) (end 0 4) " + stroke() + ")", 1));
    CHECK(near(boardNumber(document, 1, "centreX"), 5));
    CHECK(near(boardNumber(document, 1, "centreY"), 7));
    CHECK(near(boardNumber(document, 1, "width"), 10));
    CHECK(near(boardNumber(document, 1, "height"), 6));
    // Moving the centre moves both corners by as much.
    change(document, 1, "[@centreX = 15, @centreY = 0]");
    CHECK(near(boardNumber(document, 1, "startX"), 20));
    CHECK(near(boardNumber(document, 1, "endX"), 10));
    CHECK(near(boardNumber(document, 1, "startY"), 3));
    CHECK(near(boardNumber(document, 1, "endY"), -3));
    // A size stretches it from its least corner, which stays.
    change(document, 1, "[@width = 20, @height = 3]");
    CHECK(near(boardNumber(document, 1, "startX"), 30));
    CHECK(near(boardNumber(document, 1, "endX"), 10));
    CHECK(near(boardNumber(document, 1, "startY"), 0));
    CHECK(near(boardNumber(document, 1, "endY"), -3));
    CHECK(near(boardNumber(document, 1, "width"), 20));
    CHECK(near(boardNumber(document, 1, "centreX"), 20));
}

TEST_CASE("graphics: a circle's box, from its centre and radius") {
    qicad::Board document = board(withUuid("(gr_circle (center 5 5) (end 7 5) " + stroke() + ")", 1));
    CHECK(near(boardNumber(document, 1, "width"), 4));
    CHECK(near(boardNumber(document, 1, "height"), 4));
    CHECK(near(boardNumber(document, 1, "radius"), 2));
    // Its size is twice its radius, its least corner staying.
    change(document, 1, "@width = 10");
    CHECK(near(boardNumber(document, 1, "radius"), 5));
    CHECK(near(boardNumber(document, 1, "centreX"), 8));
    CHECK(near(boardNumber(document, 1, "centreY"), 8));
    change(document, 1, "@centreX = 0");
    CHECK(near(boardNumber(document, 1, "centreX"), 0));
    CHECK(near(boardNumber(document, 1, "radius"), 5));
}

TEST_CASE("graphics: a line's centre, size and length") {
    qicad::Board document = board(withUuid("(gr_line (start 0 0) (end 3 4) " + stroke() + ")", 1) +
                                  withUuid("(gr_line (start 0 0) (end 5 0) " + stroke() + ")", 2));
    CHECK(near(boardNumber(document, 1, "length"), 5));
    CHECK(near(boardNumber(document, 1, "centreX"), 1.5));
    CHECK(near(boardNumber(document, 1, "centreY"), 2));
    change(document, 1, "@length = 10");
    CHECK(near(boardNumber(document, 1, "endX"), 6));
    CHECK(near(boardNumber(document, 1, "endY"), 8));
    change(document, 1, "@height = 4");
    CHECK(near(boardNumber(document, 1, "endX"), 6));
    CHECK(near(boardNumber(document, 1, "endY"), 4));
    change(document, 1, "@centreX = 0");
    CHECK(near(boardNumber(document, 1, "startX"), -3));
    CHECK(near(boardNumber(document, 1, "endX"), 3));
    // A flat line given a height has its end moved from its start.
    CHECK(near(boardNumber(document, 2, "height"), 0));
    change(document, 2, "@height = 2");
    CHECK(near(boardNumber(document, 2, "endX"), 5));
    CHECK(near(boardNumber(document, 2, "endY"), 2));
}

TEST_CASE("graphics: an arc's centre, radius, angle and length") {
    qicad::Board document = board(withUuid("(gr_arc (start 0 0) (mid 5 5) (end 10 0) " + stroke() + ")", 1));
    CHECK(near(boardNumber(document, 1, "centreX"), 5));
    CHECK(near(boardNumber(document, 1, "centreY"), 0));
    CHECK(near(boardNumber(document, 1, "radius"), 5));
    CHECK(near(std::abs(boardNumber(document, 1, "angle")), 180));
    CHECK(near(boardNumber(document, 1, "length"), 5 * std::numbers::pi));
    CHECK(near(boardNumber(document, 1, "width"), 10));
    CHECK(near(boardNumber(document, 1, "height"), 5));
    // Half as long: swept half as far the same way, from the same start.
    change(document, 1, "@length = @length / 2");
    CHECK(near(std::abs(boardNumber(document, 1, "angle")), 90));
    CHECK(near(boardNumber(document, 1, "startX"), 0));
    CHECK(near(boardNumber(document, 1, "startY"), 0));
    CHECK(near(boardNumber(document, 1, "endX"), 5));
    CHECK(near(std::abs(boardNumber(document, 1, "endY")), 5));
    change(document, 1, "@centreX = 0");
    CHECK(near(boardNumber(document, 1, "startX"), -5));
    // Stretched on one axis it would not be an arc.
    const auto stretched = modified(document, "@uuid == '" + uuid(1) + "'", "@width = 3");
    REQUIRE(!stretched);
    CHECK(stretched.error().message.find("@radius") != std::string::npos);
}

TEST_CASE("graphics: a curve's and a polygon's size and length") {
    qicad::Board document = board(withUuid("(gr_curve (pts (xy 0 0) (xy 1 1) (xy 2 1) (xy 3 0)) " + stroke() + ")", 1) +
                                  withUuid("(gr_poly (pts (xy 0 0) (xy 10 0) (xy 10 10)) " + stroke() + " (fill no))", 2));
    const double length = boardNumber(document, 1, "length");
    CHECK(length > 3);
    change(document, 1, "@length = @length * 2");
    CHECK(std::abs(boardNumber(document, 1, "length") - 2 * length) < 1e-5);
    CHECK(near(boardNumber(document, 1, "endX"), 6));
    CHECK(near(boardNumber(document, 1, "startX"), 0));
    change(document, 1, "@width = 3");
    CHECK(near(boardNumber(document, 1, "endX"), 3));

    CHECK(near(boardNumber(document, 2, "width"), 10));
    CHECK(near(boardNumber(document, 2, "centreX"), 5));
    change(document, 2, "[@width = 20, @centreY = 0]");
    CHECK(near(boardNumber(document, 2, "width"), 20));
    CHECK(near(boardNumber(document, 2, "height"), 10));
    CHECK(near(boardNumber(document, 2, "centreX"), 10));
    CHECK(near(boardNumber(document, 2, "centreY"), 0));
}

TEST_CASE("graphics: a schematic rectangle's and circle's worked-out attributes") {
    const auto u = [](int id) { return " (uuid \"" + uuid(id) + "\"))\n"; };
    qicad::Schematic document = schematic("(rectangle (start 0 0) (end 10 6) (stroke (width 0) (type default)) (fill (type none))" + u(10) +
                                          "(circle (center 5 5) (radius 2) (stroke (width 0) (type default)) (fill (type none))" + u(11));
    const auto read = [&](std::size_t index, const std::string& name) {
        const auto value = qicad::schematic::ItemUse(document.items()[index], index).attribute(name);
        REQUIRE_OK(value);
        return std::get<qicad::modification::Number>(*value).value;
    };
    CHECK(near(read(0, "centreX"), 5));
    REQUIRE_OK(modified(document, "@shape == 'rectangle'", "@centreX = 20"));
    CHECK(near(read(0, "startX"), 15));
    CHECK(near(read(0, "endX"), 25));
    REQUIRE_OK(modified(document, "@shape == 'circle'", "@height = 2"));
    CHECK(near(read(1, "radius"), 1));
    CHECK(near(read(1, "centreY"), 4));
}

namespace {

    std::string fieldOf(const std::string& name, const std::string& value, double x, double y, bool hidden = false) {
        return std::format("(property \"{}\" \"{}\" (at {} {} 0){} (effects (font (size 1.27 1.27))))", name, value, x, y, hidden ? " (hide yes)" : "");
    }

    std::string placedSymbol(const std::string& reference, const std::string& value, double x, int id) {
        return std::format("(symbol (lib_id \"Device:R\") (at {} 50 0) (unit 1) (uuid \"{}\") {} {} {} (instances (project \"test\" (path \"/{}\" "
                           "(reference \"{}\") (unit 1)))))\n",
                           x, uuid(id), fieldOf("Reference", reference, x + 2, 49), fieldOf("Value", value, x + 2, 51),
                           fieldOf("Footprint", "R:R_0603", x, 50, true), uuid(1), reference);
    }

    const qicad::schematic::Property* fieldNamed(const std::vector<qicad::schematic::Property>& properties, const std::string& name) {
        for (const auto& property : properties) {
            if (property.name == name) {
                return &property;
            }
        }
        return nullptr;
    }

    const qicad::schematic::SymbolInstanceItem& symbolAt(const qicad::Schematic& document, std::size_t index) {
        return *all<qicad::schematic::SymbolInstanceItem>(document).at(index);
    }

}  // namespace

TEST_CASE("Schematic::modifyItems: fields of symbols and labels are items, their owner @owner") {
    qicad::Schematic document =
        schematic(placedSymbol("R1", "10k", 20, 10) + placedSymbol("C1", "100n", 40, 11) +
                  std::format("(global_label \"SIG\" (shape input) (at 60 50 0) (effects (font (size 1.27 1.27))) (uuid \"{}\") {})\n", uuid(12),
                              fieldOf("Intersheetrefs", "${INTERSHEET_REFS}", 65, 50)));
    // The resistors' and capacitors' values hidden.
    auto report = modified(document, "@type == 'SymbolField' && @name == 'Value' && (@owner.$(Reference) ~~ 'R.*' || @owner.$(Reference) ~~ 'C.*')",
                           "[@hidden = true]");
    REQUIRE_OK(report);
    CHECK_EQ(report->matched, std::size_t{2});
    CHECK_EQ(report->changed, std::size_t{2});
    REQUIRE(report->changes.size() == 2);
    CHECK_EQ(report->changes[0].type, std::string("SymbolField"));
    CHECK_EQ(report->changes[0].name, std::string("R1 Value"));
    CHECK_EQ(report->changes[0].field, std::string("@hidden"));
    CHECK(report->changes[0].after == std::optional<std::string>("true"));
    CHECK(fieldNamed(symbolAt(document, 0).properties, "Value")->hide == std::optional(true));
    CHECK(fieldNamed(symbolAt(document, 1).properties, "Value")->hide == std::optional(true));
    CHECK(!fieldNamed(symbolAt(document, 0).properties, "Reference")->hide.has_value());

    // A field's @text is its owner's field on the use; it is moved in sheet
    // coordinates, and shown.
    report = modified(document, "@type == 'SymbolField' && @name == 'Footprint' && @hidden && @owner.@positionX > 30 && @owner.$(Value) == '100n'",
                      "[@hidden = false, @positionY = 55]");
    REQUIRE_OK(report);
    CHECK_EQ(report->matched, std::size_t{1});
    const auto* footprint = fieldNamed(symbolAt(document, 1).properties, "Footprint");
    CHECK(footprint->hide == std::optional(false));
    CHECK(near(footprint->position.position.y(), 55));
    report = modified(document, "@type == 'SymbolField' && @text == 'C1'", "[@bold = true]");
    REQUIRE_OK(report);
    CHECK_EQ(report->matched, std::size_t{1});
    CHECK(fieldNamed(symbolAt(document, 1).properties, "Reference")->text.font.bold == std::optional(true));

    // A label's field; its text cannot be set, as it is the label's.
    report = modified(document, "@type == 'LabelField' && @owner.@text == 'SIG'", "[@hidden = true]");
    REQUIRE_OK(report);
    CHECK_EQ(report->matched, std::size_t{1});
    CHECK(all<qicad::schematic::TextItem>(document).at(0)->properties.at(0).hide == std::optional(true));
    report = modified(document, "@type == 'LabelField'", "[@text = 'x']");
    REQUIRE(!report);
}

TEST_CASE("Board::modifyItems turns and fades images") {
    qicad::Board document = board("(image (at 5 5) (layer \"F.Fab\") (uuid \"" + uuid(77) + "\") (data \"AAAA\"))");
    REQUIRE_OK(modified(document, "@type == 'Image' && @orientation == 0 && @opacity == 1", "[@orientation = 90, @opacity = 0.5]"));
    const auto* image = all<qicad::board::ImageItem>(document).at(0);
    CHECK(near(image->position().angle.degrees(), 90));
    CHECK(near(image->position().position.x(), 5));
    CHECK(image->opacity == 0.5);
    CHECK(!modified(document, "@type == 'Image'", "@opacity = 2"));
}

TEST_CASE("Schematic::modifyItems turns and fades images") {
    qicad::Schematic document = schematic("(image (at 5 5) (uuid \"" + uuid(77) + "\") (data AAAA))");
    REQUIRE_OK(modified(document, "@type == 'Image' && @orientation == 0 && @opacity == 1", "[@orientation = 90, @opacity = 0.5]"));
    const auto* image = all<qicad::schematic::ImageItem>(document).at(0);
    CHECK(near(image->position().angle.degrees(), 90));
    CHECK(near(image->position().position.x(), 5));
    CHECK(image->opacity == 0.5);
    CHECK(!modified(document, "@type == 'Image'", "@opacity = 2"));
}

TEST_CASE("Schematic::modifyItems: a sheet's reference suffix must be one that references can end in") {
    qicad::Schematic document = schematic(std::format(
        "(sheet (at 10 10) (size 10 10) (stroke (width 0) (type solid)) (fill (color 0 0 0 0)) (uuid \"{}\") (property \"Sheetname\" \"A\" (at 10 9 0)) "
        "(property \"Sheetfile\" \"a.kicad_sch\" (at 10 21 0)))\n",
        uuid(13)));
    const fs::path directory = fs::temp_directory_path() / "qicad-reference-suffix";
    fs::create_directories(directory);
    std::ofstream(directory / "a.kicad_sch") << schematicText("");
    qicad::Environment environment;
    environment.projectPath = directory / "root.kicad_pro";
    environment = environment.forSchematic(document, (directory / "root.kicad_sch").string());
    for (const std::string wrong : {"1A", "A B", "A?", "A,B"}) {
        const auto refused = modified(document, "@type == 'Sheet'", "[Reference Suffix = '" + wrong + "']", environment);
        REQUIRE(!refused);
        CHECK(refused.error().message.find("must not start with a digit") != std::string::npos);
    }
    const auto set = modified(document, "@type == 'Sheet'", "[Reference Suffix = '_A1']", environment);
    fs::remove_all(directory);
    REQUIRE_OK(set);
    const auto* suffix = fieldNamed(all<qicad::schematic::SheetItem>(document).at(0)->properties, "Reference Suffix");
    REQUIRE(suffix != nullptr);
    CHECK_EQ(suffix->text.text, std::string("_A1"));
}
