/// @file
/// Reading, writing and validating .kicad_sch schematics.
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>

#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/EmbeddedFiles.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Bezier.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/EllipseArc.hpp"
#include "QiCad/Geometry/RigidTransform.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Nets.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/ConnectivityItems.hpp"
#include "QiCad/Schematic/ImageItem.hpp"
#include "QiCad/Schematic/Instances.hpp"
#include "QiCad/Schematic/Item.hpp"
#include "QiCad/Schematic/LibraryPin.hpp"
#include "QiCad/Schematic/Property.hpp"
#include "QiCad/Schematic/RuleAreaItem.hpp"
#include "QiCad/Schematic/ShapeItem.hpp"
#include "QiCad/Schematic/SheetItem.hpp"
#include "QiCad/Schematic/Symbol.hpp"
#include "QiCad/Schematic/SymbolInstanceItem.hpp"
#include "QiCad/Schematic/TableItem.hpp"
#include "QiCad/Schematic/TextItem.hpp"
#include "QiCad/Symbol.hpp"
#include "QiCad/SymbolLibrary.hpp"
#include "QiCad/Unrecognized.hpp"
#include "TestFramework.hpp"

namespace {

    std::string fixture(const std::string& name) {
        std::ifstream in(std::string(QICAD_TEST_DATA_DIR) + "/" + name, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

    template <class T, class Items>
    std::vector<T> all_of(const Items& items) {
        std::vector<T> out;
        for (const auto& item : items) {
            if (qicad::holdsAlternative<T>(item)) {
                out.push_back(qicad::get<T>(item));
            }
        }
        return out;
    }

    /// Unrecognized (kept) items with the given name.
    template <class Items>
    std::vector<qicad::Unrecognized> rawLists(const Items& items, const std::string& head) {
        std::vector<qicad::Unrecognized> out;
        for (const auto& item : items) {
            if (const auto* kept = qicad::getIf<qicad::Unrecognized>(&item); kept && kept->name() == head) {
                out.push_back(*kept);
            }
        }
        return out;
    }

    /// A schematic around `body`; current files need a root UUID.
    std::string sch(const std::string& body, const std::string& version = "20261130") {
        return "(kicad_sch (version " + version + ") (uuid \"a0000000-0000-4000-8000-0000000000aa\")\n" + body + "\n)";
    }

    const std::string U = "(uuid \"a0000000-0000-4000-8000-0000000000bb\")";

    /// A current placed symbol with the required members and the given extra.
    std::string placed(const std::string& more, const std::string& angle = "0") {
        return "(symbol (lib_id \"L:S\") (at 0 0 " + angle +
               ") (unit 1) (body_style 0) (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp no) " + U + " " + more + ")";
    }

    void expectError(const std::string& text, qicad::ErrorCode code, const std::string& fragment) {
        const auto result = qicad::Schematic::parse(text);
        if (result) {
            test::fail(__FILE__, __LINE__, "expected failure for: " + text);
            return;
        }
        if (result.error().code != code || result.error().message.find(fragment) == std::string::npos) {
            test::fail(
                __FILE__, __LINE__,
                "unexpected error " + std::string(qicad::to_string(result.error().code)) + ": " + result.error().message + " (wanted \"" + fragment + "\")");
        }
    }

    bool canonicalUuid(const qicad::Uuid& id) {
        const std::string& s = id.str();
        if (s.size() != 36) {
            return false;
        }
        for (std::size_t i = 0; i < s.size(); ++i) {
            const bool dash = i == 8 || i == 13 || i == 18 || i == 23;
            if (dash != (s[i] == '-')) {
                return false;
            }
        }
        return s[14] == '4';
    }

}  // namespace

TEST_CASE("schematic: full fixture parses with typed values") {
    const auto parsed = qicad::Schematic::parse(fixture("full.kicad_sch"));
    REQUIRE_OK(parsed);
    const qicad::Schematic& s = *parsed;
    CHECK_EQ(s.version(), 20261130);
    CHECK_EQ(*s.rootSheetId(), qicad::Uuid("a0000000-0000-4000-8000-000000000001"));
    CHECK_EQ(qicad::get<std::string>(s.pageSetup()->size), std::string("A4"));
    CHECK_EQ(*s.embeddedFonts(), false);

    // Library cache.
    REQUIRE(!s.librarySymbols().empty() && s.librarySymbols().size() == 1U);
    const auto& library = qicad::get<qicad::Symbol>(s.librarySymbols().at(0));
    CHECK(*library.power() == qicad::schematic::PowerKind::Local);
    CHECK_EQ(*library.pinNumbers()->hide, true);
    CHECK_EQ(*library.pinNames()->offset, 0.0);
    CHECK(library.bodyStyles()->demorgan);
    CHECK((library.bodyStyles()->names == qicad::StringList{"Alt"}));
    CHECK_EQ(*library.inPositionFiles(), true);
    CHECK_EQ(*library.duplicatePinNumbersAreJumpers(), false);
    const auto libraryProperties = all_of<qicad::schematic::Property>(library.items());
    REQUIRE(libraryProperties.size() == 3U);
    CHECK(libraryProperties[2].isPrivate);
    const auto bodies = all_of<qicad::schematic::SymbolBody>(library.items());
    REQUIRE(bodies.size() == 2U);
    CHECK((qicad::schematic::bodyUnitAndStyle(library, bodies[0]) == std::pair<std::int64_t, std::int64_t>{0, 1}));
    CHECK((qicad::schematic::bodyUnitAndStyle(library, bodies[1]) == std::pair<std::int64_t, std::int64_t>{1, 1}));
    CHECK(qicad::holdsAlternative<qicad::geo::Box2d>(all_of<qicad::schematic::ShapeItem>(bodies[0].items).at(0).shape));
    const auto pins = all_of<qicad::schematic::LibraryPin>(bodies[1].items);
    REQUIRE(pins.size() == 2U);
    CHECK(pins[0].type == qicad::schematic::PinElectricalType::Passive);
    CHECK(pins[0].style == qicad::schematic::PinGraphicStyle::Line);
    CHECK_EQ(pins[0].name->text.text, std::string("~"));  // a literal tilde in a current file
    CHECK_EQ(pins[0].number->text.text, std::string("1"));
    REQUIRE(pins[0].alternates.size() == 1U);
    CHECK(pins[0].alternates[0].style == qicad::schematic::PinGraphicStyle::Inverted);
    CHECK_EQ(pins[0].customProperties.at(0).value, std::string("test"));
    CHECK(pins[1].style == qicad::schematic::PinGraphicStyle::Clock);
    CHECK_EQ(*pins[1].hide, true);
    CHECK_EQ(*library.embeddedFonts(), false);  // the definition's own font-embedding flag, claimed from 20240620

    // Sheet content.
    const auto junction = all_of<qicad::schematic::JunctionItem>(s.items()).at(0);
    CHECK_EQ(junction.color->a(), 0.0);
    CHECK_EQ(junction.locked(), true);
    CHECK_EQ(junction.customProperties.at(0).value, std::string("tee"));
    CHECK((*all_of<qicad::schematic::BusEntryItem>(s.items()).at(0).size == qicad::Point2d{2.54, -2.54}));  // signed displacement
    const auto wires = all_of<qicad::schematic::WireItem>(s.items());
    REQUIRE(wires.size() == 2U);
    CHECK_EQ(wires[0].customProperties.at(0).name, std::string("net"));
    CHECK(wires[1].bus);
    const auto graphics = all_of<qicad::schematic::ShapeItem>(s.items());
    REQUIRE(graphics.size() == 5U);
    CHECK(graphics[0].endShape->style == qicad::LineEndingStyle::Arrow);
    CHECK_EQ(*graphics[0].endShape->width, 0.5);
    CHECK(graphics[1].fill->type == qicad::schematic::FillType::Color);
    CHECK(qicad::holdsAlternative<qicad::geo::Bezier2d>(graphics[3].shape));
    REQUIRE(qicad::holdsAlternative<qicad::geo::EllipseArc2d>(graphics[4].shape));
    CHECK_EQ(qicad::get<qicad::geo::EllipseArc2d>(graphics[4].shape).end(), qicad::Angled::degrees(90.0));

    const auto texts = all_of<qicad::schematic::TextItem>(s.items());
    REQUIRE(texts.size() == 5U);
    CHECK_EQ(texts[0].excludeFromSimulation, false);
    CHECK_EQ(*texts[0].text.hyperlink, std::string("https://example.com"));
    CHECK_EQ(*texts[1].fieldsAutoplaced, true);
    CHECK_EQ(texts[1].locked(), true);
    CHECK_EQ(texts[1].customProperties.at(0).name, std::string("bus"));
    CHECK(texts[1].extra.empty());
    CHECK(*texts[2].shape == qicad::schematic::LabelShape::Diamond);
    CHECK(*texts[4].shape == qicad::schematic::LabelShape::Round);
    CHECK_EQ(*texts[4].length, 2.54);

    const auto box = all_of<qicad::schematic::TextBoxItem>(s.items()).at(0);
    CHECK((box.size == qicad::Vector2d{10, 5}));
    CHECK((*box.margins == qicad::Margins{1, 1, 1, 1}));
    const auto table = all_of<qicad::schematic::TableItem>(s.items()).at(0);
    CHECK_EQ(*table.columnCount, 2);
    CHECK_EQ(*table.border->header, true);
    CHECK((table.columnWidths == std::vector<double>{10, 20}));
    REQUIRE(table.cells.size() == 2U);
    CHECK_EQ(table.cells[1].text.text, std::string("B"));
    CHECK((*table.cells[1].span == qicad::CellSpan{1, 1}));
    const auto img = all_of<qicad::schematic::ImageItem>(s.items()).at(0);
    CHECK_EQ(*img.scale, 1.5);
    CHECK_EQ(img.data.size(), 2U);
    const auto area = all_of<qicad::schematic::RuleAreaItem>(s.items()).at(0);
    REQUIRE(qicad::holdsAlternative<qicad::geo::BRep2d>(area.boundary.shape));
    CHECK_EQ(qicad::get<qicad::geo::BRep2d>(area.boundary.shape).loops.at(0).edges.size(), 2U);  // three points
    CHECK_EQ(*area.inBom, true);

    const auto symbol = all_of<qicad::schematic::SymbolInstanceItem>(s.items()).at(0);
    CHECK_EQ(*symbol.bodyStyle, 0);
    CHECK(symbol.mirror->x && symbol.mirror->y);
    CHECK_EQ(symbol.inPositionFiles, true);
    REQUIRE(symbol.pins.size() == 2U);
    CHECK_EQ(*symbol.pins[1].alternate, std::string("ALT"));
    REQUIRE(!symbol.instances.empty() && symbol.instances.size() == 1U);
    const auto& project = symbol.instances.at(0);
    CHECK_EQ(project.name, std::string("test"));
    CHECK_EQ(*project.paths.at(0).reference, std::string("R1"));
    REQUIRE(project.paths.at(0).variants.size() == 1U);
    CHECK_EQ(project.paths.at(0).variants[0].name, std::string("Lite"));
    CHECK_EQ(*project.paths.at(0).variants[0].dnp, true);
    CHECK(project.paths.at(0).extra.empty());
    CHECK_EQ(symbol.customProperties.at(0).value, std::string("ACME"));

    const auto sheet = all_of<qicad::schematic::SheetItem>(s.items()).at(0);
    CHECK_EQ(*sheet.sheetName(), std::string("Child"));
    CHECK_EQ(*sheet.sheetFile(), std::string("child.kicad_sch"));
    REQUIRE(sheet.pins.size() == 1U);
    CHECK(sheet.pins[0].shape == qicad::schematic::LabelShape::Input);
    CHECK_EQ(*sheet.instances.at(0).paths.at(0).page, std::string("2"));

    const auto chain = all_of<qicad::schematic::NetChainItem>(s.items()).at(0);
    CHECK_EQ(chain.from->reference, std::string("R1"));
    CHECK_EQ(chain.to->pin, std::string("2"));
    CHECK_EQ(*chain.netClass, std::string("Fast"));
    CHECK_EQ(chain.nets.size(), 2U);
    CHECK(rawLists(s.items(), "embedded_files").empty());
    REQUIRE(!s.embeddedFiles().empty() && s.embeddedFiles().size() == 3U);
    const auto& bare = qicad::get<qicad::EmbeddedFile>(s.embeddedFiles().at(0));
    CHECK_EQ(bare.name, std::string("x"));
    CHECK(bare.type == qicad::EmbeddedFileType::Other);
    CHECK(!bare.data.has_value());
    const auto& font = qicad::get<qicad::EmbeddedFile>(s.embeddedFiles().at(1));
    CHECK(font.type == qicad::EmbeddedFileType::Font);
    CHECK((*font.data == qicad::StringList{"KLUv/QBYaQAA", "AAAA"}));
    CHECK_EQ(*font.checksum, std::string("0123ABCD"));
    // An unsupported record is preserved as it is.
    CHECK(qicad::holdsAlternative<qicad::Unrecognized>(s.embeddedFiles().at(2)));
    REQUIRE(!s.sheetInstances().empty() && s.sheetInstances().size() == 1U);
    CHECK_EQ(s.sheetInstances().at(0).path, std::string("/"));
}

TEST_CASE("schematic: items of several types keep document order") {
    const auto parsed = qicad::Schematic::parse(fixture("full.kicad_sch"));
    REQUIRE_OK(parsed);
    const qicad::Schematic& s = *parsed;
    const std::vector<const qicad::schematic::Item*> found = s.items({qicad::schematic::ItemType::Wire, qicad::schematic::ItemType::SymbolInstance}).pointers();
    std::vector<const qicad::schematic::Item*> expected;
    for (const auto& item : s.items()) {
        if (qicad::holdsAlternative<qicad::schematic::ItemOfType<qicad::schematic::ItemType::Wire>>(item) ||
            qicad::holdsAlternative<qicad::schematic::ItemOfType<qicad::schematic::ItemType::SymbolInstance>>(item)) {
            expected.push_back(&item);
        }
    }
    REQUIRE(!found.empty());
    CHECK(found == expected);
    CHECK(s.items(std::vector<qicad::schematic::ItemType>{}).empty());
    CHECK(s.itemsIf([&](const qicad::schematic::Item& item) { return std::ranges::find(found, &item) != found.end(); }).pointers() == found);
    CHECK(s.itemsIf([](const qicad::schematic::Item&) { return false; }).empty());
}

TEST_CASE("schematic: items of one type are strongly typed") {
    const auto parsed = qicad::Schematic::parse(fixture("full.kicad_sch"));
    REQUIRE_OK(parsed);
    const qicad::Schematic& s = *parsed;
    const auto wires = s.items<qicad::schematic::ItemType::Wire>();
    const auto expected = all_of<qicad::schematic::WireItem>(s.items());
    REQUIRE(wires.size() == expected.size());
    std::size_t i = 0;
    for (const qicad::schematic::WireItem& item : wires) {
        CHECK(item == expected.at(i++));
    }
    static_assert(std::is_same_v<qicad::schematic::ItemOfType<qicad::schematic::ItemType::Sheet>, qicad::schematic::SheetItem>);
    static_assert(std::is_same_v<qicad::schematic::ItemOfType<qicad::schematic::ItemType::Unrecognized>, qicad::Unrecognized>);
    CHECK_EQ(s.items<qicad::schematic::ItemType::SymbolInstance>().size(), all_of<qicad::schematic::SymbolInstanceItem>(s.items()).size());
}

TEST_CASE("schematic: round trip is lossless") {
    const auto first = qicad::Schematic::parse(fixture("full.kicad_sch"));
    REQUIRE_OK(first);
    const auto text = first->serialize();
    REQUIRE_OK(text);
    const auto second = qicad::Schematic::parse(*text);
    REQUIRE_OK(second);
    CHECK(*first == *second);
    const auto again = second->serialize();
    REQUIRE_OK(again);
    CHECK_EQ(*again, *text);
    for (const std::string_view piece :
         {std::string_view("(pin passive line"), std::string_view("(alternate \"ALT\" input inverted)"), std::string_view("(power local)"),
          std::string_view("(body_styles demorgan \"Alt\")"), std::string_view("(href \"https://example.com\")"),
          std::string_view("(data iVBORw0KGgo AAAANSUhEUg==)"), std::string_view("(variant (name \"Lite\") (dnp yes))"),
          std::string_view("(data | KLUv/QBYaQAA AAAA |)"), std::string_view("(type hologram)"), std::string_view("(custom_property \"bus\" \"I2C\")")}) {
        CHECK(test::flat(*text).find(piece) != std::string::npos);
    }
}

TEST_CASE("schematic: an empty list is the same as none") {
    const auto empty = qicad::Schematic::parse(sch("(lib_symbols) (sheet_instances) (embedded_files)"));
    REQUIRE_OK(empty);
    const auto none = qicad::Schematic::parse(sch(""));
    REQUIRE_OK(none);
    CHECK(empty->librarySymbols().empty());
    CHECK(*empty == *none);
    const auto text = empty->serialize();
    REQUIRE_OK(text);
    CHECK(text->find("(lib_symbols") == std::string::npos);  // an empty list is not written
    CHECK(text->find("(sheet_instances") == std::string::npos);
}

TEST_CASE("schematic: colours round-trip their digits") {
    // Alpha is held as a float; it is written in its shortest form, so a value
    // with no exact binary form reads back and writes out as it was.
    const auto s = qicad::Schematic::parse(sch("(junction (at 0 0) (diameter 0) (color 12 34 56 0.6) " + U + ")"));
    REQUIRE_OK(s);
    const auto junction = qicad::get<qicad::schematic::JunctionItem>(s->items().at(0));
    CHECK((*junction.color == qicad::Color4f(12, 34, 56, 0.6f)));
    const auto text = s->serialize();
    REQUIRE_OK(text);
    CHECK(text->find("(color 12 34 56 0.6)") != std::string::npos);
}

TEST_CASE("schematic: field validation") {
    using qicad::ErrorCode;
    expectError(sch("(junction (diameter 1) " + U + ")"), ErrorCode::MissingRequiredField, "(at ...)");
    expectError(sch("(wire (pts (xy 0 0)) " + U + ")"), ErrorCode::InvalidDimensions, "two xy points");
    expectError(sch("(wire (pts (xy 0 0) (xy 1 1)))"), ErrorCode::MissingRequiredField, "(uuid ...)");
    expectError(sch("(global_label \"X\" (at 0 0 0) " + U + ")"), ErrorCode::MissingRequiredField, "(shape ...)");
    expectError(sch("(global_label \"X\" (shape sideways) (at 0 0 0) " + U + ")"), ErrorCode::InvalidValue, "sideways");
    expectError(sch("(sheet (at 0 0) (size 1 1) " + U + " (pin \"P\" diamond (at 0 0 0) " + U + "))"), ErrorCode::InvalidValue,
                "diamond");  // sheet pins use the first five shapes
    expectError(sch("(label \"X\" (at 0 0) " + U + ")"), ErrorCode::InvalidDimensions, "label[0]/at");
    expectError(sch("(sheet (at 0 0 0) (size 1 1) " + U + ")"), ErrorCode::InvalidDimensions, "sheet[0]/at");
    expectError(sch(placed("(mirror z)")), ErrorCode::InvalidValue, "\"z\"");
    expectError(sch(placed("(pin \"1\" " + U + " (number \"1\"))")), ErrorCode::InvalidValue, "exactly");
    expectError(sch("(symbol (lib_id \"L:S\") (at 0 0 0) " + U + ")"), ErrorCode::MissingRequiredField, "(unit ...)");
    expectError(sch(placed("(instances (path \"/x\"))")), ErrorCode::InvalidValue, "(project ...)");
    expectError(sch(placed("(instances (project \"p\" (path \"x\" (reference \"R\"))))")), ErrorCode::InvalidValue, "must begin with '/'");
    expectError(sch("(bezier (pts (xy 0 0) (xy 1 1) (xy 2 2)) " + U + ")"), ErrorCode::InvalidDimensions, "exactly four");
    expectError(sch("(polyline (pts (xy 0 0)) " + U + ")"), ErrorCode::InvalidDimensions, "two or more");
    expectError(sch("(ellipse (center 0 0) (major_radius 1) (minor_radius 1) " + U + ")"), ErrorCode::MissingRequiredField, "(rotation_angle ...)");
    expectError(sch("(polyline (pts (xy 0 0) (xy 1 1)) (start_shape barb) " + U + ")"), ErrorCode::InvalidValue, "barb");
    expectError(sch("(image (at 0 0) " + U + " (data \"quoted\"))"), ErrorCode::InvalidValue, "base64");
    expectError(sch("(rule_area (dnp no))"), ErrorCode::MissingRequiredField, "(polyline ...)");
    expectError(sch("(rule_area (polyline (pts (xy 0 0) (xy 1 1))) (polyline (pts (xy 0 0) (xy 1 1))))"), ErrorCode::DuplicateEntry, "polyline");
    expectError(sch("(lib_symbols (symbol \"L:S\" (power somewhere)))"), ErrorCode::InvalidValue, "somewhere");
    expectError(sch("(lib_symbols (symbol \"L:S\" (symbol \"S_1_1\" (pin passive squiggle))))"), ErrorCode::InvalidValue, "squiggle");
    expectError(sch("(lib_symbols (symbol \"L:S\") (symbol \"L:S\"))"), ErrorCode::DuplicateEntry, "L:S");
    expectError(sch("(wire (pts (xy 0 0) (xy 1 1)) (custom_property \"only-name\") " + U + ")"), ErrorCode::InvalidDimensions, "custom_property");
    // The assembly flags are explicit yes/no, never presence forms.
    expectError(sch("(symbol (lib_id \"L:S\") (at 0 0 0) (in_bom) " + U + ")", "20250101"), ErrorCode::InvalidDimensions, "in_bom");
    expectError(sch("(paper \"A4\") (paper \"A3\")"), ErrorCode::DuplicateEntry, "paper");
    expectError("(kicad_sch (version 20261130))", ErrorCode::MissingRequiredField, "root (uuid ...)");
    // Values out of range are retained, not rejected.
    CHECK(qicad::Schematic::parse(sch("(junction (at 0 0) (diameter -1) (color 999 0 0 7) " + U + ")")).has_value());
}

TEST_CASE("schematic: booleans follow the version rules") {
    using qicad::ErrorCode;
    // Bare hide in pin_names, pin_numbers and library pins before 20241004 only.
    const auto old =
        qicad::Schematic::parse(sch("(lib_symbols (symbol \"L:S\" (pin_names hide) (pin_numbers hide) "
                                    "(symbol \"S_1_1\" (pin input line hide))))",
                                    "20240901"));
    REQUIRE_OK(old);
    const auto& library = qicad::get<qicad::Symbol>(old->librarySymbols().at(0));
    CHECK(*library.pinNames()->hide && *library.pinNumbers()->hide);
    expectError(sch("(lib_symbols (symbol \"L:S\" (pin_names (hide))))"), ErrorCode::InvalidDimensions, "hide");
    // Property hide is never a presence form; show_name, do_not_autoplace and locked may be.
    expectError(sch(placed("(property \"R\" \"1\" (at 0 0 0) (hide))")), ErrorCode::InvalidDimensions, "hide");
    CHECK(qicad::Schematic::parse(sch(placed("(property \"R\" \"1\" (at 0 0 0) (show_name) (do_not_autoplace))"))).has_value());
    CHECK(qicad::Schematic::parse(sch("(wire (pts (xy 0 0) (xy 1 1)) (locked) " + U + ")")).has_value());
}

TEST_CASE("schematic: defined upgrades are applied on read") {
    // page -> paper (20200506), literal ~ (20250318), unconnected (20210123),
    // field id (20220929), text box start/end (20220328).
    const auto s =
        qicad::Schematic::parse(sch("(page \"A3\")\n"
                                    "(lib_symbols (symbol \"L:S\" (property \"Value\" \"~\" (at 0 0 0) (id 1))\n"
                                    "  (symbol \"S_1_1\" (pin unconnected line (name \"~\") (number \"~\")))))\n"
                                    "(text_box \"T\" (start 1 2) (end 11 7) " +
                                        U + ")",
                                    "20200401"));
    REQUIRE_OK(s);
    CHECK_EQ(qicad::get<std::string>(s->pageSetup()->size), std::string("A3"));
    const auto& library = qicad::get<qicad::Symbol>(s->librarySymbols().at(0));
    const auto prop = all_of<qicad::schematic::Property>(library.items()).at(0);
    CHECK_EQ(prop.text.text, std::string(""));
    CHECK(prop.extra.empty());  // legacy id dropped
    const auto pin = all_of<qicad::schematic::LibraryPin>(all_of<qicad::schematic::SymbolBody>(library.items()).at(0).items).at(0);
    CHECK(pin.type == qicad::schematic::PinElectricalType::NoConnect);
    CHECK_EQ(pin.name->text.text, std::string(""));
    const auto box = all_of<qicad::schematic::TextBoxItem>(s->items()).at(0);
    CHECK((box.position() == qicad::geo::RigidTransform{{1, 2}, qicad::Angled::degrees(0.0)}));
    CHECK((box.size == qicad::Vector2d{10, 5}));

    // The first format's sheet fields are the sheet name and file.
    const auto first =
        qicad::Schematic::parse(sch("(sheet (at 0 0) (size 1 1) (property \"Field0\" \"Child\" (at 0 0 0)) "
                                    "(property \"Field1\" \"child.kicad_sch\" (at 0 0 0)))",
                                    "20200310"));
    REQUIRE_OK(first);
    const auto sheet = all_of<qicad::schematic::SheetItem>(first->items()).at(0);
    CHECK_EQ(*sheet.sheetName(), std::string("Child"));
    CHECK_EQ(*sheet.sheetFile(), std::string("child.kicad_sch"));
}

TEST_CASE("schematic: UUIDs are allocated for files that predate them") {
    const auto old = qicad::Schematic::parse("(kicad_sch (version 20210101) (wire (pts (xy 0 0) (xy 1 1))) (junction (at 0 0)))");
    REQUIRE_OK(old);
    REQUIRE(old->rootSheetId().has_value());
    CHECK(canonicalUuid(*old->rootSheetId()));
    const auto wire = all_of<qicad::schematic::WireItem>(old->items()).at(0);
    CHECK(canonicalUuid(*wire.uuid));
    CHECK(*wire.uuid != *old->rootSheetId());
    CHECK(canonicalUuid(*all_of<qicad::schematic::JunctionItem>(old->items()).at(0).uuid()));

    // Junction UUIDs came later than other items.
    const auto mid = qicad::Schematic::parse(sch("(junction (at 0 0))", "20211001"));
    REQUIRE_OK(mid);
    CHECK(all_of<qicad::schematic::JunctionItem>(mid->items()).at(0).uuid().has_value());
    expectError(sch("(junction (at 0 0))", "20211123"), qicad::ErrorCode::MissingRequiredField, "(uuid ...)");

    // 20210126 duplicated the symbol's UUID into its pins: they are regenerated.
    const auto dup = qicad::Schematic::parse(sch("(symbol (lib_id \"L:S\") (at 0 0 0) " + U + " (pin \"1\" " + U + "))", "20210126"));
    REQUIRE_OK(dup);
    const auto sym = all_of<qicad::schematic::SymbolInstanceItem>(dup->items()).at(0);
    CHECK(*sym.pins.at(0).uuid != *sym.uuid());
    CHECK(canonicalUuid(*sym.pins.at(0).uuid));
}

namespace {

    // 1x1 images written by an independent encoder (PIL).
    // PNG with pHYs 3780 pixels per metre (37.8 px/cm: P = 96, Pold = 94).
    const std::string PNG_96 = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAACXBIWXMAAA7EAAAOxAGVKw4bAAAADElEQVR4nGP4z8AAAAMBAQDJ/pLvAAAAAElFTkSuQmCC";
    // PNG with pHYs 5000 x 5000 and unit 0: an aspect ratio only, so no resolution.
    const std::string PNG_ASPECT = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAACXBIWXMAABOIAAATiADUjTm+AAAADElEQVR4nGP4z8AAAAMBAQDJ/pLvAAAAAElFTkSuQmCC";
    // PNG without resolution (P = Pold = 300).
    const std::string PNG_NONE = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAADElEQVR4nGP4z8AAAAMBAQDJ/pLvAAAAAElFTkSuQmCC";
    // JPEG with JFIF density 150 dots per inch (P = Pold = 150).
    const std::string JPEG_150 =
        "/9j/4AAQSkZJRgABAQEAlgCWAAD/2wBDAAgGBgcGBQgHBwcJCQgKDBQNDAsLDBkSEw8UHRofHh0aHBwgJC4nICIsIxwcKDcpLDAxNDQ0Hyc5PTgy"
        "PC4zNDL/2wBDAQkJCQwLDBgNDRgyIRwhMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjIyMjL/wAARCAABAAED"
        "ASIAAhEBAxEB/8QAHwAAAQUBAQEBAQEAAAAAAAAAAAECAwQFBgcICQoL/8QAtRAAAgEDAwIEAwUFBAQAAAF9AQIDAAQRBRIhMUEGE1FhByJxFDKB"
        "kaEII0KxwRVS0fAkM2JyggkKFhcYGRolJicoKSo0NTY3ODk6Q0RFRkdISUpTVFVWV1hZWmNkZWZnaGlqc3R1dnd4eXqDhIWGh4iJipKTlJWWl5iZ"
        "mqKjpKWmp6ipqrKztLW2t7i5usLDxMXGx8jJytLT1NXW19jZ2uHi4+Tl5ufo6erx8vP09fb3+Pn6/8QAHwEAAwEBAQEBAQEBAQAAAAAAAAECAwQF"
        "BgcICQoL/8QAtREAAgECBAQDBAcFBAQAAQJ3AAECAxEEBSExBhJBUQdhcRMiMoEIFEKRobHBCSMzUvAVYnLRChYkNOEl8RcYGRomJygpKjU2Nzg5"
        "OkNERUZHSElKU1RVVldYWVpjZGVmZ2hpanN0dXZ3eHl6goOEhYaHiImKkpOUlZaXmJmaoqOkpaanqKmqsrO0tba3uLm6wsPExcbHyMnK0tPU1dbX"
        "2Nna4uPk5ebn6Onq8vP09fb3+Pn6/9oADAMBAAIRAxEAPwDi6KKK+ZP3E//Z";

    /// The scale an image reads back with from a file of `version`.
    std::optional<double> imageScale(const std::string& data, const std::string& version, const std::string& scale = "2") {
        // Split the data into two chunks: they are concatenated before decoding.
        const std::string chunks = data.substr(0, 4) + " " + data.substr(4);
        const auto s =
            qicad::Schematic::parse(sch("(image (at 0 0)" + (scale.empty() ? "" : " (scale " + scale + ")") + " " + U + " (data " + chunks + "))", version));
        if (!s) {
            test::fail(__FILE__, __LINE__, s.error().message);
            return std::nullopt;
        }
        return all_of<qicad::schematic::ImageItem>(s->items()).at(0).scale;
    }

    bool near(std::optional<double> value, double expected) {
        return value && std::abs(*value - expected) < 1e-12;
    }

}  // namespace

TEST_CASE("schematic: image scales are converted to keep the displayed size") {
    // Through 20230121 the scale assumed 300 PPI: S x P / 300.
    CHECK(near(imageScale(PNG_96, "20230121"), 2.0 * 96 / 300));
    CHECK(near(imageScale(PNG_96, "20230121", ""), 96.0 / 300));  // a missing scale is 1
    // A converted scale of exactly 1 is omitted.
#ifdef QICAD_TEST_JPEG
    CHECK(!imageScale(JPEG_150, "20230121").has_value());  // 2 x 150 / 300
#endif
    // Then until 20260623 it used the truncated historical PPI: S x P / Pold.
    CHECK(near(imageScale(PNG_96, "20230122"), 2.0 * 96 / 94));
    CHECK(near(imageScale(PNG_96, "20260622"), 2.0 * 96 / 94));
#ifdef QICAD_TEST_JPEG
    CHECK(near(imageScale(JPEG_150, "20250101"), 2.0));
#endif
    // No resolution means 300 PPI, so nothing changes.
    CHECK(near(imageScale(PNG_NONE, "20200601"), 2.0));
    CHECK(near(imageScale(PNG_NONE, "20250101"), 2.0));
    CHECK(!imageScale(PNG_NONE, "20200601", "").has_value());
    CHECK(!imageScale(PNG_NONE, "20200601", "1").has_value());
    // pHYs unit 0 is treated as absent, whatever its values.
    CHECK(near(imageScale(PNG_ASPECT, "20230121"), 2.0));
    CHECK(near(imageScale(PNG_ASPECT, "20250101"), 2.0));
    // From 20260623 the stored scale is current.
    CHECK(near(imageScale(PNG_96, "20260623"), 2.0));
    // An image no decoder can read keeps its stored scale.
    CHECK(near(imageScale("AAAAAAAA", "20230121"), 2.0));
    CHECK(near(imageScale("AAAAAAAA", "20230121", "1"), 1.0));

    // A whole old file converts and is written in the current format; its
    // fixture image is a truncated PNG, so its scale is kept.
    const auto old = qicad::Schematic::parse(fixture("full.kicad_sch").replace(fixture("full.kicad_sch").find("(version 20261130)"), 18, "(version 20210701)"));
    REQUIRE_OK(old);
    CHECK_EQ(*all_of<qicad::schematic::ImageItem>(old->items()).at(0).scale, 1.5);
    CHECK(old->validate().empty());
    const auto written = old->serialize();
    REQUIRE_OK(written);
    CHECK(written->find("(version 20261130)") != std::string::npos);
    // The converted scale is written, and not converted again on reading.
    const auto reread = qicad::Schematic::parse(sch("(image (at 0 0) (scale 2) " + U + " (data " + PNG_96 + "))", "20230121"));
    REQUIRE_OK(reread);
    const auto again = qicad::Schematic::parse(*reread->serialize());
    REQUIRE_OK(again);
    CHECK(near(all_of<qicad::schematic::ImageItem>(again->items()).at(0).scale, 2.0 * 96 / 300));
}

TEST_CASE("schematic: image angles and opacity") {
    const auto readImage = [](const std::string& members) {
        const auto s = qicad::Schematic::parse(sch("(image (at 0 0) " + members + " " + U + " (data " + PNG_NONE + "))"));
        if (!s) {
            test::fail(__FILE__, __LINE__, s.error().message);
            return std::optional<qicad::schematic::ImageItem>{};
        }
        return std::optional<qicad::schematic::ImageItem>(all_of<qicad::schematic::ImageItem>(s->items()).at(0));
    };
    const auto plain = readImage("");
    REQUIRE(plain.has_value());
    CHECK(near(plain->position().angle.degrees(), 0.0));
    CHECK(!plain->opacity.has_value());
    const auto turned = readImage("(rotate 90) (opacity 0.5)");
    REQUIRE(turned.has_value());
    CHECK(near(turned->position().angle.degrees(), 90.0));
    CHECK(near(turned->opacity, 0.5));
    // Opacity is clamped to 0..1.
    CHECK_EQ(*readImage("(opacity 2)")->opacity, 1.0);
    CHECK_EQ(*readImage("(opacity -1)")->opacity, 0.0);
    // Angles and opacities are written, and KiCad 10's format has neither: a
    // quarter turn is written by turning its pixels, anything else is refused.
    const qicad::WriteOptions ten{.allowVersionDowngrade = true, .release = qicad::KiCadRelease::V10};
    const auto both = qicad::Schematic::parse(sch("(image (at 0 0) (rotate 30) (opacity 0.5) " + U + " (data " + PNG_NONE + "))"));
    REQUIRE_OK(both);
    const auto same = qicad::Schematic::parse(*both->serialize());
    REQUIRE_OK(same);
    CHECK(near(all_of<qicad::schematic::ImageItem>(same->items()).at(0).position().angle.degrees(), 30.0));
    CHECK(near(all_of<qicad::schematic::ImageItem>(same->items()).at(0).opacity, 0.5));
    const auto quarter = qicad::Schematic::parse(sch("(image (at 0 0) (rotate 90) " + U + " (data " + PNG_NONE + "))"));
    REQUIRE_OK(quarter);
    CHECK(quarter->compatibility(qicad::KiCadRelease::V10).refused.empty());
    const auto written = quarter->serialize(ten);
    REQUIRE_OK(written);
    CHECK(written->find("(rotate") == std::string::npos);
    const auto reread = qicad::Schematic::parse(*written);
    REQUIRE_OK(reread);
    CHECK(near(all_of<qicad::schematic::ImageItem>(reread->items()).at(0).position().angle.degrees(), 0.0));
    const auto faded = qicad::Schematic::parse(sch("(image (at 0 0) (opacity 0.5) " + U + " (data " + PNG_NONE + "))"));
    REQUIRE_OK(faded);
    const auto refused = faded->compatibility(qicad::KiCadRelease::V10).refused;
    REQUIRE(refused.size() == 1U);
    CHECK(refused[0].message.find("show what is behind them") != std::string::npos);
    const auto skewed = qicad::Schematic::parse(sch("(image (at 0 0) (rotate 30) " + U + " (data " + PNG_NONE + "))"));
    REQUIRE_OK(skewed);
    const auto alsoRefused = skewed->compatibility(qicad::KiCadRelease::V10).refused;
    REQUIRE(alsoRefused.size() == 1U);
    CHECK(alsoRefused[0].message.find("quarter turn") != std::string::npos);
    // An opacity of 1 is left out, as absent.
    const auto full = qicad::Schematic::parse(sch("(image (at 0 0) (opacity 1) " + U + " (data " + PNG_NONE + "))"));
    REQUIRE_OK(full);
    const auto plainWritten = full->serialize();
    REQUIRE_OK(plainWritten);
    CHECK(plainWritten->find("opacity") == std::string::npos);
}

TEST_CASE("schematic: pin metadata on placed pins and sheet pins") {
    const auto s = qicad::Schematic::parse(
        sch("(lib_symbols (symbol \"L:S\" (pin input line (name \"N\") (number \"1\") (custom_property \"k\" \"lib\"))))\n" +
                placed("(pin \"1\" (uuid \"a0000000-0000-4000-8000-0000000000bc\") (custom_property \"k\" \"placed\") (alternate \"A\"))") + "\n" +
                "(sheet (at 0 0) (size 10 10) (exclude_from_sim no) (in_bom yes) (on_board yes) " + U +
                " (pin \"P\" input (at 1 2 0) (uuid \"a0000000-0000-4000-8000-0000000000bd\") (custom_property \"k\" \"port\")))",
            "20261130"));
    REQUIRE_OK(s);
    // The placed pin keeps its UUID, its alternate and its own metadata.
    const auto placedPin = all_of<qicad::schematic::SymbolInstanceItem>(s->items()).at(0);
    CHECK_EQ(placedPin.pins.size(), 1U);
    CHECK_EQ(placedPin.pins.at(0).customProperties.size(), 1U);
    CHECK_EQ(placedPin.pins.at(0).customProperties.at(0).name, std::string("k"));
    CHECK_EQ(placedPin.pins.at(0).customProperties.at(0).value, std::string("placed"));
    CHECK_EQ(placedPin.pins.at(0).alternate, std::optional<std::string>("A"));
    CHECK(placedPin.pins.at(0).uuid.has_value());
    // A sheet port keeps the metadata after its geometry and effects.
    const auto sheet = all_of<qicad::schematic::SheetItem>(s->items()).at(0);
    CHECK_EQ(sheet.pins.size(), 1U);
    CHECK_EQ(sheet.pins.at(0).customProperties.size(), 1U);
    CHECK_EQ(sheet.pins.at(0).customProperties.at(0).value, std::string("port"));
    // They are written as they were read.
    const auto written = s->serialize();
    REQUIRE_OK(written);
    const auto reread = qicad::Schematic::parse(*written);
    REQUIRE_OK(reread);
    CHECK(all_of<qicad::schematic::SymbolInstanceItem>(reread->items()).at(0).pins == placedPin.pins);
    CHECK(all_of<qicad::schematic::SheetItem>(reread->items()).at(0).pins.at(0).customProperties == sheet.pins.at(0).customProperties);
    // KiCad 10's format has no place for them.
    CHECK(!s->compatibility(qicad::KiCadRelease::V10).exact());
}

TEST_CASE("schematic: old overbar notation is converted") {
    const auto s =
        qicad::Schematic::parse(sch("(lib_symbols (symbol \"L:S\" (property \"Value\" \"~Q\" (at 0 0 0)) (property \"Note\" \"~N~\" (at 0 0 0))\n"
                                    "  (symbol \"S_1_1\" (text \"~T~x\" (at 0 0 0)) (pin input line (name \"~CLK~\") (number \"~\")))))\n"
                                    "(text \"~RESET~ and ~CS\" (at 0 0 0) " +
                                        U +
                                        ")\n"
                                        "(label \"~WR\" (at 0 0 0) " +
                                        U +
                                        ")\n"
                                        "(global_label \"a~~b ~{x} ~A) ~B}\" (shape input) (at 0 0 0) " +
                                        U +
                                        ")\n"
                                        "(text \"~{done}\" (at 0 0 0) " +
                                        U +
                                        ")\n"
                                        "(sheet (at 0 0) (size 1 1) " +
                                        U + " (pin \"~EN\" input (at 0 0 0) " + U +
                                        "))\n"
                                        "(bus_alias \"~BUS\" (members \"~D0\"))\n" +
                                        placed("(property \"Reference\" \"~X\" (at 0 0 0)) (property \"Value\" \"~\" (at 0 0 0))"),
                                    "20210101"));
    REQUIRE_OK(s);
    const auto texts = all_of<qicad::schematic::TextItem>(s->items());
    CHECK_EQ(texts[0].text.text, std::string("~{RESET} and ~{CS}"));
    CHECK_EQ(texts[1].text.text, std::string("~{WR}"));
    CHECK_EQ(texts[2].text.text, std::string("a~b ~{{x}} ~{A}) ~{B}}"));
    CHECK_EQ(texts[3].text.text, std::string("~{done}"));  // already the new notation
    CHECK_EQ(all_of<qicad::schematic::SheetItem>(s->items()).at(0).pins.at(0).text.text, std::string("~{EN}"));
    const auto alias = all_of<qicad::schematic::BusAliasItem>(s->items()).at(0);
    CHECK_EQ(alias.name, std::string("~{BUS}"));
    CHECK_EQ(alias.members.at(0), std::string("~{D0}"));

    const auto& library = qicad::get<qicad::Symbol>(s->librarySymbols().at(0));
    const auto props = all_of<qicad::schematic::Property>(library.items());
    CHECK_EQ(props[0].text.text, std::string("~{Q}"));
    CHECK_EQ(props[1].text.text, std::string("~N~"));  // only Value fields
    const auto body = all_of<qicad::schematic::SymbolBody>(library.items()).at(0);
    CHECK_EQ(all_of<qicad::schematic::TextItem>(body.items).at(0).text.text, std::string("~{T}x"));
    const auto pin = all_of<qicad::schematic::LibraryPin>(body.items).at(0);
    CHECK_EQ(pin.name->text.text, std::string("~{CLK}"));
    CHECK_EQ(pin.number->text.text, std::string(""));  // a lone ~ meant empty
    const auto symbol = all_of<qicad::schematic::SymbolInstanceItem>(s->items()).at(0);
    CHECK_EQ(symbol.properties[0].text.text, std::string("~X"));
    CHECK_EQ(symbol.properties[1].text.text, std::string(""));

    // Text was already in the new notation at 20210606; bus aliases until 20210621.
    const auto mid = qicad::Schematic::parse(sch("(text \"~A~\" (at 0 0 0) " + U + ") (bus_alias \"~B\" (members \"C\"))", "20210610"));
    REQUIRE_OK(mid);
    CHECK_EQ(all_of<qicad::schematic::TextItem>(mid->items()).at(0).text.text, std::string("~A~"));
    CHECK_EQ(all_of<qicad::schematic::BusAliasItem>(mid->items()).at(0).name, std::string("~{B}"));
    const auto later = qicad::Schematic::parse(sch("(bus_alias \"~B\" (members \"C\"))", "20210621"));
    CHECK_EQ(all_of<qicad::schematic::BusAliasItem>(later->items()).at(0).name, std::string("~B"));
}

namespace {

    const std::string ROOT = "a0000000-0000-4000-8000-0000000000aa";
    const std::string SYM = "a0000000-0000-4000-8000-0000000000c1";
    const std::string SHEET = "a0000000-0000-4000-8000-0000000000d1";

    /// A placed symbol with the given UUID and Value field.
    std::string symbolWithUuid(const std::string& uuid, const std::string& more = "") {
        return "(symbol (lib_id \"L:S\") (at 10 20 0) (unit 1) (body_style 0) (exclude_from_sim no) (in_bom yes) "
               "(on_board yes) (in_pos_files yes) (dnp no) (uuid \"" +
               uuid +
               "\") "
               "(property \"Reference\" \"R?\" (at 0 0 0)) (property \"Value\" \"old\" (at 0 0 0)) " +
               more + ")";
    }

    std::string sheetWithUuid(const std::string& uuid) {
        return "(sheet (at 0 0) (size 1 1) (uuid \"" + uuid + "\") (property \"Sheetname\" \"S\" (at 0 0 0)))";
    }

    const qicad::schematic::Property* field(const qicad::schematic::SymbolInstanceItem& s, const std::string& name) {
        for (const auto& p : s.properties) {
            if (p.name == name) {
                return &p;
            }
        }
        return nullptr;
    }

}  // namespace

TEST_CASE("schematic: legacy symbol_instances move into each symbol") {
    const std::string text = sch(symbolWithUuid(SYM) +
                                     "(symbol_instances"
                                     " (path \"/" +
                                     SYM +
                                     "\" (reference \"R7\") (unit 2) (value \"4k7\") (footprint \"R_0603\"))"
                                     " (path \"/" +
                                     SHEET + "/" + SYM + "\" (reference \"R8\")))",
                                 "20220101");
    const auto read = qicad::Schematic::parse(text, qicad::ReadOptions{.projectName = "proj"});
    REQUIRE_OK(read);
    const qicad::Schematic& s = read->value;
    const auto symbol = all_of<qicad::schematic::SymbolInstanceItem>(s.items()).at(0);
    REQUIRE(!symbol.instances.empty() && symbol.instances.size() == 1U);
    CHECK_EQ(symbol.instances.at(0).name, std::string("proj"));
    const auto& entry = symbol.instances.at(0).paths.at(0);
    CHECK_EQ(entry.path, "/" + ROOT);  // the sheet it is on
    CHECK_EQ(*entry.reference, std::string("R7"));
    CHECK_EQ(*entry.unit, 2);
    CHECK(entry.extra.empty());
    CHECK_EQ(field(symbol, "Value")->text.text, std::string("4k7"));
    const auto* footprint = field(symbol, "Footprint");
    REQUIRE(footprint != nullptr);
    CHECK_EQ(footprint->text.text, std::string("R_0603"));
    CHECK_EQ(*footprint->hide, true);
    CHECK((footprint->position == qicad::geo::RigidTransform{{10, 20}, qicad::Angled::degrees(0.0)}));
    // The entry for a symbol in another file of the hierarchy stays at the root,
    // though one with the same UUID is here, and then the root cannot be written.
    REQUIRE(!s._legacy().symbolInstances().empty() && s._legacy().symbolInstances().size() == 1U);
    CHECK_EQ(*s._legacy().symbolInstances().at(0).reference, std::string("R8"));
    CHECK_EQ(s._legacy().symbolInstances().at(0).path, "/" + ROOT + "/" + SHEET + "/" + SYM);
    const auto refused = s.serialize();
    REQUIRE(!refused);
    CHECK(refused.error().code == qicad::ErrorCode::ConversionRefused);
    CHECK(!s.validate().empty());

    const std::string own = sch(symbolWithUuid(SYM) + "(symbol_instances (path \"/" + SYM + "\" (reference \"R7\") (value \"\")))", "20220101");
    const auto alone = qicad::Schematic::parse(own, qicad::ReadOptions{.projectName = "proj"});
    REQUIRE_OK(alone);
    // An empty value leaves the symbol its own.
    CHECK_EQ(field(all_of<qicad::schematic::SymbolInstanceItem>(alone->value.items()).at(0), "Value")->text.text, std::string("old"));
    const auto written = alone->value.serialize();
    REQUIRE_OK(written);
    CHECK(written->find("(project \"proj\"") != std::string::npos);
    CHECK(written->find("(value") == std::string::npos);

    // Without a project context the project name is empty.
    const auto anonymous = qicad::Schematic::parse(text);
    REQUIRE_OK(anonymous);
    CHECK_EQ(all_of<qicad::schematic::SymbolInstanceItem>(anonymous->items()).at(0).instances.at(0).name, std::string(""));

    // A current file keeps its store as it is.
    const auto current = qicad::Schematic::parse(sch(symbolWithUuid(SYM) + "(symbol_instances (path \"/" + SYM + "\" (reference \"R1\")))"));
    REQUIRE_OK(current);
    CHECK_EQ(current->_legacy().symbolInstances().size(), 1U);
    CHECK(all_of<qicad::schematic::SymbolInstanceItem>(current->items()).at(0).instances.empty());
}

TEST_CASE("schematic: root sheet_instances move into each sheet") {
    const std::string store = "(sheet_instances (path \"/\" (page \"1\")) (path \"/" + SHEET + "\" (page \"2\")))";
    // Before 20221002 the paths omit the root UUID.
    const auto early = qicad::Schematic::parse(sch(sheetWithUuid(SHEET) + store, "20220101"), qicad::ReadOptions{.projectName = "proj"});
    REQUIRE_OK(early);
    REQUIRE(!early->value.sheetInstances().empty() && early->value.sheetInstances().size() == 1U);
    CHECK_EQ(early->value.sheetInstances().at(0).path, std::string("/"));
    CHECK_EQ(*early->value.sheetInstances().at(0).page, std::string("1"));
    const auto sheet = all_of<qicad::schematic::SheetItem>(early->value.items()).at(0);
    REQUIRE(!sheet.instances.empty());
    CHECK_EQ(sheet.instances.at(0).name, std::string("proj"));
    CHECK_EQ(sheet.instances.at(0).paths.at(0).path, "/" + ROOT);  // the sheet it is on
    CHECK_EQ(*sheet.instances.at(0).paths.at(0).page, std::string("2"));
    CHECK(early->value.serialize().has_value());

    // From 20221002 to 20221110 they are whole.
    const std::string whole = "(sheet_instances (path \"/" + ROOT + "\" (page \"1\")) (path \"/" + ROOT + "/" + SHEET + "\" (page \"2\")))";
    const auto mid = qicad::Schematic::parse(sch(sheetWithUuid(SHEET) + whole, "20221105"));
    REQUIRE_OK(mid);
    REQUIRE(mid->sheetInstances().size() == 1U);
    CHECK_EQ(mid->sheetInstances().at(0).path, std::string("/"));
    CHECK_EQ(all_of<qicad::schematic::SheetItem>(mid->items()).at(0).instances.at(0).paths.at(0).path, "/" + ROOT);

    // From 20221110 the root store is the current form.
    const auto current = qicad::Schematic::parse(sch(sheetWithUuid(SHEET) + store, "20221110"));
    REQUIRE_OK(current);
    CHECK_EQ(current->sheetInstances().size(), 2U);
    CHECK(all_of<qicad::schematic::SheetItem>(current->items()).at(0).instances.empty());
}

TEST_CASE("schematic: historical per-symbol instance data") {
    // 20220404: default_instance values go to the symbol's fields and unit.
    const auto defaulted = qicad::Schematic::parse(
        sch(symbolWithUuid(SYM, "(default_instance (reference \"U1\") (unit 3) (value \"LM358\") (footprint \"SOIC-8\"))"), "20220404"));
    REQUIRE_OK(defaulted);
    const auto symbol = all_of<qicad::schematic::SymbolInstanceItem>(defaulted->items()).at(0);
    CHECK(symbol.extra.empty());
    CHECK_EQ(field(symbol, "Reference")->text.text, std::string("U1"));
    CHECK_EQ(field(symbol, "Value")->text.text, std::string("LM358"));
    CHECK_EQ(field(symbol, "Footprint")->text.text, std::string("SOIC-8"));
    CHECK_EQ(*symbol.unit, 3);
    const auto written = defaulted->serialize();
    REQUIRE_OK(written);
    CHECK(written->find("default_instance") == std::string::npos);

    // Before 20221126 instance entries carried value and footprint.
    const std::string entry = "(instances (project \"p\" (path \"/" + ROOT + "\" (reference \"R1\") (unit 1) (value \"1k\") (footprint \"R_0805\"))))";
    const auto moved = qicad::Schematic::parse(sch(symbolWithUuid(SYM, entry), "20221010"));
    REQUIRE_OK(moved);
    const auto m = all_of<qicad::schematic::SymbolInstanceItem>(moved->items()).at(0);
    CHECK(m.instances.at(0).paths.at(0).extra.empty());
    CHECK_EQ(field(m, "Value")->text.text, std::string("1k"));
    CHECK_EQ(field(m, "Footprint")->text.text, std::string("R_0805"));
    // Instances that need different ones keep them, as the symbol has one field
    // for them all; one with none has the symbol's own.
    const std::string several = "(instances (project \"p\" (path \"/" + ROOT + "/a\" (reference \"R1\") (unit 1) (value \"1k\") (footprint \"R_0805\")) (path \"/" +
                                ROOT + "/b\" (reference \"R2\") (unit 1) (value \"\") (footprint \"R_0805\"))))";
    const auto differing = qicad::Schematic::parse(sch(symbolWithUuid(SYM, several), "20221010"));
    REQUIRE_OK(differing);
    const auto d = all_of<qicad::schematic::SymbolInstanceItem>(differing->items()).at(0);
    CHECK_EQ(field(d, "Value")->text.text, std::string("old"));
    CHECK_EQ(field(d, "Footprint")->text.text, std::string("R_0805"));
    CHECK_EQ(d.instances.at(0).paths.at(0).extra.size(), 1U);
    const auto refused = differing->serialize();
    REQUIRE(!refused);
    CHECK(refused.error().code == qicad::ErrorCode::ConversionRefused);
    // From 20221126 they are unknown members, kept.
    const auto kept = qicad::Schematic::parse(sch(symbolWithUuid(SYM, entry), "20221126"));
    REQUIRE_OK(kept);
    const auto k = all_of<qicad::schematic::SymbolInstanceItem>(kept->items()).at(0);
    CHECK_EQ(k.instances.at(0).paths.at(0).extra.size(), 2U);
    CHECK_EQ(field(k, "Value")->text.text, std::string("old"));
}

TEST_CASE("schematic: an older placed symbol without a body style has the normal one") {
    const std::string placed =
        "(symbol (lib_id \"L:S\") (at 10 20 0) (unit 1) (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp no) (uuid \"" + SYM + "\")";
    const auto old = qicad::Schematic::parse(sch(placed + ")", "20211123"));
    REQUIRE_OK(old);
    CHECK(all_of<qicad::schematic::SymbolInstanceItem>(old->items()).at(0).bodyStyle == 1);
    CHECK(old->serialize().has_value());

    // `convert` is what it was called.
    const auto converted = qicad::Schematic::parse(sch(placed + " (convert 2))", "20250826"));
    REQUIRE_OK(converted);
    CHECK(all_of<qicad::schematic::SymbolInstanceItem>(converted->items()).at(0).bodyStyle == 2);
    CHECK(converted->serialize()->find("convert") == std::string::npos);
    const auto later = qicad::Schematic::parse(sch(placed + " (convert 2))", "20250827"));
    REQUIRE_OK(later);
    CHECK(all_of<qicad::schematic::SymbolInstanceItem>(later->items()).at(0).bodyStyle == 1);

    // The current format requires it.
    expectError(sch(placed + ")"), qicad::ErrorCode::MissingRequiredField, "body_style");
}

TEST_CASE("schematic: variant in_bom is inverted before 20260306") {
    const std::string body =
        symbolWithUuid(SYM, "(instances (project \"p\" (path \"/" + ROOT +
                                "\" (reference \"R1\") (unit 1) (variant (name \"A\") (in_bom yes) (dnp no) (symbol_override \"L:T\")))))");
    const auto variantOf = [](const qicad::Schematic& s) {
        return all_of<qicad::schematic::SymbolInstanceItem>(s.items()).at(0).instances.at(0).paths.at(0).variants.at(0);
    };
    const auto old = qicad::Schematic::parse(sch(body, "20260101"));
    REQUIRE_OK(old);
    const auto v = variantOf(*old);
    // in_bom inverted; dnp and symbol_override kept.
    CHECK_EQ(v.name, std::string("A"));
    CHECK_EQ(*v.inBom, false);
    CHECK_EQ(*v.dnp, false);
    CHECK_EQ(*v.symbolOverride, std::string("L:T"));
    const auto written = old->serialize();
    REQUIRE_OK(written);
    CHECK(test::flat(*written).find("(variant (name \"A\") (dnp no) (in_bom no) (symbol_override \"L:T\"))") != std::string::npos);
    const auto current = qicad::Schematic::parse(sch(body, "20260306"));
    REQUIRE_OK(current);
    CHECK_EQ(*variantOf(*current).inBom, true);
    // The old bit must be a boolean to be inverted.
    expectError(sch(symbolWithUuid(SYM, "(instances (project \"p\" (path \"/x\" (variant (in_bom maybe)))))"), "20260101"), qicad::ErrorCode::InvalidValue,
                "maybe");
}

TEST_CASE("schematic: pin-map overrides on a placed symbol and its variants") {
    using qicad::schematic::PinMapEdit;
    using qicad::schematic::PinMapMode;
    // Members in any order; the last mode and map win; edits keep their order.
    const std::string body = symbolWithUuid(
        SYM, "(pin_map_override (edit \"3\" \"2\") (map \"A\") (mode identity) (map \"SOT\") (mode named_map) (edit \"1\" \"[4,5]\")) "
             "(instances (project \"p\" (path \"/" + ROOT + "\" (reference \"R1\") (unit 1) (variant (name \"V\") (pin_map_override (mode delegate))) "
             "(variant (name \"W\") (pin_map_override (mode library_default))) (variant (name \"X\") (dnp yes)))))");
    const auto parsed = qicad::Schematic::parse(sch(body));
    REQUIRE_OK(parsed);
    const auto symbol = all_of<qicad::schematic::SymbolInstanceItem>(parsed->items()).at(0);
    REQUIRE(symbol.pinMapOverride.has_value());
    CHECK(symbol.pinMapOverride->mode == PinMapMode::NamedMap);
    CHECK_EQ(symbol.pinMapOverride->map, std::string("SOT"));
    CHECK((symbol.pinMapOverride->edits == std::vector<PinMapEdit>{{"3", "2"}, {"1", "[4,5]"}}));
    const auto& variants = symbol.instances.at(0).paths.at(0).variants;
    REQUIRE(variants.size() == 3);
    CHECK(variants[0].pinMapOverride->mode == PinMapMode::Delegate);
    CHECK(variants[1].pinMapOverride->isDefault());
    // Absent: the variant inherits the base override.
    CHECK(!variants[2].pinMapOverride);

    // Written straight after dnp: mode first, then the map, then the edits; a default one not at all.
    const auto written = parsed->serialize();
    REQUIRE_OK(written);
    const std::string flat = test::flat(*written);
    CHECK(flat.find("(dnp no) (pin_map_override (mode named_map) (map \"SOT\") (edit \"3\" \"2\") (edit \"1\" \"[4,5]\"))") != std::string::npos);
    CHECK(flat.find("(variant (name \"V\") (pin_map_override (mode delegate)))") != std::string::npos);
    CHECK(flat.find("(variant (name \"W\"))") != std::string::npos);
    // A map is written only for named_map.
    const auto identity = qicad::Schematic::parse(sch(symbolWithUuid(SYM, "(pin_map_override (map \"A\") (mode identity) (edit \"3\" \"2\"))")));
    REQUIRE_OK(identity);
    const auto rewritten = identity->serialize();
    REQUIRE_OK(rewritten);
    CHECK(test::flat(*rewritten).find("(pin_map_override (mode identity) (edit \"3\" \"2\"))") != std::string::npos);
    // An unknown mode is an error.
    expectError(sch(symbolWithUuid(SYM, "(pin_map_override (mode sideways))")), qicad::ErrorCode::InvalidValue, "sideways");
}

TEST_CASE("schematic: specification clarifications") {
    using qicad::ErrorCode;
    // Field id is inert in every version and is not written.
    const auto withId = qicad::Schematic::parse(sch(placed("(property \"Reference\" \"R1\" (at 0 0 0) (id 0))")));
    REQUIRE_OK(withId);
    CHECK(all_of<qicad::schematic::SymbolInstanceItem>(withId->items()).at(0).properties.at(0).extra.empty());

    // fields_autoplaced accepts the legacy absent-value form.
    const auto autoplaced = qicad::Schematic::parse(sch(placed("(fields_autoplaced)")));
    REQUIRE_OK(autoplaced);
    CHECK_EQ(all_of<qicad::schematic::SymbolInstanceItem>(autoplaced->items()).at(0).fieldsAutoplaced, true);

    // No-connects and bus entries take locked and custom properties too.
    const auto marks = qicad::Schematic::parse(sch("(no_connect (at 0 0) " + U +
                                                   " (locked yes) (custom_property \"a\" \"b\"))"
                                                   "(bus_entry (at 0 0) (size 1 1) " +
                                                   U + " (locked) (custom_property \"c\" \"d\"))"));
    REQUIRE_OK(marks);
    CHECK_EQ(all_of<qicad::schematic::NoConnectItem>(marks->items()).at(0).locked(), true);
    CHECK_EQ(all_of<qicad::schematic::BusEntryItem>(marks->items()).at(0).customProperties.at(0).value, std::string("d"));

    // Library pins have no UUID member: one is kept as unknown data.
    const auto pinUuid = qicad::Schematic::parse(sch("(lib_symbols (symbol \"L:S\" (symbol \"S_1_1\" (pin input line " + U + "))))"));
    REQUIRE_OK(pinUuid);
    const auto& library = qicad::get<qicad::Symbol>(pinUuid->librarySymbols().at(0));
    const auto pin = all_of<qicad::schematic::LibraryPin>(all_of<qicad::schematic::SymbolBody>(library.items()).at(0).items).at(0);
    CHECK_EQ(qicad::get<qicad::Unrecognized>(pin.extra.at(0)).name(), std::string("uuid"));

    // There is no tstamp spelling: it is not a UUID.
    expectError(sch("(junction (at 0 0) (tstamp \"a0000000-0000-4000-8000-0000000000bb\"))"), ErrorCode::MissingRequiredField, "(uuid ...)");
    const auto stamped = qicad::Schematic::parse(sch("(wire (pts (xy 0 0) (xy 1 1)) (tstamp \"t\"))", "20210101"));
    REQUIRE_OK(stamped);
    const auto wire = all_of<qicad::schematic::WireItem>(stamped->items()).at(0);
    CHECK(canonicalUuid(*wire.uuid));
    CHECK_EQ(qicad::get<qicad::Unrecognized>(wire.extra.at(0)).name(), std::string("tstamp"));

    // A legacy text box has no rotation: its text angle becomes 0.
    const auto box = qicad::Schematic::parse(sch("(text_box \"T\" (at 5 5 90) (start 1 2) (end 11 7) " + U + ")", "20220101"));
    REQUIRE_OK(box);
    CHECK((all_of<qicad::schematic::TextBoxItem>(box->items()).at(0).position() == qicad::geo::RigidTransform{{1, 2}, qicad::Angled::degrees(0.0)}));

    // Embedded-file data is delimited by | atoms, joined to the chunks or not.
    const auto joined = qicad::Schematic::parse(sch("(embedded_files (file (name \"m\") (type model) (data |AAAA BBBB|) (checksum \"C\")))"));
    REQUIRE_OK(joined);
    CHECK((*qicad::get<qicad::EmbeddedFile>(joined->embeddedFiles().at(0)).data == qicad::StringList{"AAAA", "BBBB"}));
    expectError(sch("(embedded_files (file (name \"m\") (type model) (data AAAA)))"), ErrorCode::InvalidValue, "delimited by | atoms");
    expectError(sch("(embedded_files (file (name m|n) (type model)))"), ErrorCode::InvalidSyntax, "'|'");
    expectError(sch("(embedded_files (file (name \"m\") (type model) (data | AA$A |)))"), ErrorCode::InvalidValue, "not base64");
}

TEST_CASE("schematic: writer policy and current-file requirements") {
    // A non-cardinal label angle is retained on read but not written strictly.
    const auto odd = qicad::Schematic::parse(sch("(label \"X\" (at 0 0 45) " + U + ")"));
    REQUIRE_OK(odd);
    CHECK_EQ(all_of<qicad::schematic::TextItem>(odd->items()).at(0).position().angle, qicad::Angled::degrees(45.0));
    const auto strict = odd->serialize();
    REQUIRE(!strict);
    CHECK(strict.error().code == qicad::ErrorCode::InvalidValue);
    CHECK(strict.error().message.find("0, 90, 180 or 270") != std::string::npos);
    CHECK(odd->serialize(qicad::WriteOptions{.validation = qicad::Validation::Lenient}).has_value());
    CHECK(qicad::Schematic::parse(sch(placed("", "450"))).has_value());
    CHECK(!(*qicad::Schematic::parse(sch(placed("", "30")))).serialize().has_value());
    CHECK((*qicad::Schematic::parse(sch(placed("", "-90")))).serialize().has_value());

    // Members required in current output are optional in older files, and have
    // the values those gave them.
    const auto older = qicad::Schematic::parse(sch("(symbol (lib_id \"L:S\") (at 0 0 0) " + U + ")", "20250101"));
    REQUIRE_OK(older);
    const auto text = older->serialize();
    REQUIRE_OK(text);
    CHECK(test::flat(*text).find("(unit 1) (body_style 1) (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp no)") !=
          std::string::npos);
}

TEST_CASE("schematic: bold stroke-font thickness becomes the base width") {
    const std::string note = "(text \"N\" (exclude_from_sim no) (at 0 0 0) (effects (font (size 1 1) (thickness 0.32) (bold yes))) " + U + ")";
    const auto thickness = [&](const std::string& version) {
        const auto read = qicad::Schematic::parse(sch(note, version));
        REQUIRE_OK(read);
        return *all_of<qicad::schematic::TextItem>(read->items()).at(0).text.font.thickness;
    };
    CHECK_EQ(thickness("20260825"), 0.2);
    CHECK_EQ(thickness("20260826"), 0.32);
}

TEST_CASE("schematic: fields an older format named otherwise") {
    const std::string fields =
        "(property \"Sim.Enable\" \"0\" (at 0 0 0)) (property \"ki_description\" \"Resistor\" (at 5 5 0))";
    const auto old = qicad::Schematic::parse(sch(symbolWithUuid(SYM, fields) + "(sheet (at 0 0) (size 1 1) (uuid \"" + SHEET +
                                                     "\") (property \"Sheet name\" \"S\" (at 0 0 0)) (property \"Sheet File\" \"s.kicad_sch\" (at 0 0 0)))",
                                                 "20221126"));
    REQUIRE_OK(old);
    const auto symbol = all_of<qicad::schematic::SymbolInstanceItem>(old->items()).at(0);
    CHECK(symbol.excludeFromSimulation);
    CHECK(field(symbol, "Sim.Enable") == nullptr);
    CHECK(field(symbol, "ki_description") == nullptr);
    REQUIRE(field(symbol, "Description") != nullptr);
    CHECK_EQ(field(symbol, "Description")->text.text, std::string("Resistor"));
    const auto sheet = all_of<qicad::schematic::SheetItem>(old->items()).at(0);
    CHECK(sheet.sheetName() == "S");
    CHECK(sheet.sheetFile() == "s.kicad_sch");

    // Later ones use those names for fields of their own.
    const auto later = qicad::Schematic::parse(sch(symbolWithUuid(SYM, fields), "20230808"));
    REQUIRE_OK(later);
    const auto kept = all_of<qicad::schematic::SymbolInstanceItem>(later->items()).at(0);
    CHECK(!kept.excludeFromSimulation);
    CHECK(field(kept, "Sim.Enable") != nullptr);
    CHECK(field(kept, "ki_description") != nullptr);

    // Of a library symbol's two descriptions, the last counts.
    const auto described = [](const std::string& properties) {
        const auto library = qicad::SymbolLibrary::parse("(kicad_symbol_lib (version 20220914) (generator \"test\") (symbol \"A\" " + properties + "))");
        REQUIRE_OK(library);
        std::string out;
        for (const auto& item : qicad::get<qicad::Symbol>(library->symbols().at(0)).items()) {
            if (const auto* property = qicad::getIf<qicad::schematic::Property>(&item)) {
                out += (out.empty() ? "" : ", ") + property->name + " " + property->text.text;
            }
        }
        return out;
    };
    const std::string before = "(property \"ki_description\" \"old\" (at 0 0 0))";
    const std::string after = "(property \"Description\" \"new\" (at 0 0 0))";
    CHECK_EQ(described(before), std::string("Description old"));
    CHECK_EQ(described(before + after), std::string("Description new"));
    CHECK_EQ(described(after + before), std::string("Description old"));
}

TEST_CASE("schematic: versions and the vertical bar") {
    using qicad::ErrorCode;
    expectError(sch("", "20261201"), ErrorCode::UnsupportedVersion, "newer");
    expectError("(kicad_sch (uuid \"x\"))", ErrorCode::MissingRequiredField, "(version ...)");
    expectError("(kicad_pcb (version 20261130))", ErrorCode::InvalidValue, "kicad_sch");
    expectError(sch("(page \"A3\")"), ErrorCode::InvalidValue, "spelling before format 20200506");
    expectError(sch("(paper \"A3\")", "20200505"), ErrorCode::InvalidValue, "begins at format 20200506");
    expectError(sch("(text a|b (at 0 0 0) " + U + ")"), ErrorCode::InvalidSyntax, "'|'");
    CHECK(qicad::Schematic::parse(sch("(text a|b (at 0 0 0) " + U + ")", "20240619")).has_value());
    const auto newer = qicad::Schematic::parse(sch("", "20300101"), qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(newer);
    CHECK(!newer->value.serialize().has_value());
    CHECK(newer->value.serialize(qicad::WriteOptions{.allowVersionDowngrade = true}).has_value());
}

TEST_CASE("schematic: lenient mode keeps invalid data verbatim") {
    const std::string text = sch("(junction (at 0 0) (diameter big) " + U + ")\n(wire (pts (xy 0 0)) " + U + ")");
    CHECK(!qicad::Schematic::parse(text).has_value());
    const auto result = qicad::Schematic::parse(text, qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(result);
    CHECK_EQ(result->diagnostics.size(), 2U);
    CHECK_EQ(all_of<qicad::schematic::JunctionItem>(result->value.items()).at(0).extra.size(), 1U);
    CHECK_EQ(qicad::get<qicad::Unrecognized>(all_of<qicad::schematic::WireItem>(result->value.items()).at(0).extra.at(0)).name(), std::string("pts"));
    const auto out = result->value.serialize(qicad::WriteOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(out);
    CHECK(out->find("(diameter big)") != std::string::npos);
    CHECK(!result->value.validate().empty());
}

TEST_CASE("schematic: building a schematic from code") {
    qicad::Schematic s = qicad::Schematic();
    REQUIRE(s.rootSheetId().has_value());
    CHECK(canonicalUuid(*s.rootSheetId()));
    qicad::schematic::WireItem w;
    w.points = {qicad::Point2d{0, 0}, qicad::Point2d{10, 0}};
    w.uuid = qicad::newUuid();
    REQUIRE_OK(s.transaction("Edit", [&](auto& m) { m.addItem(w); }));
    qicad::schematic::TextItem label;
    label.kind = qicad::schematic::TextKind::HierarchicalLabel;
    label.text.text = "OUT";
    label.setPosition(qicad::geo::RigidTransform{{10, 0}, qicad::Angled::degrees(180.0)});
    label.shape = qicad::schematic::LabelShape::Output;
    label.uuid() = qicad::newUuid();
    REQUIRE_OK(s.transaction("Edit", [&](auto& m) { m.addItem(label); }));
    qicad::schematic::SymbolInstanceItem sym;
    sym.libraryId = "Device:R";
    sym.setPosition(qicad::geo::RigidTransform{{5, 5}, qicad::Angled::degrees(0.0)});
    sym.unit = 1;
    sym.bodyStyle = 0;
    sym.excludeFromSimulation = false;
    sym.inBom = true;
    sym.onBoard = true;
    sym.inPositionFiles = true;
    sym.doNotPopulate = false;
    sym.mirror = qicad::schematic::Mirror{false, true};
    sym.uuid() = qicad::newUuid();
    qicad::schematic::Property reference;
    reference.name = "Reference";
    reference.text.text = "R1";
    reference.position = qicad::geo::RigidTransform{{5, 4}, qicad::Angled::degrees(0.0)};
    sym.properties.push_back(reference);
    sym.pins.push_back(qicad::schematic::SymbolInstancePin{"1", qicad::newUuid(), std::nullopt, {}});
    REQUIRE_OK(s.transaction("Edit", [&](auto& m) { m.addItem(sym); }));

    const auto text = s.serialize();
    REQUIRE_OK(text);
    CHECK(text->find("(hierarchical_label \"OUT\"\n    (shape output)\n    (at 10 0 180)") != std::string::npos);
    CHECK(text->find("(mirror y)") != std::string::npos);
    const auto reread = qicad::Schematic::parse(*text);
    REQUIRE_OK(reread);
    CHECK(*reread == s);

    // Required members are enforced on write.
    qicad::Schematic bad = qicad::Schematic();
    qicad::schematic::WireItem nameless;
    nameless.points = {qicad::Point2d{0, 0}, qicad::Point2d{1, 0}};
    REQUIRE_OK(bad.transaction("Edit", [&](auto& m) { m.addItem(nameless); }));
    const auto refused = bad.serialize();
    REQUIRE(!refused);
    CHECK(refused.error().code == qicad::ErrorCode::MissingRequiredField);
}

TEST_CASE("schematic: files") {
    namespace fs = std::filesystem;
    const fs::path directory = fs::temp_directory_path() / "qicad_schematic_test";
    fs::remove_all(directory);
    fs::create_directories(directory);
    const auto source = qicad::Schematic::read(fs::path(QICAD_TEST_DATA_DIR) / "full.kicad_sch");
    REQUIRE_OK(source);
    REQUIRE_OK(source->write(directory / "copy.kicad_sch"));
    const auto reread = qicad::Schematic::read(directory / "copy.kicad_sch");
    REQUIRE_OK(reread);
    CHECK(*reread == *source);
    CHECK(qicad::Schematic::read(directory / "copy.kicad_pcb").error().code == qicad::ErrorCode::InvalidFileName);
    std::ofstream(directory / "newer.kicad_sch") << "(kicad_sch (version 20990101))";
    const auto refused = source->write(directory / "newer.kicad_sch");
    REQUIRE(!refused);
    CHECK(refused.error().code == qicad::ErrorCode::UnsupportedVersion);
    fs::remove_all(directory);
}

TEST_CASE("schematic: effects hide and href") {
    const auto s =
        qicad::Schematic::parse(sch("(text \"t\" (exclude_from_sim no) (at 0 0 0) (effects (font (size 1 1)) (hide yes) "
                                    "(href \"https://example.com\") (hyperlink \"old\")) " +
                                    U + ")"));
    REQUIRE_OK(s);
    const auto t = all_of<qicad::schematic::TextItem>(s->items()).at(0);
    CHECK_EQ(*t.text.hidden, true);
    CHECK_EQ(*t.text.hyperlink, std::string("https://example.com"));
    CHECK_EQ(t.effectsExtra.size(), 1U);  // `hyperlink` is not a schematic spelling: kept as unknown
    const auto text = s->serialize();
    REQUIRE_OK(text);
    CHECK(test::flat(*text).find("(hide yes) (href \"https://example.com\")") != std::string::npos);
}

namespace {

    qicad::schematic::SheetItem sheetNamed(const std::string& uuid, const std::string& name, const std::string& file, const std::string& parentPath,
                                           const std::string& page) {
        qicad::schematic::SheetItem sheet;
        sheet.uuid() = qicad::Uuid(uuid);
        qicad::schematic::Property sheetName;
        sheetName.name = "Sheetname";
        sheetName.text.text = name;
        qicad::schematic::Property sheetFile;
        sheetFile.name = "Sheetfile";
        sheetFile.text.text = file;
        sheet.properties = {sheetName, sheetFile};
        sheet.instances.push_back({.name = "demo", .paths = {{.path = parentPath, .page = page}}});
        return sheet;
    }

    qicad::Schematic schematicWith(std::vector<qicad::schematic::SheetItem> sheets) {
        qicad::schematic::Content content;
        content.rootSheetId = qicad::Uuid("r");
        for (auto& sheet : sheets) {
            content.items.emplace_back(std::move(sheet));
        }
        return qicad::Schematic(std::move(content));
    }

}  // namespace

TEST_CASE("schematic: hierarchy reads sheet files") {
    namespace fs = std::filesystem;
    const fs::path directory = fs::temp_directory_path() / "qicad_hierarchy_test";
    fs::remove_all(directory);
    fs::create_directories(directory / "sub");

    // demo -> a (sub/a.kicad_sch, by ${KIPRJMOD}) -> b twice (b.kicad_sch beside a); demo -> missing; b -> self.
    REQUIRE_OK(schematicWith({sheetNamed("bb", "Loop", "b.kicad_sch", "/r/aa/b1", "9")}).write(directory / "sub" / "b.kicad_sch"));
    REQUIRE_OK(schematicWith({sheetNamed("b1", "B1", "b.kicad_sch", "/r/aa", "3"), sheetNamed("b2", "B2", "b.kicad_sch", "/r/aa", "4")})
                   .write(directory / "sub" / "a.kicad_sch"));
    auto root = schematicWith({sheetNamed("aa", "A", "${KIPRJMOD}/sub/a.kicad_sch", "/r", "2"), sheetNamed("mm", "M", "missing.kicad_sch", "/r", "5")});
    qicad::schematic::SheetInstance rootPage;
    rootPage.path = "/";
    rootPage.page = "1";
    REQUIRE_OK(root.transaction("pages", [&](auto& m) {
        m.addSheetInstance(rootPage);
        return qicad::Result<void>{};
    }));

    qicad::Environment environment;
    environment.projectPath = directory / "demo.kicad_pro";
    const auto tree = root.hierarchy(environment);
    CHECK(tree.path == "/r");
    CHECK(tree.page == std::optional<std::string>("1"));
    REQUIRE(tree.children.size() == 2U);

    REQUIRE_OK(tree.children[0]);
    const auto& a = *tree.children[0];
    CHECK(a.path == "/r/aa");
    CHECK(a.page == std::optional<std::string>("2"));
    CHECK(a.name == std::optional<std::string>("A"));
    CHECK(a.filePath == fs::absolute(directory / "sub" / "a.kicad_sch").lexically_normal());
    REQUIRE(a.children.size() == 2U);
    REQUIRE_OK(a.children[0]);
    REQUIRE_OK(a.children[1]);
    CHECK(a.children[1]->path == "/r/aa/b2");
    CHECK(a.children[1]->page == std::optional<std::string>("4"));
    // Read once, through the cache.
    CHECK(a.children[0]->schematic == a.children[1]->schematic);
    REQUIRE(a.children[0]->children.size() == 1U);
    CHECK(!a.children[0]->children[0]);
    CHECK(a.children[0]->children[0].error().code == qicad::ErrorCode::InvalidValue);

    CHECK(!tree.children[1]);
    CHECK(tree.children[1].error().code == qicad::ErrorCode::IoError);

    fs::remove_all(directory);
}

TEST_CASE("schematic: hierarchy without a project path") {
    const auto tree = schematicWith({sheetNamed("aa", "A", "a.kicad_sch", "/r", "2")}).hierarchy(qicad::Environment{});
    REQUIRE(tree.children.size() == 1U);
    REQUIRE(!tree.children[0]);
    CHECK(tree.children[0].error().code == qicad::ErrorCode::InvalidArgument);
}

TEST_CASE("schematic: nets are those its labels name") {
    auto schematic = qicad::Schematic::parse(fixture("full.kicad_sch"));
    REQUIRE_OK(schematic);
    CHECK((schematic->nets() == std::vector<qicad::NetName>{{"SDA"}, {"VCC"}, {"CLK"}}));  // not the directive label
    const auto first = std::ranges::find_if(schematic->items(), [](const auto& item) {
        const auto* text = qicad::getIf<qicad::schematic::TextItem>(&item);
        return text != nullptr && text->text.text == "SDA";
    });
    REQUIRE(first != schematic->items().end());
    auto renamed = qicad::get<qicad::schematic::TextItem>(*first);
    renamed.text.text = "SCL";
    const auto id = schematic->itemIds().at(static_cast<std::size_t>(first - schematic->items().begin()));
    REQUIRE_OK(schematic->transaction("Rename", [&](auto& m) { return m.replaceItem(id, renamed); }));
    CHECK((schematic->nets() == std::vector<qicad::NetName>{{"SCL"}, {"VCC"}, {"CLK"}}));
}

namespace {

    qicad::schematic::TextItem label(qicad::schematic::TextKind kind, const std::string& name) {
        qicad::schematic::TextItem t;
        t.kind = kind;
        t.text.text = name;
        t.uuid() = qicad::Uuid("label-" + name);
        if (kind != qicad::schematic::TextKind::Label) {
            t.shape = qicad::schematic::LabelShape::Input;
        }
        return t;
    }

    qicad::schematic::SymbolInstanceItem powerSymbol(const std::string& libraryId, const std::string& value) {
        qicad::schematic::SymbolInstanceItem s;
        s.libraryId = libraryId;
        s.unit = 1;
        s.bodyStyle = 1;
        s.excludeFromSimulation = false;
        s.inBom = false;
        s.onBoard = false;
        s.inPositionFiles = false;
        s.doNotPopulate = false;
        s.uuid() = qicad::Uuid("symbol-" + value);
        qicad::schematic::Property v;
        v.name = "Value";
        v.text.text = value;
        s.properties = {v};
        return s;
    }

    qicad::Symbol powerDefinition(const std::string& libraryId, qicad::schematic::PowerKind kind) {
        qicad::Symbol s;
        s.setLibraryId(libraryId);
        s.setPower(kind);
        return s;
    }

}  // namespace

TEST_CASE("schematic: nets of the whole hierarchy") {
    namespace fs = std::filesystem;
    using qicad::schematic::TextKind;
    const fs::path directory = fs::temp_directory_path() / "qicad_hierarchy_nets_test";
    fs::remove_all(directory);
    fs::create_directories(directory);

    // a.kicad_sch, placed twice: local names are per sheet, global ones shared.
    auto sub = schematicWith({});
    REQUIRE_OK(sub.transaction("Edit", [](auto& m) {
        m.addItem(label(TextKind::Label, "SDA"));
        m.addItem(label(TextKind::HierarchicalLabel, "CLK"));
        m.addItem(label(TextKind::GlobalLabel, "VBUS"));
        m.addItem(label(TextKind::DirectiveLabel, "SIM"));
        m.addItem(powerSymbol("power:GND", "GND"));
        m.addItem(powerSymbol("power:LOCAL", "VREF"));
        m.addItem(powerSymbol("Device:R", "10k"));
        m.addLibrarySymbol(powerDefinition("power:GND", qicad::schematic::PowerKind::Global));
        m.addLibrarySymbol(powerDefinition("power:LOCAL", qicad::schematic::PowerKind::Local));
        qicad::Symbol resistor;
        resistor.setLibraryId("Device:R");
        m.addLibrarySymbol(resistor);
    }));
    REQUIRE_OK(sub.write(directory / "a.kicad_sch"));

    auto root = schematicWith(
        {sheetNamed("a1", "A", "a.kicad_sch", "/r", "2"), sheetNamed("a2", "B/2", "a.kicad_sch", "/r", "3"),
         sheetNamed("mm", "M", "missing.kicad_sch", "/r", "4")});
    REQUIRE_OK(root.transaction("Edit", [](auto& m) {
        m.addItem(label(TextKind::Label, "SDA"));
        m.addItem(label(TextKind::GlobalLabel, "VBUS"));
    }));
    qicad::Environment environment;
    environment.projectPath = directory / "demo.kicad_pro";
    const std::vector<qicad::NetName> expected = {{"/SDA"}, {"VBUS"}, {"/A/SDA"}, {"/A/CLK"}, {"GND"}, {"/A/VREF"}, {"/B{slash}2/SDA"}, {"/B{slash}2/CLK"}, {"/B{slash}2/VREF"}};  // a slash in a sheet name escaped
    CHECK((root.nets(environment) == expected));

    // allItems: a sheet used twice gives its items twice, each with its own path.
    {
        using qicad::schematic::ItemType;
        std::vector<std::string> symbolPaths;
        std::vector<const qicad::schematic::SymbolInstanceItem*> symbols;
        for (const auto& [symbol, sheet] : root.allItems<ItemType::SymbolInstance>(environment)) {
            symbolPaths.push_back(sheet.path);
            symbols.push_back(&symbol);
        }
        const std::size_t each = symbols.size() / 2;
        REQUIRE(each > 0 && symbols.size() == 2 * each);
        for (std::size_t i = 0; i < each; ++i) {
            CHECK(symbolPaths[i] == "/r/a1");
            CHECK(symbolPaths[each + i] == "/r/a2");
            CHECK(symbols[i] == symbols[each + i]);
        }
        // The root's own are this document's, and the result keeps the rest.
        const auto sheets = root.allItems<ItemType::Sheet>(environment);
        CHECK(sheets.size() == 3 && sheets[0].sheet.path == "/r" && &sheets[0].item == &*root.items<ItemType::Sheet>().begin());
        const auto labels = root.allItems<ItemType::Text>(environment);
        environment.schematicCache->clear();
        std::size_t onSheets = 0;
        for (const auto& [item, sheet] : labels) {
            onSheets += sheet.schematic && !item.text.text.empty() ? 1U : 0U;
        }
        CHECK(onSheets > 0 && labels.size() == 2 + onSheets);
    }

    fs::remove_all(directory);
}

TEST_CASE("schematic: visiting each sheet") {
    namespace fs = std::filesystem;
    const fs::path directory = fs::temp_directory_path() / "qicad_for_each_sheet_test";
    fs::remove_all(directory);
    fs::create_directories(directory);

    // root places A (which places C) and B; a missing sheet is skipped.
    REQUIRE_OK(schematicWith({}).write(directory / "c.kicad_sch"));
    REQUIRE_OK(schematicWith({}).write(directory / "b.kicad_sch"));
    REQUIRE_OK(schematicWith({sheetNamed("c1", "C", "c.kicad_sch", "/r/a1", "3")}).write(directory / "a.kicad_sch"));
    auto root = schematicWith(
        {sheetNamed("a1", "A", "a.kicad_sch", "/r", "2"), sheetNamed("mm", "M", "missing.kicad_sch", "/r", "4"),
         sheetNamed("b1", "B", "b.kicad_sch", "/r", "5")});
    qicad::Environment environment;
    environment.projectPath = directory / "demo.kicad_pro";

    const auto names = [&](auto... order) {
        std::vector<std::string> result;
        root.forEachSheet(
            environment,
            [&](const qicad::Schematic& document, const qicad::SchematicSheet& sheet) {
                if (!sheet.parentPath) {
                    CHECK(&document == &root);
                }
                result.push_back(sheet.name.value_or("/"));
            },
            order...);
        return result;
    };
    CHECK((names() == std::vector<std::string>{"/", "A", "C", "B"}));
    CHECK((names(qicad::SheetOrder::DepthFirst) == std::vector<std::string>{"/", "A", "C", "B"}));
    CHECK((names(qicad::SheetOrder::BreadthFirst) == std::vector<std::string>{"/", "A", "B", "C"}));

    // With an error handler, the missing sheet is reported in its place.
    for (const auto order : {qicad::SheetOrder::DepthFirst, qicad::SheetOrder::BreadthFirst}) {
        std::vector<std::string> visited;
        root.forEachSheet(
            environment, [&](const qicad::Schematic&, const qicad::SchematicSheet& sheet) { visited.push_back(sheet.name.value_or("/")); },
            [&](const std::string& parentPath, const qicad::Error&) { visited.push_back("error under " + parentPath); }, order);
        const std::vector<std::string> expected = order == qicad::SheetOrder::DepthFirst ? std::vector<std::string>{"/", "A", "C", "error under /r", "B"}
                                                                                         : std::vector<std::string>{"/", "A", "error under /r", "B", "C"};
        CHECK((visited == expected));
    }

    fs::remove_all(directory);
}

TEST_CASE("schematic: placeSymbol caches the definition and places its pins") {
    const auto library = qicad::SymbolLibrary::read(std::string(QICAD_TEST_DATA_DIR) + "/full.kicad_symdir/R.kicad_sym");
    REQUIRE_OK(library);
    qicad::Symbol definition = qicad::get<qicad::Symbol>(library->symbols().at(0));
    definition.setLibraryId("Device:R");

    qicad::Schematic sheet;
    const qicad::geo::RigidTransform at{qicad::Point2d{100.0, 50.0}};
    qicad::schematic::SymbolInstanceItem placed;
    REQUIRE_OK(sheet.transaction("Place", [&](auto& m) { placed = m.placeSymbol(definition, at, "R1"); }));
    REQUIRE_OK(sheet.transaction("Place", [&](auto& m) { m.placeSymbol(definition, at, "R2", 1); }));

    CHECK_EQ(sheet.librarySymbols().size(), 1U);
    CHECK_EQ(sheet.items().size(), 2U);
    CHECK(placed == qicad::get<qicad::schematic::SymbolInstanceItem>(sheet.items().at(0)));
    CHECK_EQ(placed.libraryId, std::string("Device:R"));
    CHECK_EQ(*placed.unit, 1);
    CHECK(placed.uuid().has_value());
    CHECK_EQ(placed.pins.size(), 2U);
    const auto reference = std::ranges::find(placed.properties, std::string("Reference"), &qicad::schematic::Property::name);
    REQUIRE(reference != placed.properties.end());
    CHECK_EQ(reference->text.text, std::string("R1"));
    CHECK(sheet.validate().empty());
    REQUIRE(sheet.canUndo());
}

TEST_CASE("schematic: cached bodies are named without the library prefix") {
    qicad::Symbol symbol;
    symbol.setLibraryId("74xGxx:74AHCT1G125");
    const auto unitAndStyle = [&](std::string name) { return qicad::schematic::bodyUnitAndStyle(symbol, qicad::schematic::SymbolBody{std::move(name), std::nullopt, {}}); };
    CHECK((unitAndStyle("74AHCT1G125_1_2") == std::pair<std::int64_t, std::int64_t>{1, 2}));
    CHECK((unitAndStyle("74AHCT1G125_0_1") == std::pair<std::int64_t, std::int64_t>{0, 1}));
    CHECK(!unitAndStyle("74xGxx:74AHCT1G125_1_2"));  // the full ID is malformed
    CHECK(!unitAndStyle("74xGxx_1_1"));
    CHECK(!unitAndStyle("Other_1_1"));
}

TEST_CASE("schematic: rule areas differ by variant on each use of their sheet") {
    const std::string variants =
        "(instances (project \"p\" (path \"/a/b\" (variant (name \"Lite\") (dnp yes) (in_bom no)) (variant (name \"\") (dnp yes)))"
        " (path \"/a/c\" (variant (name \"Lite\") (exclude_from_sim yes)))))";
    const std::string outline = "(polyline (pts (xy 0 0) (xy 1 0) (xy 1 1)) (stroke (width 0) (type dash)) (fill (type none)) " + U + ")";
    const auto s = qicad::Schematic::parse(sch("(rule_area (exclude_from_sim no) (in_bom yes) (on_board yes) (dnp no) " + variants + " " + outline + ")"));
    REQUIRE_OK(s);
    const auto area = all_of<qicad::schematic::RuleAreaItem>(s->items()).at(0);
    const auto here = area.flags("p", "/a/b", "Lite");
    CHECK(here.dnp);
    CHECK(!here.inBom);
    CHECK(here.onBoard);
    CHECK(!here.excludeFromSimulation);
    const auto there = area.flags("p", "/a/c", "Lite");
    CHECK(!there.dnp);
    CHECK(there.inBom);
    CHECK(there.excludeFromSimulation);
    CHECK(area.flags("p", "/a/b", std::nullopt) == qicad::schematic::RuleAreaFlags{});
    CHECK(area.flags("other", "/a/b", "Lite") == qicad::schematic::RuleAreaFlags{});
    // The one without a name is ignored, and only what differs is written.
    const auto text = s->serialize();
    REQUIRE_OK(text);
    CHECK(text->find("(name \"\")") == std::string::npos);
    const auto again = qicad::Schematic::parse(*text);
    REQUIRE_OK(again);
    CHECK(all_of<qicad::schematic::RuleAreaItem>(again->items()).at(0).flags("p", "/a/b", "Lite") == here);
    CHECK(!s->compatibility(qicad::KiCadRelease::V10).exact());
}

TEST_CASE("schematic: a rule area's variant takes the flags read before it, whatever comes after") {
    const std::string variants = "(instances (project \"p\" (path \"/a/b\" (variant (name \"Lite\") (in_bom no)))))";
    const std::string outline = "(polyline (pts (xy 0 0) (xy 1 0) (xy 1 1)) (stroke (width 0) (type dash)) (fill (type none)) " + U + ")";
    const auto s = qicad::Schematic::parse(sch("(rule_area (exclude_from_sim yes) " + variants + " (dnp yes) " + outline + " (locked yes))"));
    REQUIRE_OK(s);
    const auto area = all_of<qicad::schematic::RuleAreaItem>(s->items()).at(0);
    CHECK(area.flags("p", "/a/b", std::nullopt).dnp);
    const auto lite = area.flags("p", "/a/b", "Lite");
    CHECK(!lite.dnp);
    CHECK(lite.excludeFromSimulation);
    CHECK(!lite.inBom);
    // Written in the format's order, it means the same.
    const auto text = s->serialize();
    REQUIRE_OK(text);
    const auto start = text->find("(rule_area");
    std::size_t last = start;
    for (const char* head : {"(locked yes)", "(exclude_from_sim yes)", "(dnp yes)", "(instances", "(polyline"}) {
        const auto found = text->find(head, start);
        REQUIRE(found != std::string::npos);
        CHECK(found > last);
        last = found;
    }
    const auto again = qicad::Schematic::parse(*text);
    REQUIRE_OK(again);
    CHECK(all_of<qicad::schematic::RuleAreaItem>(again->items()).at(0).flags("p", "/a/b", "Lite") == lite);
}

TEST_CASE("schematic: elliptical arcs have line endings") {
    const std::string arc =
        "(ellipse_arc (center 10 10) (major_radius 5) (minor_radius 3) (rotation_angle 0) (start_angle 0) (end_angle 90) "
        "(stroke (width 0) (type default)) (fill (type none)) (start_shape arrow (length 2)) (end_shape circle) " +
        U + ")";
    const auto s = qicad::Schematic::parse(sch(arc));
    REQUIRE_OK(s);
    const auto text = s->serialize();
    REQUIRE_OK(text);
    const auto again = qicad::Schematic::parse(*text);
    REQUIRE_OK(again);
    const auto shape = all_of<qicad::schematic::ShapeItem>(again->items()).at(0);
    REQUIRE(shape.startShape && shape.endShape);
    CHECK(shape.startShape->style == qicad::LineEndingStyle::Arrow);
    CHECK(shape.endShape->style == qicad::LineEndingStyle::Circle);
    CHECK(shape == all_of<qicad::schematic::ShapeItem>(s->items()).at(0));
    CHECK(!s->compatibility(qicad::KiCadRelease::V10).exact());
}
