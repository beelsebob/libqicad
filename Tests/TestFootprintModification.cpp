/// @file
/// Board::modifyItems() and the language of placed footprints.
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

#include "QiCad/Board.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Board/FootprintModification.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/FootprintLibraries.hpp"
#include "TestFramework.hpp"

namespace fs = std::filesystem;

using qicad::Point2d;
using qicad::board::FootprintInstanceItem;
using qicad::board::FootprintProperty;
using qicad::board::FootprintUse;
using qicad::board::PadItem;
using qicad::modification::ArrayValue;
using qicad::modification::NullValue;
using qicad::modification::Number;
using qicad::modification::Value;

namespace {

    std::string uuid(int n) {
        char buffer[40];
        std::snprintf(buffer, sizeof buffer, "00000000-0000-0000-0000-%012d", n);
        return buffer;
    }

    std::string field(const std::string& name, const std::string& value, const std::string& layer, int id, const std::string& at = "0 0") {
        return "(property \"" + name + "\" \"" + value + "\" (at " + at + ") (layer \"" + layer + "\") (uuid \"" + uuid(id) +
               "\") (effects (font (size 1 1) (thickness 0.15))))";
    }

    std::string pad(const std::string& number, double x, int id, const std::string& net = "") {
        return "(pad \"" + number + "\" smd rect (at " + std::to_string(x) + " 0) (size 1 1) (layers \"F.Cu\" \"F.Mask\")" +
               (net.empty() ? std::string() : " (net \"" + net + "\") (pinfunction \"F" + number + "\") (pintype \"passive\")") + " (uuid \"" + uuid(id) +
               "\"))";
    }

    /// R1, Lib:R_0603 at (10, 20) turned 90°, and C1, Lib:C_0603 at (30, 20).
    std::string boardText() {
        return "(kicad_pcb (version 20260206) (generator \"test\")"
               " (footprint \"Lib:R_0603\" (layer \"F.Cu\") (uuid \"" +
               uuid(1) + "\") (at 10 20 90) (descr \"A resistor\") (tags \"R res\")" + " (path \"/" + uuid(900) +
               "\") (sheetname \"/\") (sheetfile \"top.kicad_sch\") (clearance 0.2) (zone_connect 2)" + field("Reference", "R1", "F.SilkS", 2, "0 -1.5") +
               field("Value", "${REFERENCE}-1k", "F.Fab", 3, "0 1.5") + field("Datasheet", "http://r", "F.Fab", 4) + field("MPN", "RC0603", "F.Fab", 5) +
               " (component_classes (class \"Power\") (class \"Analog\"))"
               " (attr smd dnp)" +
               pad("1", -0.8, 6, "A") + pad("2", 0.8, 7, "B") + pad("4", 2, 8, "C") +
               " (variant (name \"Lite\") (dnp no) (field (name \"MPN\") (value \"RC0402\")))"
               " (model \"${KIPRJMOD}/r.step\" (offset (xyz 0 0 1))) (model \"${KIPRJMOD}/r2.step\"))"
               " (footprint \"Lib:C_0603\" (layer \"F.Cu\") (uuid \"" +
               uuid(20) + "\") (at 30 20)" + field("Reference", "C1", "F.SilkS", 21) + field("Value", "100n", "F.Fab", 22) + pad("1", -0.8, 23, "A") +
               pad("2", 0.8, 24, "GND") + "))";
    }

    qicad::Board board() {
        auto parsed = qicad::Board::parse(boardText());
        REQUIRE_OK(parsed);
        return std::move(*parsed);
    }

    const FootprintInstanceItem& footprintOf(const qicad::Board& board, std::size_t index) {
        std::size_t seen = 0;
        for (const auto& item : board.items()) {
            if (const auto* footprint = qicad::getIf<FootprintInstanceItem>(&item); footprint != nullptr && seen++ == index) {
                return *footprint;
            }
        }
        throw std::runtime_error("no such footprint");
    }

