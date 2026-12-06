// Reading, writing and validating .kicad_sch schematics.
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>

#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/EmbeddedFiles.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Geometry/BRep.hpp"
#include "KiCad/Geometry/Bezier.hpp"
#include "KiCad/Geometry/Box.hpp"
#include "KiCad/Geometry/EllipseArc.hpp"
#include "KiCad/Geometry/RigidTransform.hpp"
#include "KiCad/Indirect.hpp"
#include "KiCad/Nets.hpp"
#include "KiCad/Schematic.hpp"
#include "KiCad/Schematic/ConnectivityItems.hpp"
#include "KiCad/Schematic/ImageItem.hpp"
#include "KiCad/Schematic/Instances.hpp"
#include "KiCad/Schematic/Item.hpp"
#include "KiCad/Schematic/LibraryPin.hpp"
#include "KiCad/Schematic/Property.hpp"
#include "KiCad/Schematic/RuleAreaItem.hpp"
#include "KiCad/Schematic/ShapeItem.hpp"
#include "KiCad/Schematic/SheetItem.hpp"
#include "KiCad/Schematic/Symbol.hpp"
#include "KiCad/Schematic/SymbolInstanceItem.hpp"
#include "KiCad/Schematic/TableItem.hpp"
#include "KiCad/Schematic/TextItem.hpp"
#include "KiCad/Symbol.hpp"
#include "KiCad/SymbolLibrary.hpp"
#include "KiCad/Unrecognized.hpp"
#include "TestFramework.hpp"

namespace {