    const FootprintProperty* propertyOf(const FootprintInstanceItem& footprint, const std::string& name) {
        for (const auto& child : footprint.footprint.items) {
            if (const auto* property = qicad::getIf<FootprintProperty>(&child); property != nullptr && property->name == name) {
                return property;
            }
        }
        return nullptr;
    }

    std::vector<const PadItem*> padsOf(const FootprintInstanceItem& footprint) {
        std::vector<const PadItem*> out;
        for (const auto& child : footprint.footprint.items) {
            if (const auto* each = qicad::getIf<PadItem>(&child)) {
                out.push_back(each);
            }
        }
        return out;
    }

    /// The expression `text`, of any type, as a transform reads it: behind
    /// `if`, which a field may be set to whatever its values' types.
    qicad::modification::Expression expressionOf(const std::string& text) {
        const auto transform = qicad::board::parseFootprintTransform("X = 1 if true else (" + text + ")");
        REQUIRE_OK(transform);
        const auto& chosen = std::get<qicad::modification::FieldTransform>(*transform).value;
        return qicad::get<qicad::modification::FunctionApplicationExpression>(chosen).arguments[2];
    }

    /// The value of `expression` on footprint `index` of `board`, its fields read as stored.
    Value valueOf(const qicad::Board& board, const std::string& expression, std::size_t index = 0) {
        auto value = qicad::board::evaluate(expressionOf(expression), FootprintUse(footprintOf(board, index)));
        REQUIRE_OK(value);
        return *value;
    }

    std::string errorOf(const qicad::Board& board, const std::string& expression) {
        auto value = qicad::board::evaluate(expressionOf(expression), FootprintUse(footprintOf(board, 0)));
        REQUIRE(!value);
        return value.error().message;
    }

    std::string transformError(const std::string& text) {
        auto parsed = qicad::board::parseFootprintTransform(text);
        REQUIRE(!parsed);
        return parsed.error().message;
    }

    Value texts(std::vector<std::string> elements) {
        ArrayValue out;
        for (auto& element : elements) {
            out.elements.emplace_back(std::move(element));
        }
        return Value(qicad::Indirect<ArrayValue>(std::move(out)));
    }

    qicad::Result<qicad::board::ItemModificationReport> modified(qicad::Board& board, const std::string& predicate, const std::string& transform,
                                                                      const qicad::Environment& environment = {}) {
        auto test = qicad::board::parseItemPredicate(predicate);
        REQUIRE_OK(test);
        auto change = qicad::board::parseItemTransform(transform);
        REQUIRE_OK(change);
        return board.modifyItems(environment, *test, *change);
    }

    /// Library Lib (R_0402: fields Reference, Value and Extra, pads 1, 2 and 3
    /// and an unnumbered one, a line and a group of it), in `directory`.
    std::shared_ptr<const qicad::FootprintLibraries> libraries(const fs::path& directory) {
        fs::remove_all(directory);
        fs::create_directories(directory / "Lib.pretty");
        std::ofstream(directory / "Lib.pretty" / "R_0402.kicad_mod", std::ios::binary)
            << "(footprint \"R_0402\" (version 20260206) (generator \"test\") (layer \"F.Cu\") (descr \"A smaller resistor\")"
               " (property \"Reference\" \"REF**\" (at 0 -1 0) (layer \"F.SilkS\") (uuid \"" +
                   uuid(100) +
                   "\") (effects (font (size 0.8 0.8) (thickness 0.12))))"
                   " (property \"Value\" \"R_0402\" (at 0 1 0) (layer \"F.Fab\") (uuid \"" +
                   uuid(101) +
                   "\") (effects (font (size 0.8 0.8) (thickness 0.12))))"
                   " (property \"Extra\" \"x\" (at 0 2 0) (layer \"F.Fab\") (uuid \"" +
                   uuid(102) +
                   "\") (hide yes) (effects (font (size 0.8 0.8) (thickness 0.12))))"
                   " (attr through_hole exclude_from_bom)"
                   " (fp_line (start -1 0) (end 1 0) (stroke (width 0.1) (type solid)) (layer \"F.SilkS\") (uuid \"" +
                   uuid(103) + "\"))" + pad("1", -0.5, 104) + pad("2", 0.5, 105) + pad("3", 1, 106) + pad("", 2, 107) + " (group \"\" (uuid \"" + uuid(108) +
                   "\") (members \"" + uuid(103) +
                   "\"))"
                   " (model \"${KIPRJMOD}/r0402.step\"))";
        std::ofstream(directory / "fp-lib-table", std::ios::binary)
            << "(fp_lib_table (version 7) (lib (name \"Lib\")(type \"KiCad\")(uri \"${KIPRJMOD}/Lib.pretty\")(options \"\")(descr \"\")))\n";
        auto opened = qicad::FootprintLibraries::open(std::nullopt, directory / "fp-lib-table");
        REQUIRE(opened.has_value());
        return opened->value;
    }

}  // namespace

TEST_CASE("footprint modification: fields and attributes are read") {
    const qicad::Board b = board();
    CHECK((valueOf(b, "$(Value)") == Value(std::string("${REFERENCE}-1k"))));
    CHECK((valueOf(b, "$(Nothing)") == Value(std::string())));
    CHECK((valueOf(b, "@footprint") == Value(std::string("Lib:R_0603"))));
    CHECK((valueOf(b, "@library") == Value(std::string("Lib"))));
    CHECK((valueOf(b, "@name") == Value(std::string("R_0603"))));
    CHECK((valueOf(b, "@layer") == Value(std::string("F.Cu"))));
    CHECK((valueOf(b, "@positionX == 10 && @positionY == 20 && @orientation == 90 && @scaleX == 1") == Value(true)));
    CHECK((valueOf(b, "@smd && @doNotPopulate && !@throughHole && !@boardOnly && !@locked") == Value(true)));
    CHECK((valueOf(b, "@description") == Value(std::string("A resistor"))));
    CHECK((valueOf(b, "@keywords") == Value(std::string("R res"))));
    CHECK((valueOf(b, "@clearance") == Value(Number{0.2, -1})));
    CHECK((valueOf(b, "@solderMaskMargin") == Value(NullValue{})));
    CHECK((valueOf(b, "@solderMaskMargin == null && @clearance != null") == Value(true)));
    CHECK((valueOf(b, "@zoneConnection") == Value(std::string("solid"))));
    CHECK((valueOf(b, "@zoneConnection", 1) == Value(NullValue{})));
    CHECK((valueOf(b, "@componentClasses") == texts({"Power", "Analog"})));
    CHECK((valueOf(b, "@models") == texts({"${KIPRJMOD}/r.step", "${KIPRJMOD}/r2.step"})));
    CHECK((valueOf(b, "@uuid") == Value(uuid(1))));
    CHECK((valueOf(b, "@path") == Value("/" + uuid(900))));
    CHECK((valueOf(b, "@sheetFile") == Value(std::string("top.kicad_sch"))));
    CHECK((valueOf(b, "@path", 1) == Value(std::string())));
    // An override that is null is checked where it is used.
    CHECK_EQ(errorOf(b, "@solderMaskMargin + 1"), std::string("+ takes a number, but null is null"));
}

TEST_CASE("footprint modification: fields are read with the footprint's text variables") {
    qicad::Board b = board();
    const auto report = modified(b, "$(Value) == 'R1-1k' && $$(Value) == '${REFERENCE}-1k'", "Note = $(Value)");
    REQUIRE_OK(report);
    CHECK(report->matched == 1);
    CHECK(propertyOf(footprintOf(b, 0), "Note")->attributes.text.text == "R1-1k");
}