    std::string fixture(const std::string& name) {
        std::ifstream in(std::string(KICAD_RW_TEST_DATA_DIR) + "/" + name, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

    template <class T, class Items>
    std::vector<T> all_of(const Items& items) {
        std::vector<T> out;
        for (const auto& item : items) {
            if (kicad::holdsAlternative<T>(item)) {
                out.push_back(kicad::get<T>(item));
            }
        }
        return out;
    }

    /// Unrecognized (kept) items with the given name.
    template <class Items>
    std::vector<kicad::Unrecognized> rawLists(const Items& items, const std::string& head) {
        std::vector<kicad::Unrecognized> out;
        for (const auto& item : items) {
            if (const auto* kept = kicad::getIf<kicad::Unrecognized>(&item); kept && kept->name() == head) {
                out.push_back(*kept);
            }
        }
        return out;
    }

    /// A schematic around `body`; current files need a root UUID.
    std::string sch(const std::string& body, const std::string& version = "20261015") {
        return "(kicad_sch (version " + version + ") (uuid \"a0000000-0000-4000-8000-0000000000aa\")\n" + body + "\n)";
    }

    const std::string U = "(uuid \"a0000000-0000-4000-8000-0000000000bb\")";

    /// A current placed symbol with the required members and the given extra.
    std::string placed(const std::string& more, const std::string& angle = "0") {
        return "(symbol (lib_id \"L:S\") (at 0 0 " + angle +
               ") (unit 1) (body_style 0) (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp no) " + U + " " + more + ")";
    }

    void expectError(const std::string& text, kicad::ErrorCode code, const std::string& fragment) {
        const auto result = kicad::Schematic::parse(text);
        if (result) {
            test::fail(__FILE__, __LINE__, "expected failure for: " + text);
            return;
        }
        if (result.error().code != code || result.error().message.find(fragment) == std::string::npos) {
            test::fail(
                __FILE__, __LINE__,
                "unexpected error " + std::string(kicad::to_string(result.error().code)) + ": " + result.error().message + " (wanted \"" + fragment + "\")");
        }
    }

    bool canonicalUuid(const kicad::Uuid& id) {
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
    const auto parsed = kicad::Schematic::parse(fixture("full.kicad_sch"));
    REQUIRE_OK(parsed);
    const kicad::Schematic& s = *parsed;
    CHECK_EQ(s.version(), 20261015);
    CHECK_EQ(*s.rootSheetId(), kicad::Uuid("a0000000-0000-4000-8000-000000000001"));
    CHECK_EQ(kicad::get<std::string>(s.pageSetup()->size), std::string("A4"));
    CHECK_EQ(*s.embeddedFonts(), false);

    // Library cache.
    REQUIRE(!s.librarySymbols().empty() && s.librarySymbols().size() == 1U);
    const auto& library = kicad::get<kicad::Symbol>(s.librarySymbols().at(0));
    CHECK(*library.power() == kicad::schematic::PowerKind::Local);
    CHECK_EQ(*library.pinNumbers()->hide, true);
    CHECK_EQ(*library.pinNames()->offset, 0.0);
    CHECK(library.bodyStyles()->demorgan);
    CHECK((library.bodyStyles()->names == kicad::StringList{"Alt"}));
    CHECK_EQ(*library.inPositionFiles(), true);
    CHECK_EQ(*library.duplicatePinNumbersAreJumpers(), false);
    const auto libraryProperties = all_of<kicad::schematic::Property>(library.items());
    REQUIRE(libraryProperties.size() == 3U);
    CHECK(libraryProperties[2].isPrivate);
    const auto bodies = all_of<kicad::schematic::SymbolBody>(library.items());
    REQUIRE(bodies.size() == 2U);
    CHECK((kicad::schematic::bodyUnitAndStyle(library, bodies[0]) == std::pair<std::int64_t, std::int64_t>{0, 1}));
    CHECK((kicad::schematic::bodyUnitAndStyle(library, bodies[1]) == std::pair<std::int64_t, std::int64_t>{1, 1}));
    CHECK(kicad::holdsAlternative<kicad::geo::Box2d>(all_of<kicad::schematic::ShapeItem>(bodies[0].items).at(0).shape));
    const auto pins = all_of<kicad::schematic::LibraryPin>(bodies[1].items);
    REQUIRE(pins.size() == 2U);
    CHECK(pins[0].type == kicad::schematic::PinElectricalType::Passive);
    CHECK(pins[0].style == kicad::schematic::PinGraphicStyle::Line);
    CHECK_EQ(pins[0].name->text.text, std::string("~"));  // a literal tilde in a current file
    CHECK_EQ(pins[0].number->text.text, std::string("1"));
    REQUIRE(pins[0].alternates.size() == 1U);
    CHECK(pins[0].alternates[0].style == kicad::schematic::PinGraphicStyle::Inverted);
    CHECK_EQ(pins[0].customProperties.at(0).value, std::string("test"));
    CHECK(pins[1].style == kicad::schematic::PinGraphicStyle::Clock);
    CHECK_EQ(*pins[1].hide, true);
    CHECK_EQ(rawLists(library.items(), "embedded_fonts").size(), 1U);  // unknown member kept

    // Sheet content.
    const auto junction = all_of<kicad::schematic::JunctionItem>(s.items()).at(0);
    CHECK_EQ(junction.color->a(), 0.0);
    CHECK_EQ(junction.locked(), true);
    CHECK_EQ(junction.customProperties.at(0).value, std::string("tee"));
    CHECK((*all_of<kicad::schematic::BusEntryItem>(s.items()).at(0).size == kicad::Point2d{2.54, -2.54}));  // signed displacement
    const auto wires = all_of<kicad::schematic::WireItem>(s.items());
    REQUIRE(wires.size() == 2U);
    CHECK_EQ(wires[0].customProperties.at(0).name, std::string("net"));
    CHECK(wires[1].bus);
    const auto graphics = all_of<kicad::schematic::ShapeItem>(s.items());
    REQUIRE(graphics.size() == 5U);
    CHECK(graphics[0].endShape->style == kicad::LineEndingStyle::Arrow);
    CHECK_EQ(*graphics[0].endShape->width, 0.5);
    CHECK(graphics[1].fill->type == kicad::schematic::FillType::Color);
    CHECK(kicad::holdsAlternative<kicad::geo::Bezier2d>(graphics[3].shape));
    REQUIRE(kicad::holdsAlternative<kicad::geo::EllipseArc2d>(graphics[4].shape));
    CHECK_EQ(kicad::get<kicad::geo::EllipseArc2d>(graphics[4].shape).end(), kicad::Angled::degrees(90.0));

    const auto texts = all_of<kicad::schematic::TextItem>(s.items());
    REQUIRE(texts.size() == 5U);
    CHECK_EQ(texts[0].excludeFromSimulation, false);
    CHECK_EQ(*texts[0].text.hyperlink, std::string("https://example.com"));
    CHECK_EQ(*texts[1].fieldsAutoplaced, true);
    CHECK_EQ(texts[1].locked(), true);
    CHECK_EQ(texts[1].customProperties.at(0).name, std::string("bus"));
    CHECK(texts[1].extra.empty());
    CHECK(*texts[2].shape == kicad::schematic::LabelShape::Diamond);
    CHECK(*texts[4].shape == kicad::schematic::LabelShape::Round);
    CHECK_EQ(*texts[4].length, 2.54);

    const auto box = all_of<kicad::schematic::TextBoxItem>(s.items()).at(0);
    CHECK((box.size == kicad::Vector2d{10, 5}));
    CHECK((*box.margins == kicad::Margins{1, 1, 1, 1}));
    const auto table = all_of<kicad::schematic::TableItem>(s.items()).at(0);
    CHECK_EQ(*table.columnCount, 2);
    CHECK_EQ(*table.border->header, true);
    CHECK((table.columnWidths == std::vector<double>{10, 20}));
    REQUIRE(table.cells.size() == 2U);
    CHECK_EQ(table.cells[1].text.text, std::string("B"));
    CHECK((*table.cells[1].span == kicad::CellSpan{1, 1}));
    const auto img = all_of<kicad::schematic::ImageItem>(s.items()).at(0);
    CHECK_EQ(*img.scale, 1.5);
    CHECK_EQ(img.data.size(), 2U);
    const auto area = all_of<kicad::schematic::RuleAreaItem>(s.items()).at(0);
    REQUIRE(kicad::holdsAlternative<kicad::geo::BRep2d>(area.boundary.shape));
    CHECK_EQ(kicad::get<kicad::geo::BRep2d>(area.boundary.shape).loops.at(0).edges.size(), 2U);  // three points
    CHECK_EQ(*area.inBom, true);

    const auto symbol = all_of<kicad::schematic::SymbolInstanceItem>(s.items()).at(0);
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

    const auto sheet = all_of<kicad::schematic::SheetItem>(s.items()).at(0);
    CHECK_EQ(*sheet.sheetName(), std::string("Child"));
    CHECK_EQ(*sheet.sheetFile(), std::string("child.kicad_sch"));
    REQUIRE(sheet.pins.size() == 1U);
    CHECK(sheet.pins[0].shape == kicad::schematic::LabelShape::Input);
    CHECK_EQ(*sheet.instances.at(0).paths.at(0).page, std::string("2"));

    const auto chain = all_of<kicad::schematic::NetChainItem>(s.items()).at(0);
    CHECK_EQ(chain.from->reference, std::string("R1"));
    CHECK_EQ(chain.to->pin, std::string("2"));
    CHECK_EQ(*chain.netClass, std::string("Fast"));
    CHECK_EQ(chain.nets.size(), 2U);
    CHECK(rawLists(s.items(), "embedded_files").empty());
    REQUIRE(!s.embeddedFiles().empty() && s.embeddedFiles().size() == 3U);
    const auto& bare = kicad::get<kicad::EmbeddedFile>(s.embeddedFiles().at(0));
    CHECK_EQ(bare.name, std::string("x"));
    CHECK(bare.type == kicad::EmbeddedFileType::Other);
    CHECK(!bare.data.has_value());
    const auto& font = kicad::get<kicad::EmbeddedFile>(s.embeddedFiles().at(1));
    CHECK(font.type == kicad::EmbeddedFileType::Font);
    CHECK((*font.data == kicad::StringList{"KLUv/QBYaQAA", "AAAA"}));
    CHECK_EQ(*font.checksum, std::string("0123ABCD"));
    // An unsupported record is preserved as it is.
    CHECK(kicad::holdsAlternative<kicad::Unrecognized>(s.embeddedFiles().at(2)));
    REQUIRE(!s.sheetInstances().empty() && s.sheetInstances().size() == 1U);
    CHECK_EQ(s.sheetInstances().at(0).path, std::string("/"));
}

TEST_CASE("schematic: items of several types keep document order") {
    const auto parsed = kicad::Schematic::parse(fixture("full.kicad_sch"));
    REQUIRE_OK(parsed);
    const kicad::Schematic& s = *parsed;
    const std::vector<const kicad::schematic::Item*> found = s.items({kicad::schematic::ItemType::Wire, kicad::schematic::ItemType::SymbolInstance}).pointers();
    std::vector<const kicad::schematic::Item*> expected;
    for (const auto& item : s.items()) {
        if (kicad::holdsAlternative<kicad::schematic::ItemOfType<kicad::schematic::ItemType::Wire>>(item) ||
            kicad::holdsAlternative<kicad::schematic::ItemOfType<kicad::schematic::ItemType::SymbolInstance>>(item)) {
            expected.push_back(&item);
        }
    }
    REQUIRE(!found.empty());
    CHECK(found == expected);
    CHECK(s.items(std::vector<kicad::schematic::ItemType>{}).empty());
    CHECK(s.itemsIf([&](const kicad::schematic::Item& item) { return std::ranges::find(found, &item) != found.end(); }).pointers() == found);
    CHECK(s.itemsIf([](const kicad::schematic::Item&) { return false; }).empty());
}

TEST_CASE("schematic: items of one type are strongly typed") {
    const auto parsed = kicad::Schematic::parse(fixture("full.kicad_sch"));
    REQUIRE_OK(parsed);
    const kicad::Schematic& s = *parsed;
    const auto wires = s.items<kicad::schematic::ItemType::Wire>();
    const auto expected = all_of<kicad::schematic::WireItem>(s.items());
    REQUIRE(wires.size() == expected.size());
    std::size_t i = 0;
    for (const kicad::schematic::WireItem& item : wires) {
        CHECK(item == expected.at(i++));
    }
    static_assert(std::is_same_v<kicad::schematic::ItemOfType<kicad::schematic::ItemType::Sheet>, kicad::schematic::SheetItem>);
    static_assert(std::is_same_v<kicad::schematic::ItemOfType<kicad::schematic::ItemType::Unrecognized>, kicad::Unrecognized>);
    CHECK_EQ(s.items<kicad::schematic::ItemType::SymbolInstance>().size(), all_of<kicad::schematic::SymbolInstanceItem>(s.items()).size());
}

TEST_CASE("schematic: round trip is lossless") {
    const auto first = kicad::Schematic::parse(fixture("full.kicad_sch"));
    REQUIRE_OK(first);
    const auto text = first->serialize();
    REQUIRE_OK(text);
    const auto second = kicad::Schematic::parse(*text);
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
    const auto empty = kicad::Schematic::parse(sch("(lib_symbols) (sheet_instances) (embedded_files)"));
    REQUIRE_OK(empty);
    const auto none = kicad::Schematic::parse(sch(""));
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
    const auto s = kicad::Schematic::parse(sch("(junction (at 0 0) (diameter 0) (color 12 34 56 0.6) " + U + ")"));
    REQUIRE_OK(s);
    const auto junction = kicad::get<kicad::schematic::JunctionItem>(s->items().at(0));
    CHECK((*junction.color == kicad::Color4f(12, 34, 56, 0.6f)));
    const auto text = s->serialize();
    REQUIRE_OK(text);
    CHECK(text->find("(color 12 34 56 0.6)") != std::string::npos);
}

TEST_CASE("schematic: field validation") {
    using kicad::ErrorCode;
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
    expectError("(kicad_sch (version 20261015))", ErrorCode::MissingRequiredField, "root (uuid ...)");
    // Values out of range are retained, not rejected.
    CHECK(kicad::Schematic::parse(sch("(junction (at 0 0) (diameter -1) (color 999 0 0 7) " + U + ")")).has_value());
}

TEST_CASE("schematic: booleans follow the version rules") {
    using kicad::ErrorCode;
    // Bare hide in pin_names, pin_numbers and library pins before 20241004 only.
    const auto old =
        kicad::Schematic::parse(sch("(lib_symbols (symbol \"L:S\" (pin_names hide) (pin_numbers hide) "
                                    "(symbol \"S_1_1\" (pin input line hide))))",
                                    "20240901"));
    REQUIRE_OK(old);
    const auto& library = kicad::get<kicad::Symbol>(old->librarySymbols().at(0));
    CHECK(*library.pinNames()->hide && *library.pinNumbers()->hide);
    expectError(sch("(lib_symbols (symbol \"L:S\" (pin_names (hide))))"), ErrorCode::InvalidDimensions, "hide");
    // Property hide is never a presence form; show_name, do_not_autoplace and locked may be.
    expectError(sch(placed("(property \"R\" \"1\" (at 0 0 0) (hide))")), ErrorCode::InvalidDimensions, "hide");
    CHECK(kicad::Schematic::parse(sch(placed("(property \"R\" \"1\" (at 0 0 0) (show_name) (do_not_autoplace))"))).has_value());
    CHECK(kicad::Schematic::parse(sch("(wire (pts (xy 0 0) (xy 1 1)) (locked) " + U + ")")).has_value());
}

TEST_CASE("schematic: defined upgrades are applied on read") {
    // page -> paper (20200506), literal ~ (20250318), unconnected (20210123),
    // field id (20220929), text box start/end (20220328).
    const auto s =
        kicad::Schematic::parse(sch("(page \"A3\")\n"
                                    "(lib_symbols (symbol \"L:S\" (property \"Value\" \"~\" (at 0 0 0) (id 1))\n"
                                    "  (symbol \"S_1_1\" (pin unconnected line (name \"~\") (number \"~\")))))\n"
                                    "(text_box \"T\" (start 1 2) (end 11 7) " +
                                        U + ")",
                                    "20200401"));
    REQUIRE_OK(s);
    CHECK_EQ(kicad::get<std::string>(s->pageSetup()->size), std::string("A3"));
    const auto& library = kicad::get<kicad::Symbol>(s->librarySymbols().at(0));
    const auto prop = all_of<kicad::schematic::Property>(library.items()).at(0);
    CHECK_EQ(prop.text.text, std::string(""));
    CHECK(prop.extra.empty());  // legacy id dropped
    const auto pin = all_of<kicad::schematic::LibraryPin>(all_of<kicad::schematic::SymbolBody>(library.items()).at(0).items).at(0);
    CHECK(pin.type == kicad::schematic::PinElectricalType::NoConnect);
    CHECK_EQ(pin.name->text.text, std::string(""));
    const auto box = all_of<kicad::schematic::TextBoxItem>(s->items()).at(0);
    CHECK((box.position() == kicad::geo::RigidTransform{{1, 2}, kicad::Angled::degrees(0.0)}));
    CHECK((box.size == kicad::Vector2d{10, 5}));

    // The first format's sheet fields are the sheet name and file.
    const auto first =
        kicad::Schematic::parse(sch("(sheet (at 0 0) (size 1 1) (property \"Field0\" \"Child\" (at 0 0 0)) "
                                    "(property \"Field1\" \"child.kicad_sch\" (at 0 0 0)))",
                                    "20200310"));
    REQUIRE_OK(first);
    const auto sheet = all_of<kicad::schematic::SheetItem>(first->items()).at(0);
    CHECK_EQ(*sheet.sheetName(), std::string("Child"));
    CHECK_EQ(*sheet.sheetFile(), std::string("child.kicad_sch"));
}

TEST_CASE("schematic: UUIDs are allocated for files that predate them") {
    const auto old = kicad::Schematic::parse("(kicad_sch (version 20210101) (wire (pts (xy 0 0) (xy 1 1))) (junction (at 0 0)))");
    REQUIRE_OK(old);
    REQUIRE(old->rootSheetId().has_value());
    CHECK(canonicalUuid(*old->rootSheetId()));
    const auto wire = all_of<kicad::schematic::WireItem>(old->items()).at(0);
    CHECK(canonicalUuid(*wire.uuid));
    CHECK(*wire.uuid != *old->rootSheetId());
    CHECK(canonicalUuid(*all_of<kicad::schematic::JunctionItem>(old->items()).at(0).uuid()));

    // Junction UUIDs came later than other items.
    const auto mid = kicad::Schematic::parse(sch("(junction (at 0 0))", "20211001"));
    REQUIRE_OK(mid);
    CHECK(all_of<kicad::schematic::JunctionItem>(mid->items()).at(0).uuid().has_value());
    expectError(sch("(junction (at 0 0))", "20211123"), kicad::ErrorCode::MissingRequiredField, "(uuid ...)");

    // 20210126 duplicated the symbol's UUID into its pins: they are regenerated.
    const auto dup = kicad::Schematic::parse(sch("(symbol (lib_id \"L:S\") (at 0 0 0) " + U + " (pin \"1\" " + U + "))", "20210126"));
    REQUIRE_OK(dup);
    const auto sym = all_of<kicad::schematic::SymbolInstanceItem>(dup->items()).at(0);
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
            kicad::Schematic::parse(sch("(image (at 0 0)" + (scale.empty() ? "" : " (scale " + scale + ")") + " " + U + " (data " + chunks + "))", version));
        if (!s) {
            test::fail(__FILE__, __LINE__, s.error().message);
            return std::nullopt;
        }
        return all_of<kicad::schematic::ImageItem>(s->items()).at(0).scale;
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
#ifdef KICAD_RW_TEST_JPEG
    CHECK(!imageScale(JPEG_150, "20230121").has_value());  // 2 x 150 / 300
#endif
    // Then until 20260623 it used the truncated historical PPI: S x P / Pold.
    CHECK(near(imageScale(PNG_96, "20230122"), 2.0 * 96 / 94));
    CHECK(near(imageScale(PNG_96, "20260622"), 2.0 * 96 / 94));
#ifdef KICAD_RW_TEST_JPEG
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
    const auto old = kicad::Schematic::parse(fixture("full.kicad_sch").replace(fixture("full.kicad_sch").find("(version 20261015)"), 18, "(version 20210701)"));
    REQUIRE_OK(old);
    CHECK_EQ(*all_of<kicad::schematic::ImageItem>(old->items()).at(0).scale, 1.5);
    CHECK(old->validate().empty());
    const auto written = old->serialize();
    REQUIRE_OK(written);
    CHECK(written->find("(version 20261015)") != std::string::npos);
    // The converted scale is written, and not converted again on reading.
    const auto reread = kicad::Schematic::parse(sch("(image (at 0 0) (scale 2) " + U + " (data " + PNG_96 + "))", "20230121"));
    REQUIRE_OK(reread);
    const auto again = kicad::Schematic::parse(*reread->serialize());
    REQUIRE_OK(again);
    CHECK(near(all_of<kicad::schematic::ImageItem>(again->items()).at(0).scale, 2.0 * 96 / 300));
}

TEST_CASE("schematic: old overbar notation is converted") {
    const auto s =
        kicad::Schematic::parse(sch("(lib_symbols (symbol \"L:S\" (property \"Value\" \"~Q\" (at 0 0 0)) (property \"Note\" \"~N~\" (at 0 0 0))\n"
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
    const auto texts = all_of<kicad::schematic::TextItem>(s->items());
    CHECK_EQ(texts[0].text.text, std::string("~{RESET} and ~{CS}"));
    CHECK_EQ(texts[1].text.text, std::string("~{WR}"));
    CHECK_EQ(texts[2].text.text, std::string("a~b ~{{x}} ~{A}) ~{B}}"));
    CHECK_EQ(texts[3].text.text, std::string("~{done}"));  // already the new notation
    CHECK_EQ(all_of<kicad::schematic::SheetItem>(s->items()).at(0).pins.at(0).text.text, std::string("~{EN}"));
    const auto alias = all_of<kicad::schematic::BusAliasItem>(s->items()).at(0);
    CHECK_EQ(alias.name, std::string("~{BUS}"));
    CHECK_EQ(alias.members.at(0), std::string("~{D0}"));

    const auto& library = kicad::get<kicad::Symbol>(s->librarySymbols().at(0));
    const auto props = all_of<kicad::schematic::Property>(library.items());
    CHECK_EQ(props[0].text.text, std::string("~{Q}"));
    CHECK_EQ(props[1].text.text, std::string("~N~"));  // only Value fields
    const auto body = all_of<kicad::schematic::SymbolBody>(library.items()).at(0);
    CHECK_EQ(all_of<kicad::schematic::TextItem>(body.items).at(0).text.text, std::string("~{T}x"));
    const auto pin = all_of<kicad::schematic::LibraryPin>(body.items).at(0);
    CHECK_EQ(pin.name->text.text, std::string("~{CLK}"));
    CHECK_EQ(pin.number->text.text, std::string(""));  // a lone ~ meant empty
    const auto symbol = all_of<kicad::schematic::SymbolInstanceItem>(s->items()).at(0);
    CHECK_EQ(symbol.properties[0].text.text, std::string("~X"));
    CHECK_EQ(symbol.properties[1].text.text, std::string(""));

    // Text was already in the new notation at 20210606; bus aliases until 20210621.
    const auto mid = kicad::Schematic::parse(sch("(text \"~A~\" (at 0 0 0) " + U + ") (bus_alias \"~B\" (members \"C\"))", "20210610"));
    REQUIRE_OK(mid);
    CHECK_EQ(all_of<kicad::schematic::TextItem>(mid->items()).at(0).text.text, std::string("~A~"));
    CHECK_EQ(all_of<kicad::schematic::BusAliasItem>(mid->items()).at(0).name, std::string("~{B}"));
    const auto later = kicad::Schematic::parse(sch("(bus_alias \"~B\" (members \"C\"))", "20210621"));
    CHECK_EQ(all_of<kicad::schematic::BusAliasItem>(later->items()).at(0).name, std::string("~B"));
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

    const kicad::schematic::Property* field(const kicad::schematic::SymbolInstanceItem& s, const std::string& name) {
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
                                     SHEET + "/a0000000-0000-4000-8000-0000000000e1\" (reference \"R8\")))",
                                 "20220101");
    const auto read = kicad::Schematic::parse(text, kicad::ReadOptions{.projectName = "proj"});
    REQUIRE_OK(read);
    const kicad::Schematic& s = read->value;
    const auto symbol = all_of<kicad::schematic::SymbolInstanceItem>(s.items()).at(0);
    REQUIRE(!symbol.instances.empty() && symbol.instances.size() == 1U);
    CHECK_EQ(symbol.instances.at(0).name, std::string("proj"));
    const auto& entry = symbol.instances.at(0).paths.at(0);
    CHECK_EQ(entry.path, "/" + SYM);  // the full path is retained
    CHECK_EQ(*entry.reference, std::string("R7"));
    CHECK_EQ(*entry.unit, 2);
    CHECK(entry.extra.empty());
    CHECK_EQ(field(symbol, "Value")->text.text, std::string("4k7"));
    const auto* footprint = field(symbol, "Footprint");
    REQUIRE(footprint != nullptr);
    CHECK_EQ(footprint->text.text, std::string("R_0603"));
    CHECK_EQ(*footprint->hide, true);
    CHECK((footprint->position == kicad::geo::RigidTransform{{10, 20}, kicad::Angled::degrees(0.0)}));
    // The entry for a symbol in another file of the hierarchy stays at the root.
    REQUIRE(!s._legacy().symbolInstances().empty() && s._legacy().symbolInstances().size() == 1U);
    CHECK_EQ(*s._legacy().symbolInstances().at(0).reference, std::string("R8"));

    const auto written = s.serialize();
    REQUIRE_OK(written);
    CHECK(written->find("(project \"proj\"") != std::string::npos);
    CHECK(written->find("(value") == std::string::npos);

    // Without a project context the project name is empty.
    const auto anonymous = kicad::Schematic::parse(text);
    REQUIRE_OK(anonymous);
    CHECK_EQ(all_of<kicad::schematic::SymbolInstanceItem>(anonymous->items()).at(0).instances.at(0).name, std::string(""));

    // A current file keeps its store as it is.
    const auto current = kicad::Schematic::parse(sch(symbolWithUuid(SYM) + "(symbol_instances (path \"/" + SYM + "\" (reference \"R1\")))"));
    REQUIRE_OK(current);
    CHECK_EQ(current->_legacy().symbolInstances().size(), 1U);
    CHECK(all_of<kicad::schematic::SymbolInstanceItem>(current->items()).at(0).instances.empty());
}

TEST_CASE("schematic: root sheet_instances move into each sheet") {
    const std::string store = "(sheet_instances (path \"/\" (page \"1\")) (path \"/" + SHEET + "\" (page \"2\")))";
    // Before 20221002 the paths are first prefixed with the root UUID.
    const auto early = kicad::Schematic::parse(sch(sheetWithUuid(SHEET) + store, "20220101"), kicad::ReadOptions{.projectName = "proj"});
    REQUIRE_OK(early);
    REQUIRE(!early->value.sheetInstances().empty() && early->value.sheetInstances().size() == 1U);
    CHECK_EQ(early->value.sheetInstances().at(0).path, "/" + ROOT);
    CHECK_EQ(*early->value.sheetInstances().at(0).page, std::string("1"));
    const auto sheet = all_of<kicad::schematic::SheetItem>(early->value.items()).at(0);
    REQUIRE(!sheet.instances.empty());
    CHECK_EQ(sheet.instances.at(0).name, std::string("proj"));
    CHECK_EQ(sheet.instances.at(0).paths.at(0).path, "/" + ROOT + "/" + SHEET);
    CHECK_EQ(*sheet.instances.at(0).paths.at(0).page, std::string("2"));

    // From 20221002 to 20221110 the paths are attached as they are.
    const auto mid = kicad::Schematic::parse(sch(sheetWithUuid(SHEET) + store, "20221105"));
    REQUIRE_OK(mid);
    CHECK_EQ(mid->sheetInstances().at(0).path, std::string("/"));
    CHECK_EQ(all_of<kicad::schematic::SheetItem>(mid->items()).at(0).instances.at(0).paths.at(0).path, "/" + SHEET);

    // From 20221110 the root store is the current form.
    const auto current = kicad::Schematic::parse(sch(sheetWithUuid(SHEET) + store, "20221110"));
    REQUIRE_OK(current);
    CHECK_EQ(current->sheetInstances().size(), 2U);
    CHECK(all_of<kicad::schematic::SheetItem>(current->items()).at(0).instances.empty());
}

TEST_CASE("schematic: historical per-symbol instance data") {
    // 20220404: default_instance values go to the symbol's fields and unit.
    const auto defaulted = kicad::Schematic::parse(
        sch(symbolWithUuid(SYM, "(default_instance (reference \"U1\") (unit 3) (value \"LM358\") (footprint \"SOIC-8\"))"), "20220404"));
    REQUIRE_OK(defaulted);
    const auto symbol = all_of<kicad::schematic::SymbolInstanceItem>(defaulted->items()).at(0);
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
    const auto moved = kicad::Schematic::parse(sch(symbolWithUuid(SYM, entry), "20221010"));
    REQUIRE_OK(moved);
    const auto m = all_of<kicad::schematic::SymbolInstanceItem>(moved->items()).at(0);
    CHECK(m.instances.at(0).paths.at(0).extra.empty());
    CHECK_EQ(field(m, "Value")->text.text, std::string("1k"));
    CHECK_EQ(field(m, "Footprint")->text.text, std::string("R_0805"));
    // From 20221126 they are unknown members, kept.
    const auto kept = kicad::Schematic::parse(sch(symbolWithUuid(SYM, entry), "20221126"));
    REQUIRE_OK(kept);
    const auto k = all_of<kicad::schematic::SymbolInstanceItem>(kept->items()).at(0);
    CHECK_EQ(k.instances.at(0).paths.at(0).extra.size(), 2U);
    CHECK_EQ(field(k, "Value")->text.text, std::string("old"));
}

TEST_CASE("schematic: variant in_bom is inverted before 20260306") {
    const std::string body =
        symbolWithUuid(SYM, "(instances (project \"p\" (path \"/" + ROOT +
                                "\" (reference \"R1\") (unit 1) (variant (name \"A\") (in_bom yes) (dnp no) (symbol_override \"L:T\")))))");
    const auto variantOf = [](const kicad::Schematic& s) {
        return all_of<kicad::schematic::SymbolInstanceItem>(s.items()).at(0).instances.at(0).paths.at(0).variants.at(0);
    };
    const auto old = kicad::Schematic::parse(sch(body, "20260101"));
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
    const auto current = kicad::Schematic::parse(sch(body, "20260306"));
    REQUIRE_OK(current);
    CHECK_EQ(*variantOf(*current).inBom, true);
    // The old bit must be a boolean to be inverted.
    expectError(sch(symbolWithUuid(SYM, "(instances (project \"p\" (path \"/x\" (variant (in_bom maybe)))))"), "20260101"), kicad::ErrorCode::InvalidValue,
                "maybe");
}

TEST_CASE("schematic: pin-map overrides on a placed symbol and its variants") {
    using kicad::schematic::PinMapEdit;
    using kicad::schematic::PinMapMode;
    // Members in any order; the last mode and map win; edits keep their order.
    const std::string body = symbolWithUuid(
        SYM, "(pin_map_override (edit \"3\" \"2\") (map \"A\") (mode identity) (map \"SOT\") (mode named_map) (edit \"1\" \"[4,5]\")) "
             "(instances (project \"p\" (path \"/" + ROOT + "\" (reference \"R1\") (unit 1) (variant (name \"V\") (pin_map_override (mode delegate))) "
             "(variant (name \"W\") (pin_map_override (mode library_default))) (variant (name \"X\") (dnp yes)))))");
    const auto parsed = kicad::Schematic::parse(sch(body));
    REQUIRE_OK(parsed);
    const auto symbol = all_of<kicad::schematic::SymbolInstanceItem>(parsed->items()).at(0);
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
    const auto identity = kicad::Schematic::parse(sch(symbolWithUuid(SYM, "(pin_map_override (map \"A\") (mode identity) (edit \"3\" \"2\"))")));
    REQUIRE_OK(identity);
    const auto rewritten = identity->serialize();
    REQUIRE_OK(rewritten);
    CHECK(test::flat(*rewritten).find("(pin_map_override (mode identity) (edit \"3\" \"2\"))") != std::string::npos);
    // An unknown mode is an error.
    expectError(sch(symbolWithUuid(SYM, "(pin_map_override (mode sideways))")), kicad::ErrorCode::InvalidValue, "sideways");
}

TEST_CASE("schematic: specification clarifications") {
    using kicad::ErrorCode;
    // Field id is inert in every version and is not written.
    const auto withId = kicad::Schematic::parse(sch(placed("(property \"Reference\" \"R1\" (at 0 0 0) (id 0))")));
    REQUIRE_OK(withId);
    CHECK(all_of<kicad::schematic::SymbolInstanceItem>(withId->items()).at(0).properties.at(0).extra.empty());

    // fields_autoplaced accepts the legacy absent-value form.
    const auto autoplaced = kicad::Schematic::parse(sch(placed("(fields_autoplaced)")));
    REQUIRE_OK(autoplaced);
    CHECK_EQ(all_of<kicad::schematic::SymbolInstanceItem>(autoplaced->items()).at(0).fieldsAutoplaced, true);

    // No-connects and bus entries take locked and custom properties too.
    const auto marks = kicad::Schematic::parse(sch("(no_connect (at 0 0) " + U +
                                                   " (locked yes) (custom_property \"a\" \"b\"))"
                                                   "(bus_entry (at 0 0) (size 1 1) " +
                                                   U + " (locked) (custom_property \"c\" \"d\"))"));
    REQUIRE_OK(marks);
    CHECK_EQ(all_of<kicad::schematic::NoConnectItem>(marks->items()).at(0).locked(), true);
    CHECK_EQ(all_of<kicad::schematic::BusEntryItem>(marks->items()).at(0).customProperties.at(0).value, std::string("d"));

    // Library pins have no UUID member: one is kept as unknown data.
    const auto pinUuid = kicad::Schematic::parse(sch("(lib_symbols (symbol \"L:S\" (symbol \"S_1_1\" (pin input line " + U + "))))"));
    REQUIRE_OK(pinUuid);
    const auto& library = kicad::get<kicad::Symbol>(pinUuid->librarySymbols().at(0));
    const auto pin = all_of<kicad::schematic::LibraryPin>(all_of<kicad::schematic::SymbolBody>(library.items()).at(0).items).at(0);
    CHECK_EQ(kicad::get<kicad::Unrecognized>(pin.extra.at(0)).name(), std::string("uuid"));

    // There is no tstamp spelling: it is not a UUID.
    expectError(sch("(junction (at 0 0) (tstamp \"a0000000-0000-4000-8000-0000000000bb\"))"), ErrorCode::MissingRequiredField, "(uuid ...)");
    const auto stamped = kicad::Schematic::parse(sch("(wire (pts (xy 0 0) (xy 1 1)) (tstamp \"t\"))", "20210101"));
    REQUIRE_OK(stamped);
    const auto wire = all_of<kicad::schematic::WireItem>(stamped->items()).at(0);
    CHECK(canonicalUuid(*wire.uuid));
    CHECK_EQ(kicad::get<kicad::Unrecognized>(wire.extra.at(0)).name(), std::string("tstamp"));

    // A legacy text box has no rotation: its text angle becomes 0.
    const auto box = kicad::Schematic::parse(sch("(text_box \"T\" (at 5 5 90) (start 1 2) (end 11 7) " + U + ")", "20220101"));
    REQUIRE_OK(box);
    CHECK((all_of<kicad::schematic::TextBoxItem>(box->items()).at(0).position() == kicad::geo::RigidTransform{{1, 2}, kicad::Angled::degrees(0.0)}));

    // Embedded-file data is delimited by | atoms, joined to the chunks or not.
    const auto joined = kicad::Schematic::parse(sch("(embedded_files (file (name \"m\") (type model) (data |AAAA BBBB|) (checksum \"C\")))"));
    REQUIRE_OK(joined);
    CHECK((*kicad::get<kicad::EmbeddedFile>(joined->embeddedFiles().at(0)).data == kicad::StringList{"AAAA", "BBBB"}));
    expectError(sch("(embedded_files (file (name \"m\") (type model) (data AAAA)))"), ErrorCode::InvalidValue, "delimited by | atoms");
    expectError(sch("(embedded_files (file (name m|n) (type model)))"), ErrorCode::InvalidSyntax, "'|'");
    expectError(sch("(embedded_files (file (name \"m\") (type model) (data | AA$A |)))"), ErrorCode::InvalidValue, "not base64");
}

TEST_CASE("schematic: writer policy and current-file requirements") {
    // A non-cardinal label angle is retained on read but not written strictly.
    const auto odd = kicad::Schematic::parse(sch("(label \"X\" (at 0 0 45) " + U + ")"));
    REQUIRE_OK(odd);
    CHECK_EQ(all_of<kicad::schematic::TextItem>(odd->items()).at(0).position().angle, kicad::Angled::degrees(45.0));
    const auto strict = odd->serialize();
    REQUIRE(!strict);
    CHECK(strict.error().code == kicad::ErrorCode::InvalidValue);
    CHECK(strict.error().message.find("0, 90, 180 or 270") != std::string::npos);
    CHECK(odd->serialize(kicad::WriteOptions{.validation = kicad::Validation::Lenient}).has_value());
    CHECK(kicad::Schematic::parse(sch(placed("", "450"))).has_value());
    CHECK(!(*kicad::Schematic::parse(sch(placed("", "30")))).serialize().has_value());
    CHECK((*kicad::Schematic::parse(sch(placed("", "-90")))).serialize().has_value());

    // Members required in current output are optional in older files.
    const auto older = kicad::Schematic::parse(sch("(symbol (lib_id \"L:S\") (at 0 0 0) " + U + ")", "20250101"));
    REQUIRE_OK(older);
    // ...but must be supplied before the schematic can be written.
    CHECK(!older->serialize().has_value());
}

TEST_CASE("schematic: versions and the vertical bar") {
    using kicad::ErrorCode;
    expectError(sch("", "20261016"), ErrorCode::UnsupportedVersion, "newer");
    expectError("(kicad_sch (uuid \"x\"))", ErrorCode::MissingRequiredField, "(version ...)");
    expectError("(kicad_pcb (version 20261015))", ErrorCode::InvalidValue, "kicad_sch");
    expectError(sch("(page \"A3\")"), ErrorCode::InvalidValue, "spelling before format 20200506");
    expectError(sch("(paper \"A3\")", "20200505"), ErrorCode::InvalidValue, "begins at format 20200506");
    expectError(sch("(text a|b (at 0 0 0) " + U + ")"), ErrorCode::InvalidSyntax, "'|'");
    CHECK(kicad::Schematic::parse(sch("(text a|b (at 0 0 0) " + U + ")", "20240619")).has_value());
    const auto newer = kicad::Schematic::parse(sch("", "20300101"), kicad::ReadOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(newer);
    CHECK(!newer->value.serialize().has_value());
    CHECK(newer->value.serialize(kicad::WriteOptions{.allowVersionDowngrade = true}).has_value());
}

TEST_CASE("schematic: lenient mode keeps invalid data verbatim") {
    const std::string text = sch("(junction (at 0 0) (diameter big) " + U + ")\n(wire (pts (xy 0 0)) " + U + ")");
    CHECK(!kicad::Schematic::parse(text).has_value());
    const auto result = kicad::Schematic::parse(text, kicad::ReadOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(result);
    CHECK_EQ(result->diagnostics.size(), 2U);
    CHECK_EQ(all_of<kicad::schematic::JunctionItem>(result->value.items()).at(0).extra.size(), 1U);
    CHECK_EQ(kicad::get<kicad::Unrecognized>(all_of<kicad::schematic::WireItem>(result->value.items()).at(0).extra.at(0)).name(), std::string("pts"));
    const auto out = result->value.serialize(kicad::WriteOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(out);
    CHECK(out->find("(diameter big)") != std::string::npos);
    CHECK(!result->value.validate().empty());
}

TEST_CASE("schematic: building a schematic from code") {
    kicad::Schematic s = kicad::Schematic();
    REQUIRE(s.rootSheetId().has_value());
    CHECK(canonicalUuid(*s.rootSheetId()));
    kicad::schematic::WireItem w;
    w.points = {kicad::Point2d{0, 0}, kicad::Point2d{10, 0}};
    w.uuid = kicad::newUuid();
    REQUIRE_OK(s.transaction("Edit", [&](auto& m) { m.addItem(w); }));
    kicad::schematic::TextItem label;
    label.kind = kicad::schematic::TextKind::HierarchicalLabel;
    label.text.text = "OUT";
    label.setPosition(kicad::geo::RigidTransform{{10, 0}, kicad::Angled::degrees(180.0)});
    label.shape = kicad::schematic::LabelShape::Output;
    label.uuid() = kicad::newUuid();
    REQUIRE_OK(s.transaction("Edit", [&](auto& m) { m.addItem(label); }));
    kicad::schematic::SymbolInstanceItem sym;
    sym.libraryId = "Device:R";
    sym.setPosition(kicad::geo::RigidTransform{{5, 5}, kicad::Angled::degrees(0.0)});
    sym.unit = 1;
    sym.bodyStyle = 0;
    sym.excludeFromSimulation = false;
    sym.inBom = true;
    sym.onBoard = true;
    sym.inPositionFiles = true;
    sym.doNotPopulate = false;
    sym.mirror = kicad::schematic::Mirror{false, true};
    sym.uuid() = kicad::newUuid();
    kicad::schematic::Property reference;
    reference.name = "Reference";
    reference.text.text = "R1";
    reference.position = kicad::geo::RigidTransform{{5, 4}, kicad::Angled::degrees(0.0)};
    sym.properties.push_back(reference);
    sym.pins.push_back(kicad::schematic::SymbolInstancePin{"1", kicad::newUuid(), std::nullopt});
    REQUIRE_OK(s.transaction("Edit", [&](auto& m) { m.addItem(sym); }));

    const auto text = s.serialize();
    REQUIRE_OK(text);
    CHECK(text->find("(hierarchical_label \"OUT\"\n    (shape output)\n    (at 10 0 180)") != std::string::npos);
    CHECK(text->find("(mirror y)") != std::string::npos);
    const auto reread = kicad::Schematic::parse(*text);
    REQUIRE_OK(reread);
    CHECK(*reread == s);

    // Required members are enforced on write.
    kicad::Schematic bad = kicad::Schematic();
    kicad::schematic::WireItem nameless;
    nameless.points = {kicad::Point2d{0, 0}, kicad::Point2d{1, 0}};
    REQUIRE_OK(bad.transaction("Edit", [&](auto& m) { m.addItem(nameless); }));
    const auto refused = bad.serialize();
    REQUIRE(!refused);
    CHECK(refused.error().code == kicad::ErrorCode::MissingRequiredField);
}

TEST_CASE("schematic: files") {
    namespace fs = std::filesystem;
    const fs::path directory = fs::temp_directory_path() / "kicad_rw_schematic_test";
    fs::remove_all(directory);
    fs::create_directories(directory);
    const auto source = kicad::Schematic::read(fs::path(KICAD_RW_TEST_DATA_DIR) / "full.kicad_sch");
    REQUIRE_OK(source);
    REQUIRE_OK(source->write(directory / "copy.kicad_sch"));
    const auto reread = kicad::Schematic::read(directory / "copy.kicad_sch");
    REQUIRE_OK(reread);
    CHECK(*reread == *source);
    CHECK(kicad::Schematic::read(directory / "copy.kicad_pcb").error().code == kicad::ErrorCode::InvalidFileName);
    std::ofstream(directory / "newer.kicad_sch") << "(kicad_sch (version 20990101))";
    const auto refused = source->write(directory / "newer.kicad_sch");
    REQUIRE(!refused);
    CHECK(refused.error().code == kicad::ErrorCode::UnsupportedVersion);
    fs::remove_all(directory);
}

TEST_CASE("schematic: effects hide and href") {
    const auto s =
        kicad::Schematic::parse(sch("(text \"t\" (exclude_from_sim no) (at 0 0 0) (effects (font (size 1 1)) (hide yes) "
                                    "(href \"https://example.com\") (hyperlink \"old\")) " +
                                    U + ")"));
    REQUIRE_OK(s);
    const auto t = all_of<kicad::schematic::TextItem>(s->items()).at(0);
    CHECK_EQ(*t.text.hidden, true);
    CHECK_EQ(*t.text.hyperlink, std::string("https://example.com"));
    CHECK_EQ(t.effectsExtra.size(), 1U);  // `hyperlink` is not a schematic spelling: kept as unknown
    const auto text = s->serialize();
    REQUIRE_OK(text);
    CHECK(test::flat(*text).find("(hide yes) (href \"https://example.com\")") != std::string::npos);
}

namespace {

    kicad::schematic::SheetItem sheetNamed(const std::string& uuid, const std::string& name, const std::string& file, const std::string& parentPath,
                                           const std::string& page) {
        kicad::schematic::SheetItem sheet;
        sheet.uuid() = kicad::Uuid(uuid);
        kicad::schematic::Property sheetName;
        sheetName.name = "Sheetname";
        sheetName.text.text = name;
        kicad::schematic::Property sheetFile;
        sheetFile.name = "Sheetfile";
        sheetFile.text.text = file;
        sheet.properties = {sheetName, sheetFile};
        sheet.instances.push_back({.name = "demo", .paths = {{.path = parentPath, .page = page}}});
        return sheet;
    }

    kicad::Schematic schematicWith(std::vector<kicad::schematic::SheetItem> sheets) {
        kicad::schematic::Content content;
        content.rootSheetId = kicad::Uuid("r");
        for (auto& sheet : sheets) {
            content.items.emplace_back(std::move(sheet));
        }
        return kicad::Schematic(std::move(content));
    }

}  // namespace

TEST_CASE("schematic: hierarchy reads sheet files") {
    namespace fs = std::filesystem;
    const fs::path directory = fs::temp_directory_path() / "kicad_rw_hierarchy_test";
    fs::remove_all(directory);
    fs::create_directories(directory / "sub");

    // demo -> a (sub/a.kicad_sch, by ${KIPRJMOD}) -> b twice (b.kicad_sch beside a); demo -> missing; b -> self.
    REQUIRE_OK(schematicWith({sheetNamed("bb", "Loop", "b.kicad_sch", "/r/aa/b1", "9")}).write(directory / "sub" / "b.kicad_sch"));
    REQUIRE_OK(schematicWith({sheetNamed("b1", "B1", "b.kicad_sch", "/r/aa", "3"), sheetNamed("b2", "B2", "b.kicad_sch", "/r/aa", "4")})
                   .write(directory / "sub" / "a.kicad_sch"));
    auto root = schematicWith({sheetNamed("aa", "A", "${KIPRJMOD}/sub/a.kicad_sch", "/r", "2"), sheetNamed("mm", "M", "missing.kicad_sch", "/r", "5")});
    kicad::schematic::SheetInstance rootPage;
    rootPage.path = "/";
    rootPage.page = "1";
    REQUIRE_OK(root.transaction("pages", [&](auto& m) {
        m.addSheetInstance(rootPage);
        return kicad::Result<void>{};
    }));

    kicad::Environment environment;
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
    CHECK(a.children[0]->children[0].error().code == kicad::ErrorCode::InvalidValue);

    CHECK(!tree.children[1]);
    CHECK(tree.children[1].error().code == kicad::ErrorCode::IoError);

    fs::remove_all(directory);
}

TEST_CASE("schematic: hierarchy without a project path") {
    const auto tree = schematicWith({sheetNamed("aa", "A", "a.kicad_sch", "/r", "2")}).hierarchy(kicad::Environment{});
    REQUIRE(tree.children.size() == 1U);
    REQUIRE(!tree.children[0]);
    CHECK(tree.children[0].error().code == kicad::ErrorCode::InvalidArgument);
}

TEST_CASE("schematic: nets are those its labels name") {
    auto schematic = kicad::Schematic::parse(fixture("full.kicad_sch"));
    REQUIRE_OK(schematic);
    CHECK((schematic->nets() == std::vector<kicad::NetName>{{"SDA"}, {"VCC"}, {"CLK"}}));  // not the directive label
    const auto first = std::ranges::find_if(schematic->items(), [](const auto& item) {
        const auto* text = kicad::getIf<kicad::schematic::TextItem>(&item);
        return text != nullptr && text->text.text == "SDA";
    });
    REQUIRE(first != schematic->items().end());
    auto renamed = kicad::get<kicad::schematic::TextItem>(*first);
    renamed.text.text = "SCL";
    const auto id = schematic->itemIds().at(static_cast<std::size_t>(first - schematic->items().begin()));
    REQUIRE_OK(schematic->transaction("Rename", [&](auto& m) { return m.replaceItem(id, renamed); }));
    CHECK((schematic->nets() == std::vector<kicad::NetName>{{"SCL"}, {"VCC"}, {"CLK"}}));
}

namespace {

    kicad::schematic::TextItem label(kicad::schematic::TextKind kind, const std::string& name) {
        kicad::schematic::TextItem t;
        t.kind = kind;
        t.text.text = name;
        t.uuid() = kicad::Uuid("label-" + name);
        if (kind != kicad::schematic::TextKind::Label) {
            t.shape = kicad::schematic::LabelShape::Input;
        }
        return t;
    }

    kicad::schematic::SymbolInstanceItem powerSymbol(const std::string& libraryId, const std::string& value) {
        kicad::schematic::SymbolInstanceItem s;
        s.libraryId = libraryId;
        s.unit = 1;
        s.bodyStyle = 1;
        s.excludeFromSimulation = false;
        s.inBom = false;
        s.onBoard = false;
        s.inPositionFiles = false;
        s.doNotPopulate = false;
        s.uuid() = kicad::Uuid("symbol-" + value);
        kicad::schematic::Property v;
        v.name = "Value";
        v.text.text = value;
        s.properties = {v};
        return s;
    }

    kicad::Symbol powerDefinition(const std::string& libraryId, kicad::schematic::PowerKind kind) {
        kicad::Symbol s;
        s.setLibraryId(libraryId);
        s.setPower(kind);
        return s;
    }

}  // namespace

TEST_CASE("schematic: nets of the whole hierarchy") {
    namespace fs = std::filesystem;
    using kicad::schematic::TextKind;
    const fs::path directory = fs::temp_directory_path() / "kicad_rw_hierarchy_nets_test";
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
        m.addLibrarySymbol(powerDefinition("power:GND", kicad::schematic::PowerKind::Global));
        m.addLibrarySymbol(powerDefinition("power:LOCAL", kicad::schematic::PowerKind::Local));
        kicad::Symbol resistor;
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
    kicad::Environment environment;
    environment.projectPath = directory / "demo.kicad_pro";
    const std::vector<kicad::NetName> expected = {{"/SDA"}, {"VBUS"}, {"/A/SDA"}, {"/A/CLK"}, {"GND"}, {"/A/VREF"}, {"/B{slash}2/SDA"}, {"/B{slash}2/CLK"}, {"/B{slash}2/VREF"}};  // a slash in a sheet name escaped
    CHECK((root.nets(environment) == expected));

    fs::remove_all(directory);
}

TEST_CASE("schematic: visiting each sheet") {
    namespace fs = std::filesystem;
    const fs::path directory = fs::temp_directory_path() / "kicad_rw_for_each_sheet_test";
    fs::remove_all(directory);
    fs::create_directories(directory);

    // root places A (which places C) and B; a missing sheet is skipped.
    REQUIRE_OK(schematicWith({}).write(directory / "c.kicad_sch"));
    REQUIRE_OK(schematicWith({}).write(directory / "b.kicad_sch"));
    REQUIRE_OK(schematicWith({sheetNamed("c1", "C", "c.kicad_sch", "/r/a1", "3")}).write(directory / "a.kicad_sch"));
    auto root = schematicWith(
        {sheetNamed("a1", "A", "a.kicad_sch", "/r", "2"), sheetNamed("mm", "M", "missing.kicad_sch", "/r", "4"),
         sheetNamed("b1", "B", "b.kicad_sch", "/r", "5")});
    kicad::Environment environment;
    environment.projectPath = directory / "demo.kicad_pro";

    const auto names = [&](auto... order) {
        std::vector<std::string> result;
        root.forEachSheet(
            environment,
            [&](const kicad::Schematic& document, const kicad::SchematicSheet& sheet) {
                if (!sheet.parentPath) {
                    CHECK(&document == &root);
                }
                result.push_back(sheet.name.value_or("/"));
            },
            order...);
        return result;
    };
    CHECK((names() == std::vector<std::string>{"/", "A", "C", "B"}));
    CHECK((names(kicad::SheetOrder::DepthFirst) == std::vector<std::string>{"/", "A", "C", "B"}));
    CHECK((names(kicad::SheetOrder::BreadthFirst) == std::vector<std::string>{"/", "A", "B", "C"}));

    // With an error handler, the missing sheet is reported in its place.
    for (const auto order : {kicad::SheetOrder::DepthFirst, kicad::SheetOrder::BreadthFirst}) {
        std::vector<std::string> visited;
        root.forEachSheet(
            environment, [&](const kicad::Schematic&, const kicad::SchematicSheet& sheet) { visited.push_back(sheet.name.value_or("/")); },
            [&](const std::string& parentPath, const kicad::Error&) { visited.push_back("error under " + parentPath); }, order);
        const std::vector<std::string> expected = order == kicad::SheetOrder::DepthFirst ? std::vector<std::string>{"/", "A", "C", "error under /r", "B"}
                                                                                         : std::vector<std::string>{"/", "A", "error under /r", "B", "C"};
        CHECK((visited == expected));
    }

    fs::remove_all(directory);
}

TEST_CASE("schematic: placeSymbol caches the definition and places its pins") {
    const auto library = kicad::SymbolLibrary::read(std::string(KICAD_RW_TEST_DATA_DIR) + "/full.kicad_symdir/R.kicad_sym");
    REQUIRE_OK(library);
    kicad::Symbol definition = kicad::get<kicad::Symbol>(library->symbols().at(0));
    definition.setLibraryId("Device:R");

    kicad::Schematic sheet;
    const kicad::geo::RigidTransform at{kicad::Point2d{100.0, 50.0}};
    kicad::schematic::SymbolInstanceItem placed;
    REQUIRE_OK(sheet.transaction("Place", [&](auto& m) { placed = m.placeSymbol(definition, at, "R1"); }));
    REQUIRE_OK(sheet.transaction("Place", [&](auto& m) { m.placeSymbol(definition, at, "R2", 1); }));

    CHECK_EQ(sheet.librarySymbols().size(), 1U);
    CHECK_EQ(sheet.items().size(), 2U);
    CHECK(placed == kicad::get<kicad::schematic::SymbolInstanceItem>(sheet.items().at(0)));
    CHECK_EQ(placed.libraryId, std::string("Device:R"));
    CHECK_EQ(*placed.unit, 1);
    CHECK(placed.uuid().has_value());
    CHECK_EQ(placed.pins.size(), 2U);
    const auto reference = std::ranges::find(placed.properties, std::string("Reference"), &kicad::schematic::Property::name);
    REQUIRE(reference != placed.properties.end());
    CHECK_EQ(reference->text.text, std::string("R1"));
    CHECK(sheet.validate().empty());
    REQUIRE(sheet.canUndo());
}

TEST_CASE("schematic: cached bodies are named without the library prefix") {
    kicad::Symbol symbol;
    symbol.setLibraryId("74xGxx:74AHCT1G125");
    const auto unitAndStyle = [&](std::string name) { return kicad::schematic::bodyUnitAndStyle(symbol, kicad::schematic::SymbolBody{std::move(name), std::nullopt, {}}); };
    CHECK((unitAndStyle("74AHCT1G125_1_2") == std::pair<std::int64_t, std::int64_t>{1, 2}));
    CHECK((unitAndStyle("74AHCT1G125_0_1") == std::pair<std::int64_t, std::int64_t>{0, 1}));
    CHECK(!unitAndStyle("74xGxx:74AHCT1G125_1_2"));  // the full ID is malformed
    CHECK(!unitAndStyle("74xGxx_1_1"));
    CHECK(!unitAndStyle("Other_1_1"));
}