TEST_CASE("footprint modification: the pad functions read the pads") {
    const qicad::Board b = board();
    CHECK((valueOf(b, "padNumbers()") == texts({"1", "2", "4"})));
    CHECK((valueOf(b, "connectedNets()") == texts({"A", "B", "C"})));
    CHECK((valueOf(b, "padNet('2')") == Value(std::string("B"))));
    CHECK((valueOf(b, "pinFunction(1)") == Value(std::string("F1"))));
    CHECK((valueOf(b, "pinType('4')") == Value(std::string("passive"))));
    CHECK((valueOf(b, "contains(connectedNets(), 'GND')", 1) == Value(true)));
    CHECK_EQ(errorOf(b, "padNet('9')"), std::string("padNet: the footprint has no pad numbered '9'"));
    CHECK_EQ(errorOf(b, "netClass('1')"), std::string("netClass reads the project's net settings, and there is no project"));
}

TEST_CASE("footprint modification: transforms are checked against the language") {
    CHECK_EQ(transformError("@uuid = 'x'"), std::string("at column 1: @uuid cannot be set"));
    CHECK_EQ(transformError("[@footprint = 'a:b', @name = 'c']"),
             std::string("at column 22: @footprint and @name both replace the footprint: set one of @footprint, @library and @name"));
    CHECK_EQ(transformError("@clearance = 'x'"),
             std::string("at column 14: @clearance is set to a number or null, but 'x' is text: number(...) reads text as one"));
    CHECK_EQ(transformError("@smd = null"), std::string("at column 8: @smd is set to true or false, but null is null"));
    CHECK_EQ(transformError("Reference = null"), std::string("at column 13: Reference cannot be reset: every footprint has one"));
    CHECK_EQ(transformError("@models = 'x'"), std::string("at column 11: @models is set to an array, but 'x' is text"));
    CHECK_EQ(transformError("X = padNet()"), std::string("at column 5: padNet takes one argument, not 0"));

    qicad::Board b = board();
    const auto wrong = modified(b, "true", "@models = [true]");
    REQUIRE(!wrong);
    CHECK_EQ(wrong.error().message,
             std::string("R1: setting @models: its elements must each be text, but true is true or false: string(...) writes it as text"));
}

TEST_CASE("footprint modification: fields, flags, overrides and placement are set") {
    qicad::Board b = board();
    const auto report = modified(b, "$(Reference) == 'R1'",
                                 "[Value = '2k', Note = 'new', MPN = null, Datasheet = null, @smd = false, @throughHole = true, @locked = true,"
                                 " @clearance = null, @solderPasteMargin = 0, @zoneConnection = 'throughHoleThermal', @description = null,"
                                 " @componentClasses = ['b', 'a', 'b'], @models = ['${KIPRJMOD}/x.step'], @positionX = @positionX + 1, @orientation = 45]");
    REQUIRE_OK(report);
    CHECK(report->matched == 1);
    CHECK(report->changed == 1);
    CHECK(b.undoName() == std::optional<std::string>("Modify items"));
    const auto& r1 = footprintOf(b, 0);
    CHECK(propertyOf(r1, "Value")->attributes.text.text == "2k");
    CHECK(propertyOf(r1, "MPN") == nullptr);
    CHECK(propertyOf(r1, "Datasheet") != nullptr);
    CHECK(propertyOf(r1, "Datasheet")->attributes.text.text.empty());
    const FootprintProperty* note = propertyOf(r1, "Note");
    REQUIRE(note != nullptr);
    CHECK(note->attributes.layer == std::optional<std::string>("F.Fab"));
    CHECK(note->attributes.text.hidden == std::optional<bool>(true));
    CHECK(note->attributes.text.font.height == std::optional<double>(1.0));
    CHECK(note->attributes.uuid.has_value());
    // The fields stay together.
    CHECK(qicad::getIf<FootprintProperty>(&r1.footprint.items[3]) == note);
    CHECK((r1.footprint.attributes == qicad::StringList{"dnp", "through_hole"}));
    CHECK(r1.locked());
    CHECK(!r1.footprint.clearance.has_value());
    CHECK(r1.footprint.solderPasteMargin == std::optional<double>(0.0));
    CHECK(r1.footprint.zoneConnect == std::optional<std::int64_t>(3));
    CHECK(!r1.footprint.description.has_value());
    CHECK((r1.footprint.componentClasses == qicad::StringList{"a", "b"}));
    CHECK((valueOf(b, "@models") == texts({"${KIPRJMOD}/x.step"})));
    CHECK(std::abs(r1.position().position.x() - 11) < 1e-9);
    CHECK(std::abs(r1.position().angle.degrees() - 45) < 1e-9);
    // The model kept its offset.
    bool offset = false;
    for (const auto& child : r1.footprint.items) {
        if (const auto* model = qicad::getIf<qicad::board::Model3D>(&child)) {
            offset = model->offset.has_value();
        }
    }
    CHECK(offset);
    // C1 is as it was.
    CHECK(propertyOf(footprintOf(b, 1), "Value")->attributes.text.text == "100n");

    const auto& changes = report->changes;
    const auto change = [&](const std::string& name) -> const qicad::board::ItemChange* {
        for (const auto& each : changes) {
            if (each.field == name) {
                return &each;
            }
        }
        return nullptr;
    };
    REQUIRE(change("@clearance") != nullptr);
    CHECK(change("@clearance")->before == std::optional<std::string>("0.2"));
    CHECK(!change("@clearance")->after.has_value());
    CHECK(change("@componentClasses")->after == std::optional<std::string>("['a', 'b']"));
    CHECK(change("Note")->after == std::optional<std::string>("new"));
    CHECK(!change("Note")->before.has_value());
    CHECK(!change("MPN")->after.has_value());
    CHECK(change("Value")->name == "R1");
    CHECK(change("@locked") != nullptr);
    CHECK(change("@footprint") == nullptr);
    // Attributes come before fields.
    CHECK(changes.front().field.starts_with("@"));
    CHECK(!changes.back().field.starts_with("@"));
}

TEST_CASE("footprint modification: a footprint is flipped to the other side and back") {
    qicad::Board b = board();
    const FootprintInstanceItem before = footprintOf(b, 0);
    REQUIRE_OK(modified(b, "$(Reference) == 'R1'", "[@layer = 'B.Cu', Note = 'n']"));
    const auto& flipped = footprintOf(b, 0);
    CHECK(flipped.layer() == "B.Cu");
    CHECK((flipped.position().position == before.position().position));
    CHECK(propertyOf(flipped, "Reference")->attributes.layer == std::optional<std::string>("B.SilkS"));
    CHECK(propertyOf(flipped, "Note")->attributes.layer == std::optional<std::string>("B.Fab"));
    CHECK(propertyOf(flipped, "Note")->attributes.text.justification->mirror);
    CHECK((padsOf(flipped)[0]->layers == qicad::StringList{"B.Cu", "B.Mask"}));
    // Mirrored across the vertical line through its origin, as flipItems() turns
    // a footprint over: its pads keep their places on the board.
    const auto placed = [](const FootprintInstanceItem& footprint, const PadItem& pad) {
        const double turn = footprint.position().angle.degrees() * std::numbers::pi / 180.0;
        const Point2d local = pad.position().position;
        return Point2d{
            footprint.position().position.x() + local.x() * std::cos(turn) - local.y() * std::sin(turn),
            footprint.position().position.y() + local.x() * std::sin(turn) + local.y() * std::cos(turn)};
    };
    const Point2d was = placed(before, *padsOf(before)[0]);
    const Point2d is = placed(flipped, *padsOf(flipped)[0]);
    CHECK(std::abs(is.x() - (2 * before.position().position.x() - was.x())) < 1e-9);
    CHECK(std::abs(is.y() - was.y()) < 1e-9);
    // Its angle is as seen from the front: across a vertical line, 180° less it.
    CHECK(std::abs(flipped.position().angle.degrees() - 90) < 1e-9);
    CHECK((valueOf(b, "@orientation") == Value(Number{90, 0})));
    // Flipped back, it is written as it was (its children's angles a turn
    // apart, as read, -90°, and as flipped, 270°).
    REQUIRE_OK(modified(b, "$(Reference) == 'R1'", "[@layer = 'F.Cu', Note = null]"));
    CHECK((b.serialize() == board().serialize()));
    const auto wrong = modified(b, "true", "@layer = 'In1.Cu'");
    REQUIRE(!wrong);
    CHECK_EQ(wrong.error().message, std::string("R1: setting @layer: a footprint is on F.Cu or B.Cu, not In1.Cu"));
}

TEST_CASE("footprint modification: a footprint is replaced from its library") {
    const fs::path directory = fs::temp_directory_path() / "qicad_footprint_modification_test";
    qicad::Environment environment;
    environment.footprintLibraries = libraries(directory);
    qicad::Board b = board();
    const auto report = modified(b, "$(Reference) == 'R1'", "@name = 'R_0402'", environment);
    fs::remove_all(directory);
    REQUIRE_OK(report);
    const auto& r1 = footprintOf(b, 0);
    CHECK(r1.footprint.libraryId == "Lib:R_0402");
    // Its board state is kept.
    CHECK(r1.uuid() == std::optional(qicad::Uuid(uuid(1))));
    CHECK(std::abs(r1.position().angle.degrees() - 90) < 1e-9);
    CHECK(r1.path == std::optional<std::string>("/" + uuid(900)));
    CHECK((r1.footprint.componentClasses == qicad::StringList{"Power", "Analog"}));
    // Its flags are the library's but for the board's own.
    CHECK((r1.footprint.attributes == qicad::StringList{"through_hole", "dnp"}));
    CHECK(r1.footprint.description == std::optional<std::string>("A smaller resistor"));
    CHECK(!r1.footprint.clearance.has_value());
    // Its fields keep their text and identity, taking the library's presentation.
    const FootprintProperty* reference = propertyOf(r1, "Reference");
    CHECK(reference->attributes.text.text == "R1");
    CHECK(reference->attributes.uuid == std::optional(qicad::Uuid(uuid(2))));
    CHECK(reference->attributes.text.font.height == std::optional<double>(0.8));
    CHECK(propertyOf(r1, "MPN")->attributes.text.text == "RC0603");
    CHECK(propertyOf(r1, "Extra")->attributes.text.text == "x");
    CHECK(propertyOf(r1, "Extra")->attributes.uuid != std::optional(qicad::Uuid(uuid(102))));
    // Pads take the nets of their numbers.
    const auto pads = padsOf(r1);
    REQUIRE(pads.size() == 4);
    CHECK(pads[0]->net->name == "A");
    CHECK(pads[0]->pinFunction == std::optional<std::string>("F1"));
    CHECK(pads[0]->uuid() == std::optional(qicad::Uuid(uuid(6))));
    CHECK(pads[1]->net->name == "B");
    CHECK(!pads[2]->net.has_value());
    CHECK(pads[2]->uuid() != std::optional(qicad::Uuid(uuid(106))));
    CHECK(!pads[3]->net.has_value());
    // The group follows its member's new UUID.
    std::optional<qicad::Uuid> line;
    std::optional<qicad::UuidList> members;
    for (const auto& child : r1.footprint.items) {
        if (const auto* shape = qicad::getIf<qicad::board::ShapeItem>(&child)) {
            line = shape->uuid();
        } else if (const auto* group = qicad::getIf<qicad::GroupItem>(&child)) {
            members = group->members;
        }
    }
    REQUIRE(line.has_value());
    CHECK(*line != qicad::Uuid(uuid(103)));
    CHECK((members == std::optional(qicad::UuidList{*line})));
    // Its variant is kept.
    bool variant = false;
    for (const auto& child : r1.footprint.items) {
        variant = variant || qicad::getIf<qicad::board::FootprintVariant>(&child) != nullptr;
    }
    CHECK(variant);
    // Pad 4's net is gone, which is warned of.
    REQUIRE(report->warnings.size() == 1);
    CHECK_EQ(report->warnings[0].message, std::string("R1: pad '4', on net C, has no counterpart in Lib:R_0402, so is gone"));
    bool replaced = false;
    for (const auto& change : report->changes) {
        replaced = replaced || (change.field == "@footprint" && change.after == std::optional<std::string>("Lib:R_0402"));
    }
    CHECK(replaced);
}

TEST_CASE("footprint modification: a footprint on the back is replaced there, and one is updated from its library") {
    const fs::path directory = fs::temp_directory_path() / "qicad_footprint_modification_back";
    qicad::Environment environment;
    environment.footprintLibraries = libraries(directory);
    qicad::Board b = board();
    REQUIRE_OK(modified(b, "$(Reference) == 'R1'", "[@layer = 'B.Cu', @name = 'R_0402']", environment));
    const auto& r1 = footprintOf(b, 0);
    CHECK(r1.layer() == "B.Cu");
    CHECK(propertyOf(r1, "Reference")->attributes.layer == std::optional<std::string>("B.SilkS"));
    CHECK((padsOf(r1)[0]->layers == qicad::StringList{"B.Cu", "B.Mask"}));
    const double angle = r1.position().angle.degrees();
    // Already on the back, it is replaced there.
    REQUIRE_OK(modified(b, "$(Reference) == 'R1'", "[Value = 'v', @footprint = @footprint]", environment));
    const auto& again = footprintOf(b, 0);
    CHECK(again.layer() == "B.Cu");
    CHECK(propertyOf(again, "Reference")->attributes.layer == std::optional<std::string>("B.SilkS"));
    CHECK(propertyOf(again, "Value")->attributes.text.text == "v");
    CHECK(std::abs(std::fmod(again.position().angle.degrees() + 360.0, 360.0) - std::fmod(angle + 360.0, 360.0)) < 1e-9);

    // A footprint that cannot be found changes nothing.
    const auto missing = modified(b, "@type == 'FootprintInstance'", "@name = 'R_9999'", environment);
    fs::remove_all(directory);
    REQUIRE(!missing);
    CHECK(missing.error().message.starts_with("R1: replacing it with Lib:R_9999: "));
    const auto none = modified(b, "@type == 'FootprintInstance'", "@footprint = 'Lib:R_0402'");
    REQUIRE(!none);
    CHECK_EQ(none.error().message, std::string("R1: replacing it with Lib:R_0402 needs footprint libraries, and there are none"));
}

TEST_CASE("footprint modification: nothing changes when one footprint fails, and duplicate references are warned of") {
    qicad::Board b = board();
    const auto failed = modified(b, "@type == 'FootprintInstance'", "@scaleX = 0 if $(Reference) == 'C1' else 2");
    REQUIRE(!failed);
    CHECK_EQ(failed.error().message, std::string("C1: setting @scaleX: a footprint's scale cannot be 0"));
    CHECK(footprintOf(b, 0).scale.x() == 1.0);
    CHECK(!b.canUndo());

    const auto same = modified(b, "$(Reference) == 'C1'", "Reference = 'R1'");
    REQUIRE_OK(same);
    REQUIRE(same->warnings.size() == 1);
    CHECK_EQ(same->warnings[0].message, std::string("R1: another footprint has that reference too"));
    // A transform that changes nothing counts as matched, not changed: the
    // footprints and their six fields.
    const auto idle = modified(b, "true", "@locked = false");
    REQUIRE_OK(idle);
    CHECK(idle->matched == 8);
    CHECK(idle->changed == 0);
}

TEST_CASE("board modifyItems: footprint fields are items, their footprint @owner") {
    qicad::Board b = board();
    // The values of the resistors, capacitors and inductors hidden.
    auto report = modified(b,
                           "@type == 'FootprintField' && @name == 'Value' && (@owner.$(Reference) ~~ 'R.*' || @owner.$$(Reference) == 'C1' || "
                           "@owner.$(Reference) ~~ 'L.*')",
                           "[@hidden = true]");
    REQUIRE_OK(report);
    CHECK(report->matched == 2);
    CHECK(report->changed == 2);
    REQUIRE(report->changes.size() == 2);
    CHECK(report->changes[0].type == "FootprintField");
    CHECK(report->changes[0].name == "R1 Value");
    CHECK(report->changes[0].field == "@hidden");
    CHECK(report->changes[0].before == std::optional<std::string>("false"));
    CHECK(report->changes[0].after == std::optional<std::string>("true"));
    CHECK(report->changes[0].uuid.has_value() && report->changes[0].uuid->str() == uuid(3));
    CHECK(propertyOf(footprintOf(b, 0), "Value")->attributes.text.hidden == std::optional(true));
    CHECK(propertyOf(footprintOf(b, 1), "Value")->attributes.text.hidden == std::optional(true));
    CHECK(!propertyOf(footprintOf(b, 0), "Reference")->attributes.text.hidden.has_value());

    // An attribute of the owner, and the field's own position, in the
    // footprint's frame.
    report = modified(b, "@type == 'FootprintField' && @name == 'Reference' && @owner.@positionX > 20", "[@positionY = -2, @hidden = false]");
    REQUIRE_OK(report);
    CHECK(report->matched == 1);
    CHECK(report->changed == 1);
    CHECK(propertyOf(footprintOf(b, 1), "Reference")->position.position == Point2d(0, -2));
    CHECK(propertyOf(footprintOf(b, 0), "Reference")->position.position == Point2d(0, -1.5));

    // A field's text is its footprint's field, set there.
    report = modified(b, "@type == 'FootprintField' && @name == 'MPN'", "[@text = 'X']");
    REQUIRE(!report);
    CHECK(report.error().message == "R1, its field MPN: @text cannot be set");

    // A footprint and its field changed in one run: the field is found in
    // the footprint as changed.
    report = modified(b, "@type == 'FootprintInstance' && $(Reference) == 'C1'", "[Value = '1u']");
    REQUIRE_OK(report);
    report = modified(b, "@type == 'FootprintField' && @owner.$(Reference) == 'C1' && @name == 'Value'", "[@fontSize = 2]");
    REQUIRE_OK(report);
    CHECK(propertyOf(footprintOf(b, 1), "Value")->attributes.text.text == "1u");
    CHECK(propertyOf(footprintOf(b, 1), "Value")->attributes.text.font.height == std::optional(2.0));
}

TEST_CASE("board modifyItems: @owner is read through, not as a value") {
    auto parsed = qicad::board::parseItemPredicate("@owner == 'x'");
    REQUIRE(!parsed);
    CHECK(parsed.error().message.find("@owner.$(FIELD)") != std::string::npos);
    parsed = qicad::board::parseItemPredicate("@owner.@nothing == 1");
    REQUIRE(!parsed);
    CHECK(parsed.error().message.find("has no attribute @nothing") != std::string::npos);
    // An item without an owner: the predicate is false for it, not a failure.
    qicad::Board b = board();
    auto report = modified(b, "@owner.$(Reference) == 'R1'", "[@locked = true]");
    REQUIRE_OK(report);
    CHECK(report->matched == 4);
    // Without parentheses.
    report = modified(b, "@type == 'FootprintField' && @(name) == 'Value' && @(owner).$Reference ~~ 'R.*'", "[@(hidden) = true]");
    REQUIRE_OK(report);
    CHECK(report->matched == 1);
    CHECK(report->changed == 1);
}

