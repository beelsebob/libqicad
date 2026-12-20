/// @file
/// Reading, writing and validating .kicad_sym symbol libraries.
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <variant>

#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/EmbeddedFiles.hpp"
#include "QiCad/Geometry/Arc.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Bezier.hpp"
#include "QiCad/Geometry/Ellipse.hpp"
#include "QiCad/Geometry/EllipseArc.hpp"
#include "QiCad/Geometry/RigidTransform.hpp"
#include "QiCad/Geometry/RoundBox.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Schematic.hpp"
#include "QiCad/Schematic/FootprintAssociation.hpp"
#include "QiCad/Schematic/LibraryPin.hpp"
#include "QiCad/Schematic/Property.hpp"
#include "QiCad/Schematic/ShapeItem.hpp"
#include "QiCad/Schematic/Symbol.hpp"
#include "QiCad/Schematic/TextItem.hpp"
#include "QiCad/Symbol.hpp"
#include "QiCad/SymbolLibrary.hpp"
#include "QiCad/Unrecognized.hpp"
#include "TestFramework.hpp"

namespace {

    /// Whether `a` and `b` are within 1e-9 mm of each other.
    bool near(const qicad::Point2d& a, const qicad::Point2d& b) {
        return (a - b).magnitude() < 1e-9;
    }

    /// The circular arc `graphic` holds (failing the test when it holds another shape).
    qicad::geo::Arc2d arcOf(const qicad::schematic::ShapeItem& graphic) {
        const auto* arc = qicad::getIf<qicad::geo::Arc2d>(&graphic.shape);
        if (!arc) {
            test::fail(__FILE__, __LINE__, "not a circular arc");
            throw test::Abort{};
        }
        return *arc;
    }

    using qicad::ErrorCode;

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

    /// A library around `body`.
    std::string library(const std::string& body, const std::string& version = "20261130") {
        return "(kicad_symbol_lib (version " + version + ") (generator \"test\")\n" + body + "\n)";
    }

    /// A current pin with every member a current writer emits.
    std::string pin(const std::string& number, const std::string& more = "") {
        return "(pin passive line (at 0 0 0) (length 2.54) (name \"P" + number + "\") (number \"" + number + "\") " + more + ")";
    }

    void expectError(const std::string& text, ErrorCode code, const std::string& fragment) {
        const auto result = qicad::SymbolLibrary::parse(text);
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

    const qicad::Symbol& symbol(const qicad::SymbolLibrary& l, std::string_view name) {
        const auto* s = l.find(name);
        if (s == nullptr) {
            test::fail(__FILE__, __LINE__, "no symbol " + std::string(name));
            throw test::Abort{};
        }
        return *s;
    }

    const qicad::schematic::SymbolBody& body(const qicad::Symbol& s, std::size_t index) {
        std::size_t seen = 0;
        for (const auto& item : s.items()) {
            if (const auto* b = qicad::getIf<qicad::schematic::SymbolBody>(&item); b && seen++ == index) {
                return *b;
            }
        }
        test::fail(__FILE__, __LINE__, "missing body " + std::to_string(index) + " of " + s.libraryId());
        throw test::Abort{};
    }

    std::size_t positionOf(const std::string& text, std::string_view what) {
        const auto at = text.find(what);
        if (at == std::string::npos) {
            test::fail(__FILE__, __LINE__, "missing \"" + std::string(what) + "\" in output");
        }
        return at;
    }

}  // namespace

TEST_CASE("symbol library: full fixture parses with typed values") {
    const auto parsed = qicad::SymbolLibrary::parse(fixture("full.kicad_sym"));
    REQUIRE_OK(parsed);
    const qicad::SymbolLibrary& l = *parsed;
    CHECK_EQ(l.version(), 20261130);
    CHECK_EQ(l.generator()->name, std::string("kicad_symbol_editor"));
    CHECK_EQ(*l.generator()->version, std::string("10.99"));
    CHECK_EQ(l.leadingComments().size(), 1U);
    CHECK_EQ(l.trailingComments().at(0).text, std::string(" trailing comment"));
    CHECK_EQ(all_of<qicad::Symbol>(l.symbols()).size(), 4U);
    CHECK_EQ(rawLists(l.symbols(), "future_root_form").size(), 1U);

    const auto& r = symbol(l, "R");
    CHECK(!r.extends());
    CHECK(!r.power());
    CHECK_EQ(*r.pinNumbers()->hide, true);
    CHECK_EQ(*r.pinNames()->offset, 0.0);
    CHECK_EQ(*r.pinNames()->hide, false);
    CHECK(r.bodyStyles()->demorgan);
    CHECK((r.bodyStyles()->names == qicad::StringList{"Alt"}));
    CHECK_EQ(*r.excludeFromSimulation(), false);
    CHECK_EQ(*r.inBom(), true);
    CHECK_EQ(*r.onBoard(), true);
    CHECK_EQ(*r.inPositionFiles(), true);
    CHECK_EQ(*r.duplicatePinNumbersAreJumpers(), true);
    REQUIRE(!r.jumperPinGroups().empty() && r.jumperPinGroups().size() == 2U);
    CHECK((r.jumperPinGroups().at(0) == qicad::StringList{"1", "2"}));
    CHECK((r.jumperPinGroups().at(1) == qicad::StringList{"3"}));

    const auto props = all_of<qicad::schematic::Property>(r.items());
    REQUIRE(props.size() == 3U);
    CHECK_EQ(props[0].name, std::string("Reference"));
    CHECK_EQ(props[0].position.angle, qicad::Angled::degrees(90.0));
    CHECK_EQ(*props[0].showName, false);
    CHECK_EQ(*props[0].doNotAutoplace, false);
    CHECK_EQ(*props[0].hide, false);
    CHECK_EQ(*props[1].text.font.thickness, 0.2);  // a current file: already the base width
    CHECK(props[1].text.justification->horizontal == qicad::HorizontalJustification::Left);
    CHECK_EQ(props[1].customProperties.at(0).value, std::string("fixture"));
    CHECK(props[2].isPrivate);
    CHECK_EQ(props[2].text.text, std::string("resistor"));

    REQUIRE(r.associatedFootprints() && r.associatedFootprints()->footprints.size() == 2U);
    CHECK_EQ(r.associatedFootprints()->footprints[0].footprint, std::string("Resistor_SMD:R_0603"));
    CHECK_EQ(*r.associatedFootprints()->footprints[0].map, std::string("default"));
    CHECK(!r.associatedFootprints()->footprints[1].map);
    REQUIRE(r.pinMaps() && r.pinMaps()->maps.size() == 1U);
    CHECK_EQ(r.pinMaps()->maps[0].name, std::string("default"));
    CHECK((r.pinMaps()->maps[0].entries.at(1) == qicad::schematic::SymbolPinMapEntry{"2", "B"}));
    CHECK_EQ(*r.embeddedFonts(), false);
    REQUIRE(!r.embeddedFiles().empty() && r.embeddedFiles().size() == 1U);
    const auto& file = qicad::get<qicad::EmbeddedFile>(r.embeddedFiles().at(0));
    CHECK(file.type == qicad::EmbeddedFileType::Datasheet);
    CHECK((*file.data == qicad::StringList{"KLUv/QBYAQAA"}));
    CHECK_EQ(*file.checksum, std::string("ABCDEF"));

    const auto& art = body(r, 0);
    CHECK((qicad::schematic::bodyUnitAndStyle(r, art) == std::pair<std::int64_t, std::int64_t>{0, 1}));
    CHECK(!art.unitName);
    const auto graphics = all_of<qicad::schematic::ShapeItem>(art.items);
    REQUIRE(graphics.size() == 7U);
    REQUIRE(qicad::holdsAlternative<qicad::geo::RoundBox2d>(graphics[0].shape));
    CHECK_EQ(qicad::get<qicad::geo::RoundBox2d>(graphics[0].shape).radius, 0.2);
    CHECK(!graphics[0].isPrivate);
    CHECK_EQ(graphics[0].customProperties.at(0).name, std::string("kind"));
    CHECK(qicad::holdsAlternative<qicad::geo::BRep2d>(graphics[1].shape));
    CHECK(graphics[1].isPrivate);
    CHECK(graphics[1].startShape->style == qicad::LineEndingStyle::Arrow);
    CHECK_EQ(*graphics[1].startShape->length, 1.0);
    CHECK(graphics[1].endShape->style == qicad::LineEndingStyle::Circle);
    CHECK(graphics[1].stroke->type == qicad::StrokeType::Dash);
    CHECK(near(arcOf(graphics[2]).midPoint(), qicad::Point2d{1, 0}));
    CHECK(graphics[3].fill->type == qicad::schematic::FillType::Color);
    CHECK(qicad::holdsAlternative<qicad::geo::Bezier2d>(graphics[4].shape));
    REQUIRE(qicad::holdsAlternative<qicad::geo::Ellipse2d>(graphics[5].shape));
    CHECK_EQ(qicad::get<qicad::geo::Ellipse2d>(graphics[5].shape).rotation, qicad::Angled::degrees(30.0));
    REQUIRE(qicad::holdsAlternative<qicad::geo::EllipseArc2d>(graphics[6].shape));
    CHECK_EQ(qicad::get<qicad::geo::EllipseArc2d>(graphics[6].shape).end(), qicad::Angled::degrees(90.0));
    const auto texts = all_of<qicad::schematic::TextItem>(art.items);
    REQUIRE(texts.size() == 1U);
    CHECK_EQ(texts[0].position().angle, qicad::Angled::tenthsOfDegree(900.0));  // tenths of a degree, as stored
    CHECK_EQ(texts[0].position().angle.degrees(), 90.0);
    CHECK_EQ(*texts[0].text.hyperlink, std::string("https://example.com/r"));
    CHECK(texts[0].effectsExtra.empty());
    const auto boxes = all_of<qicad::schematic::TextBoxItem>(art.items);
    REQUIRE(boxes.size() == 1U);
    CHECK(boxes[0].isPrivate);
    CHECK_EQ(boxes[0].text.text, std::string("note"));
    CHECK_EQ(boxes[0].margins->left, 0.1);

    const auto& unit = body(r, 1);
    CHECK((qicad::schematic::bodyUnitAndStyle(r, unit) == std::pair<std::int64_t, std::int64_t>{1, 1}));
    CHECK_EQ(*unit.unitName, std::string("Main"));
    const auto pins = all_of<qicad::schematic::LibraryPin>(unit.items);
    REQUIRE(pins.size() == 2U);
    CHECK(pins[0].type == qicad::schematic::PinElectricalType::Passive);
    CHECK_EQ(pins[0].at->angle, qicad::Angled::degrees(270.0));
    CHECK_EQ(*pins[0].length, 1.27);
    CHECK_EQ(pins[0].name->text.text, std::string("~"));  // a literal tilde in a current file
    CHECK_EQ(pins[0].number->text.text, std::string("1"));
    REQUIRE(pins[0].alternates.size() == 1U);
    CHECK(pins[0].alternates[0].type == qicad::schematic::PinElectricalType::Input);
    CHECK(pins[0].alternates[0].style == qicad::schematic::PinGraphicStyle::Inverted);
    CHECK_EQ(pins[0].customProperties.at(0).value, std::string("test"));
    CHECK(pins[1].style == qicad::schematic::PinGraphicStyle::Clock);
    CHECK_EQ(*pins[1].hide, true);
    CHECK_EQ(pins[1].name->text.text, std::string());

    const auto& derived = symbol(l, "R_Small");
    CHECK_EQ(*derived.extends(), std::string("R"));
    CHECK(all_of<qicad::schematic::SymbolBody>(derived.items()).empty());  // inheritance is not expanded
    CHECK_EQ(rawLists(derived.items(), "future_member").size(), 1U);
    CHECK(*symbol(l, "GND").power() == qicad::schematic::PowerKind::Global);
    CHECK(*symbol(l, "VCC_LOCAL").power() == qicad::schematic::PowerKind::Local);
}

TEST_CASE("symbol library: fixture round-trips through the writer") {
    const auto parsed = qicad::SymbolLibrary::parse(fixture("full.kicad_sym"));
    REQUIRE_OK(parsed);
    const auto text = parsed->serialize();
    REQUIRE_OK(text);
    const auto again = qicad::SymbolLibrary::parse(*text);
    REQUIRE_OK(again);
    CHECK(*again == *parsed);
    CHECK(parsed->validate().empty());

    // Writer spellings and order.
    CHECK(text->find("(version 20261130)") != std::string::npos);
    CHECK(text->find("(generator \"kicad_symbol_editor\")") != std::string::npos);
    CHECK(test::flat(*text).find("(jumper_pin_groups (\"1\" \"2\") (\"3\"))") != std::string::npos);
    CHECK(text->find("(polyline private") != std::string::npos);
    CHECK(text->find("(text_box private \"note\"") != std::string::npos);
    CHECK(text->find("(property private \"ki_keywords\"") != std::string::npos);
    CHECK(text->find("(data | KLUv/QBYAQAA |)") != std::string::npos);
    const auto fields = positionOf(*text, "(property private \"ki_keywords\"");
    const auto associations = positionOf(*text, "(associated_footprints");
    const auto maps = positionOf(*text, "(pin_maps");
    const auto firstBody = positionOf(*text, "(symbol \"R_0_1\"");
    const auto fonts = positionOf(*text, "(embedded_fonts no)");
    CHECK(fields < associations);
    CHECK(associations < maps);
    CHECK(maps < firstBody);
    CHECK(firstBody < fonts);
}

TEST_CASE("symbol library: a new library is written by qicad") {
    auto l = qicad::SymbolLibrary();
    REQUIRE_OK(l.transaction("Edit", [&](auto& m) { m.setGenerator(std::nullopt); }));
    qicad::Symbol s;
    s.libraryId() = "Q";
    qicad::schematic::SymbolBody b;
    b.name = "Q_1_1";
    qicad::schematic::LibraryPin p;
    p.at = qicad::geo::RigidTransform{{0, 0}, qicad::Angled::degrees(90.0)};
    p.length = 2.54;
    p.name = qicad::schematic::PinText{qicad::Text{.text = "B"}, {}, {}};
    p.number = qicad::schematic::PinText{qicad::Text{.text = "1"}, {}, {}};
    b.items.emplace_back(p);
    s.items().emplace_back(b);
    REQUIRE_OK(l.transaction("Edit", [&](auto& m) { m.addSymbol(s); }));
    const auto text = l.serialize();
    REQUIRE_OK(text);
    CHECK(text->find("(generator \"qicad\")") != std::string::npos);
    CHECK(text->find("(generator_version \"") != std::string::npos);
    const auto back = qicad::SymbolLibrary::parse(*text);
    REQUIRE_OK(back);
    CHECK_EQ(all_of<qicad::schematic::LibraryPin>(body(symbol(*back, "Q"), 0).items).at(0).number->text.text, std::string("1"));
}

TEST_CASE("symbol library: document structure and versions") {
    expectError("(kicad_symbol_lib (generator \"x\"))", ErrorCode::MissingRequiredField, "version");
    expectError("(kicad_sch (version 20261130))", ErrorCode::InvalidValue, "kicad_symbol_lib");
    expectError(library("", "20261131"), ErrorCode::UnsupportedVersion, "20261131");
    expectError("(kicad_symbol_lib (version 20261130) (version 20261130))", ErrorCode::DuplicateEntry, "version");
    expectError(library("(generator \"again\")"), ErrorCode::DuplicateEntry, "generator");

    // A newer version reads leniently with a diagnostic, and is not written
    // without an explicit downgrade.
    const auto newer = qicad::SymbolLibrary::parse(library("(symbol \"A\")", "20270101"), qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(newer);
    CHECK_EQ(newer->diagnostics.size(), 1U);
    CHECK(newer->diagnostics[0].code == ErrorCode::UnsupportedVersion);
    const auto refused = newer->value.serialize();
    CHECK(!refused && refused.error().code == ErrorCode::UnsupportedVersion);
    CHECK(newer->value.serialize(qicad::WriteOptions{.allowVersionDowngrade = true}));
}

TEST_CASE("symbol library: inheritance order and unique names") {
    REQUIRE_OK(
        qicad::SymbolLibrary::parse(library("(symbol \"P\") (symbol \"C\" (extends \"P\")) "
                                            "(symbol \"G\" (extends \"C\"))")));
    expectError(library("(symbol \"C\" (extends \"P\")) (symbol \"P\")"), ErrorCode::InvalidValue, "before it");
    expectError(library("(symbol \"C\" (extends \"Nowhere\"))"), ErrorCode::InvalidValue, "Nowhere");
    expectError(library("(symbol \"C\" (extends \"C\"))"), ErrorCode::InvalidValue, "before it");
    expectError(library("(symbol \"P\") (symbol \"P\")"), ErrorCode::DuplicateEntry, "\"P\"");

    // Leniently the relationship is kept, and strict writing still refuses it.
    const auto lenient =
        qicad::SymbolLibrary::parse(library("(symbol \"C\" (extends \"P\")) (symbol \"P\")"), qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(lenient);
    CHECK_EQ(lenient->diagnostics.size(), 1U);
    CHECK_EQ(*symbol(lenient->value, "C").extends(), std::string("P"));
    const auto written = lenient->value.serialize();
    CHECK(!written && written.error().code == ErrorCode::InvalidValue);
    CHECK(!lenient->value.validate().empty());
}

TEST_CASE("symbol library: lexical rules") {
    // Headless lists only as jumper groups.
    expectError(library("(symbol \"A\" (property \"x\" \"y\" (at 0 0 0) (\"z\")))"), ErrorCode::InvalidSyntax, "head");
    const auto unquoted = qicad::SymbolLibrary::parse(library("(symbol \"A\" (jumper_pin_groups (A1 A2) (\"3\" 4)))"));
    REQUIRE_OK(unquoted);
    CHECK((symbol(*unquoted, "A").jumperPinGroups().at(0) == qicad::StringList{"A1", "A2"}));
    CHECK((symbol(*unquoted, "A").jumperPinGroups().at(1) == qicad::StringList{"3", "4"}));
    expectError(library("(symbol \"A\" (jumper_pin_groups ()))"), ErrorCode::InvalidDimensions, "one or more");
    expectError(library("(symbol \"A\" (jumper_pin_groups \"1\"))"), ErrorCode::InvalidValue, "lists of pin numbers");

    // From 20240529 '|' may not appear in an unquoted atom.
    expectError(library("(symbol \"A\" (property \"x\" a|b (at 0 0 0)))", "20240529"), ErrorCode::InvalidSyntax, "a|b");
    const auto old = qicad::SymbolLibrary::parse(library("(symbol \"A\" (property \"x\" a|b (at 0 0 0)))", "20240528"));
    REQUIRE_OK(old);
    CHECK_EQ(all_of<qicad::schematic::Property>(symbol(*old, "A").items()).at(0).text.text, std::string("a|b"));
    const auto text = old->serialize();
    REQUIRE_OK(text);
    CHECK(text->find("\"a|b\"") != std::string::npos);
    // ...but the embedded-data delimiters may still touch the chunks.
    const auto joined = qicad::SymbolLibrary::parse(library("(symbol \"A\" (embedded_files (file (name \"f\") (type other) (data |QUJD|) (checksum \"1\"))))"));
    REQUIRE_OK(joined);
    const auto& f = qicad::get<qicad::EmbeddedFile>(symbol(*joined, "A").embeddedFiles().at(0));
    CHECK((*f.data == qicad::StringList{"QUJD"}));
}

TEST_CASE("symbol library: members are validated") {
    expectError(library("(symbol \"A\" (power somewhere))"), ErrorCode::InvalidValue, "somewhere");
    expectError(library("(symbol \"A\" (symbol \"A_1_1\" (pin passive squiggle)))"), ErrorCode::InvalidValue, "squiggle");
    expectError(library("(symbol \"A\" (property \"x\" \"y\"))"), ErrorCode::MissingRequiredField, "at");
    expectError(library("(symbol \"A\" (in_bom))"), ErrorCode::InvalidDimensions, "in_bom");
    expectError(library("(symbol \"A\" (pin_maps (pin_map \"m\" (entry \"1\"))))"), ErrorCode::InvalidDimensions, "entry");
    expectError(library("(symbol \"A\" (associated_footprints (footprint (map \"m\"))))"), ErrorCode::MissingRequiredField, "footprint library identifier");
    expectError(library("(symbol \"A\" (symbol \"A_1_1\" (bezier (pts (xy 0 0) (xy 1 1)) (stroke (width 0)))))"), ErrorCode::InvalidDimensions, "four points");
    expectError(library("(symbol \"A\" (symbol \"A_1_1\" (unit_name \"a\") (unit_name \"b\")))"), ErrorCode::DuplicateEntry, "unit_name");

    // Leniently an invalid item is kept verbatim where it was.
    const auto lenient = qicad::SymbolLibrary::parse(library("(symbol \"A\" (symbol \"A_1_1\" (pin passive squiggle) " + pin("1") + "))"),
                                                     qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(lenient);
    CHECK_EQ(lenient->diagnostics.size(), 1U);
    const auto& items = body(symbol(lenient->value, "A"), 0).items;
    REQUIRE(items.size() == 2U);
    CHECK(qicad::holdsAlternative<qicad::Unrecognized>(items[0]));
    CHECK(qicad::holdsAlternative<qicad::schematic::LibraryPin>(items[1]));
}

TEST_CASE("symbol library: unknown members and unfamiliar bodies are kept") {
    const auto parsed = qicad::SymbolLibrary::parse(library("(symbol \"A\" (mystery 1) (symbol \"odd body\" (glyph 2) " + pin("1", "(uuid \"u\")") +
                                                            ")"
                                                            " (associated_footprints (footprint \"F:X\" (note 1)) (other)) (pin_maps (extra_map) "
                                                            "(pin_map \"m\" (entry \"1\" \"2\") (comment \"c\"))))"));
    REQUIRE_OK(parsed);
    const auto& a = symbol(*parsed, "A");
    CHECK_EQ(rawLists(a.items(), "mystery").size(), 1U);
    const auto& b = body(a, 0);
    CHECK(!qicad::schematic::bodyUnitAndStyle(a, b));  // not split by guessing
    CHECK_EQ(rawLists(b.items, "glyph").size(), 1U);
    CHECK_EQ(all_of<qicad::schematic::LibraryPin>(b.items).at(0).extra.size(), 1U);  // a library pin has no UUID
    CHECK_EQ(a.associatedFootprints()->footprints.at(0).extra.size(), 1U);
    CHECK_EQ(a.associatedFootprints()->extra.size(), 1U);
    CHECK_EQ(a.pinMaps()->extra.size(), 1U);
    CHECK_EQ(a.pinMaps()->maps.at(0).extra.size(), 1U);
    const auto text = parsed->serialize();
    REQUIRE_OK(text);
    const auto again = qicad::SymbolLibrary::parse(*text);
    REQUIRE_OK(again);
    CHECK(*again == *parsed);
}

TEST_CASE("symbol library: items outside a body move into unit 1, style 1") {
    const std::string loose =
        " (rectangle (start 0 0) (end 1 1) (stroke (width 0) (type default))) (text \"t\" "
        "(at 0 0 0) (effects (font (size 1 1))))";
    const auto parsed = qicad::SymbolLibrary::parse(library("(symbol \"A\" (property \"Reference\" \"U\" (at 0 0 0)) " + pin("1") + loose + ")", "20200126"));
    REQUIRE_OK(parsed);
    const auto& a = symbol(*parsed, "A");
    REQUIRE(a.items().size() == 2U);
    CHECK(qicad::holdsAlternative<qicad::schematic::Property>(a.items()[0]));
    const auto& unit = body(a, 0);  // created for them
    CHECK_EQ(unit.name, std::string("A_1_1"));
    REQUIRE(unit.items.size() == 3U);
    CHECK(qicad::holdsAlternative<qicad::schematic::LibraryPin>(unit.items[0]));
    CHECK(qicad::holdsAlternative<qicad::schematic::ShapeItem>(unit.items[1]));
    CHECK(qicad::holdsAlternative<qicad::schematic::TextItem>(unit.items[2]));
    const auto text = parsed->serialize();
    REQUIRE_OK(text);
    CHECK(text->find("(rectangle") > positionOf(*text, "(symbol \"A_1_1\""));
    const auto again = qicad::SymbolLibrary::parse(*text);
    REQUIRE_OK(again);
    CHECK((symbol(*again, "A").items() == a.items()));

    // An existing A_1_1 body receives them after its own items.
    const auto existing =
        qicad::SymbolLibrary::parse(library("(symbol \"A\" (symbol \"A_0_1\") (symbol \"A_1_1\" " + pin("1") + ")" + loose + ")", "20200126"));
    REQUIRE_OK(existing);
    const auto& e = symbol(*existing, "A");
    CHECK_EQ(all_of<qicad::schematic::SymbolBody>(e.items()).size(), 2U);
    CHECK_EQ(body(e, 1).items.size(), 3U);
    CHECK(qicad::holdsAlternative<qicad::schematic::LibraryPin>(body(e, 1).items[0]));
}

TEST_CASE("symbol library: older files are converted on read") {
    // Bare hide before 20241004, explicit afterwards.
    const auto hidden = qicad::SymbolLibrary::parse(
        library("(symbol \"A\" (pin_names (offset 1) hide) (pin_numbers hide) (symbol \"A_1_1\" " + pin("1", "hide") + "))", "20241003"));
    REQUIRE_OK(hidden);
    const auto& ha = symbol(*hidden, "A");
    CHECK_EQ(*ha.pinNames()->hide, true);
    CHECK_EQ(*ha.pinNumbers()->hide, true);
    CHECK_EQ(*all_of<qicad::schematic::LibraryPin>(body(ha, 0).items).at(0).hide, true);
    const auto current = qicad::SymbolLibrary::parse(library("(symbol \"A\" (pin_numbers hide))", "20241004"));
    REQUIRE_OK(current);
    CHECK(!symbol(*current, "A").pinNumbers()->hide);  // not a current spelling: kept as unknown
    CHECK_EQ(symbol(*current, "A").pinNumbers()->extra.size(), 1U);

    // A literal ~ meant empty field and pin text before 20250318.
    const std::string tilde =
        "(symbol \"A\" (property \"Value\" \"~\" (at 0 0 0)) (symbol \"A_1_1\" "
        "(pin input line (at 0 0 0) (length 1) (name \"~\") (number \"~\"))))";
    const auto oldTilde = qicad::SymbolLibrary::parse(library(tilde, "20250317"));
    REQUIRE_OK(oldTilde);
    const auto tp = all_of<qicad::schematic::LibraryPin>(body(symbol(*oldTilde, "A"), 0).items).at(0);
    CHECK_EQ(tp.name->text.text, std::string());
    CHECK_EQ(tp.number->text.text, std::string());
    CHECK_EQ(all_of<qicad::schematic::Property>(symbol(*oldTilde, "A").items()).at(0).text.text, std::string());
    const auto newTilde = qicad::SymbolLibrary::parse(library(tilde, "20250318"));
    REQUIRE_OK(newTilde);
    CHECK_EQ(all_of<qicad::schematic::LibraryPin>(body(symbol(*newTilde, "A"), 0).items).at(0).name->text.text, std::string("~"));
    CHECK_EQ(all_of<qicad::schematic::Property>(symbol(*newTilde, "A").items()).at(0).text.text, std::string("~"));

    // Overbars: ~TEXT~ -> ~{TEXT} before 20210606, in library text, pin
    // names and numbers and the Value field only.
    const std::string bars =
        "(symbol \"A\" (property \"Value\" \"~V~\" (at 0 0 0)) (property \"Other\" \"~O~\" (at 0 0 0)) "
        "(symbol \"A_1_1\" (text \"~T~\" (at 0 0 0) (effects (font (size 1 1)))) "
        "(text_box \"~B~\" (at 0 0 0) (size 1 1) (effects (font (size 1 1)))) "
        "(pin input line (at 0 0 0) (length 1) (name \"~RESET~\") (number \"~1\") (alternate \"~X~\" input line))))";
    const auto oldBars = qicad::SymbolLibrary::parse(library(bars, "20210605"));
    REQUIRE_OK(oldBars);
    const auto& ob = body(symbol(*oldBars, "A"), 0);
    const auto barPin = all_of<qicad::schematic::LibraryPin>(ob.items).at(0);
    CHECK_EQ(barPin.name->text.text, std::string("~{RESET}"));
    CHECK_EQ(barPin.number->text.text, std::string("~{1}"));
    CHECK_EQ(barPin.alternates.at(0).name, std::string("~X~"));
    CHECK_EQ(all_of<qicad::schematic::TextItem>(ob.items).at(0).text.text, std::string("~{T}"));
    CHECK_EQ(all_of<qicad::schematic::TextBoxItem>(ob.items).at(0).text.text, std::string("~B~"));
    const auto barFields = all_of<qicad::schematic::Property>(symbol(*oldBars, "A").items());
    CHECK_EQ(barFields.at(0).text.text, std::string("~{V}"));
    CHECK_EQ(barFields.at(1).text.text, std::string("~O~"));
    const auto newBars = qicad::SymbolLibrary::parse(library(bars, "20210606"));
    REQUIRE_OK(newBars);
    CHECK_EQ(all_of<qicad::schematic::LibraryPin>(body(symbol(*newBars, "A"), 0).items).at(0).name->text.text, std::string("~RESET~"));
    CHECK_EQ(all_of<qicad::schematic::Property>(symbol(*newBars, "A").items()).at(0).text.text, std::string("~V~"));

    // The state machine: ~~ is a literal tilde, a space, } or ) closes an
    // open overbar, an unclosed one closes at the end, and a string that is
    // exactly ~ or already contains ~{ is left alone.
    const auto converted = [](const std::string& name) {
        const auto parsed = qicad::SymbolLibrary::parse(
            library("(symbol \"A\" (symbol \"A_1_1\" (pin input line (at 0 0 0) (length 1) (name \"" + name + "\") (number \"1\"))))", "20210605"));
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "parse failed: " + parsed.error().message);
            throw test::Abort{};
        }
        return all_of<qicad::schematic::LibraryPin>(body(symbol(*parsed, "A"), 0).items).at(0).name->text.text;
    };
    CHECK_EQ(converted("a~~b"), std::string("a~b"));
    CHECK_EQ(converted("~CS EN"), std::string("~{CS} EN"));
    CHECK_EQ(converted("(~WR)"), std::string("(~{WR})"));
    CHECK_EQ(converted("~OE"), std::string("~{OE}"));
    CHECK_EQ(converted("~{X}~Y~"), std::string("~{X}~Y~"));

    // unconnected is the historical spelling of no_connect.
    const auto nc =
        qicad::SymbolLibrary::parse(library("(symbol \"A\" (symbol \"A_1_1\" (pin unconnected line (at 0 0 0) (length 1) (name \"\") (number \"1\") "
                                            "(alternate \"x\" unconnected line))))",
                                            "20200126"));
    REQUIRE_OK(nc);
    const auto ncp = all_of<qicad::schematic::LibraryPin>(body(symbol(*nc, "A"), 0).items).at(0);
    CHECK(ncp.type == qicad::schematic::PinElectricalType::NoConnect);
    CHECK(ncp.alternates.at(0).type == qicad::schematic::PinElectricalType::NoConnect);

    // Text boxes used start/end before 20220328.
    const auto box = qicad::SymbolLibrary::parse(
        library("(symbol \"A\" (symbol \"A_1_1\" (text_box \"b\" (start 1 2) (end 4 6) (effects (font (size 1 1))))))", "20220126"));
    REQUIRE_OK(box);
    const auto tb = all_of<qicad::schematic::TextBoxItem>(body(symbol(*box, "A"), 0).items).at(0);
    CHECK((tb.position() == qicad::geo::RigidTransform{{1, 2}, qicad::Angled::degrees(0.0)}));
    CHECK((tb.size == qicad::Vector2d{3, 4}));

    // Field ids are ignored at every version and never written.
    const std::string ids = "(symbol \"A\" (property \"Reference\" \"U\" (id 0) (at 0 0 0)))";
    for (const std::string version : {"20220913", "20220914", "20261130"}) {
        const auto withId = qicad::SymbolLibrary::parse(library(ids, version));
        REQUIRE_OK(withId);
        CHECK(all_of<qicad::schematic::Property>(symbol(*withId, "A").items()).at(0).extra.empty());
        const auto idText = withId->serialize();
        REQUIRE_OK(idText);
        CHECK(idText->find("(id") == std::string::npos);
    }

    // {slash} is an older spelling of / in symbol names.
    const auto slash =
        qicad::SymbolLibrary::parse(library("(symbol \"A{slash}B\" (symbol \"A{slash}B_1_1\")) (symbol \"C\" (extends \"A{slash}B\"))", "20200126"));
    REQUIRE_OK(slash);
    const auto& ab = symbol(*slash, "A/B");
    CHECK_EQ(body(ab, 0).name, std::string("A/B_1_1"));
    CHECK((qicad::schematic::bodyUnitAndStyle(ab, body(ab, 0)) == std::pair<std::int64_t, std::int64_t>{1, 1}));
    CHECK_EQ(*symbol(*slash, "C").extends(), std::string("A/B"));

    // host is the historical generator record: kept, not written.
    const auto host = qicad::SymbolLibrary::parse("(kicad_symbol_lib (version 20200126) (host eeschema \"5.99\") (symbol \"A\"))");
    REQUIRE_OK(host);
    REQUIRE(host->_legacy().host());
    CHECK_EQ(host->_legacy().host()->name, std::string("eeschema"));
    CHECK_EQ(*host->_legacy().host()->version, std::string("5.99"));
    CHECK(!host->generator());
    const auto hostText = host->serialize();
    REQUIRE_OK(hostText);
    CHECK(hostText->find("host") == std::string::npos);
    CHECK(hostText->find("(generator \"qicad\")") != std::string::npos);
}

TEST_CASE("symbol library: bold stroke-font thickness becomes the base width") {
    const std::string fonts =
        "(symbol \"A\" "
        "(property \"a\" \"1\" (at 0 0 0) (effects (font (size 1 1) (thickness 0.32) (bold yes)))) "
        "(property \"b\" \"2\" (at 0 0 0) (effects (font (size 1 1) (thickness 0.1234567) bold))) "
        "(property \"c\" \"3\" (at 0 0 0) (effects (font (face \"KiCad Font\") (size 1 1) (thickness 0.3) (bold yes)))) "
        "(property \"d\" \"4\" (at 0 0 0) (effects (font (face \"Arial\") (size 1 1) (thickness 0.3) (bold yes)))) "
        "(property \"e\" \"5\" (at 0 0 0) (effects (font (size 1 1) (thickness 0.3) (bold no)))) "
        "(symbol \"A_1_1\" (pin input line (at 0 0 0) (length 1) (name \"n\" (effects (font (size 1 1) "
        "(thickness 0.48) (bold yes)))) (number \"1\"))))";
    const auto old = qicad::SymbolLibrary::parse(library(fonts, "20260825"));
    REQUIRE_OK(old);
    const auto& a = symbol(*old, "A");
    const auto props = all_of<qicad::schematic::Property>(a.items());
    CHECK_EQ(*props[0].text.font.thickness, 0.2);
    CHECK_EQ(*props[1].text.font.thickness, 0.0772);  // 1235 units * 5 / 8 = 771.875, to the nearest unit
    CHECK_EQ(*props[2].text.font.thickness, 0.1875);
    CHECK_EQ(*props[3].text.font.thickness, 0.3);  // an outline font
    CHECK_EQ(*props[4].text.font.thickness, 0.3);  // not bold
    CHECK_EQ(*all_of<qicad::schematic::LibraryPin>(body(a, 0).items).at(0).name->text.font.thickness, 0.3);
    const auto now = qicad::SymbolLibrary::parse(library(fonts, "20260826"));
    REQUIRE_OK(now);
    CHECK_EQ(*all_of<qicad::schematic::Property>(symbol(*now, "A").items()).at(0).text.font.thickness, 0.32);

    // An exact half unit rounds away from zero; the base is at least two units.
    const auto thin = [](const std::string& thickness) {
        const auto parsed = qicad::SymbolLibrary::parse(
            library("(symbol \"A\" (property \"a\" \"1\" (at 0 0 0) (effects (font (size 1 1) (thickness " + thickness + ") (bold)))))", "20260825"));
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "parse failed: " + parsed.error().message);
            throw test::Abort{};
        }
        return *all_of<qicad::schematic::Property>(symbol(*parsed, "A").items()).at(0).text.font.thickness;
    };
    CHECK_EQ(thin("0.0004"), 0.0003);  // 2.5 units
    CHECK_EQ(thin("0.0012"), 0.0008);  // 7.5 units
    CHECK_EQ(thin("0.0001"), 0.0002);  // clamped
}

namespace {

    /// The first graphic of the first body of symbol "A" in a library of `version`.
    qicad::schematic::ShapeItem legacyArcUpgrade(const std::string& arc, const std::string& version = "20211013") {
        const auto parsed = qicad::SymbolLibrary::parse(library("(symbol \"A\" (symbol \"A_1_1\" " + arc + "))", version));
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "parse failed: " + parsed.error().message);
            throw test::Abort{};
        }
        const auto graphics = all_of<qicad::schematic::ShapeItem>(body(symbol(*parsed, "A"), 0).items);
        if (graphics.empty()) {
            test::fail(__FILE__, __LINE__, "no typed arc");
            throw test::Abort{};
        }
        return graphics[0];
    }

    std::string legacyArc(const std::string& start, const std::string& end, const std::string& centre) {
        return "(arc (start " + start + ") (end " + end + ") (radius (at " + centre + ") (length 1) (angles 0 90)) (stroke (width 0) (type default)))";
    }

}  // namespace

TEST_CASE("symbol library: legacy arcs are converted to start/mid/end") {
    // The sweep from E to S is 270 degrees, so S to E is used: the quarter arc.
    const auto quarter = legacyArcUpgrade(legacyArc("1 0", "0 1", "0 0"));
    const auto quarterArc = arcOf(quarter);
    CHECK(near(quarterArc.startPoint(), qicad::Point2d{1, 0}));
    CHECK(near(quarterArc.midPoint(), qicad::Point2d{0.707107, 0.707107}));  // rounded to 1e-6 mm
    CHECK(near(quarterArc.endPoint(), qicad::Point2d{0, 1}));
    // The sweep from E to S is 90 degrees: the same quarter arc.
    CHECK(near(arcOf(legacyArcUpgrade(legacyArc("0 1", "1 0", "0 0"))).midPoint(), qicad::Point2d{0.707107, 0.707107}));
    // Exactly 180 degrees: E to S in the positive direction.
    CHECK(near(arcOf(legacyArcUpgrade(legacyArc("-1 0", "1 0", "0 0"))).midPoint(), qicad::Point2d{0, 1}));
    CHECK(near(arcOf(legacyArcUpgrade(legacyArc("1 0", "-1 0", "0 0"))).midPoint(), qicad::Point2d{0, -1}));
    // Off the origin; length and angles play no part.
    CHECK(near(arcOf(legacyArcUpgrade("(arc (start 12 10) (end 10 12) (radius (at 10 10) (length 99) (angles 180 0)) "
                                      "(stroke (width 0) (type default)))"))
                   .midPoint(),
               qicad::Point2d{11.414214, 11.414214}));
    // From 20211014 the modern form is required.
    expectError(library("(symbol \"A\" (symbol \"A_1_1\" " + legacyArc("1 0", "0 1", "0 0") + "))", "20211014"), ErrorCode::InvalidValue, "radius");

    // The radius is |CE|; the radii are not compared.
    const auto uneven = arcOf(legacyArcUpgrade(legacyArc("1 0", "0 2", "0 0")));
    CHECK(std::abs((qicad::Point2d{1.414214, 1.414214} - uneven.center).magnitude() - uneven.radius) < 1e-9);
    // Coordinates are rounded to 1e-6 mm first.
    const auto rounded = legacyArcUpgrade(legacyArc("1.0000004 0", "0 1.0000004", "0.0000001 0"));
    CHECK(near(arcOf(rounded).startPoint(), qicad::Point2d{1, 0}));
    CHECK(near(arcOf(rounded).endPoint(), qicad::Point2d{0, 1}));
    CHECK(near(arcOf(rounded).midPoint(), qicad::Point2d{0.707107, 0.707107}));

    // A degenerate construction is dropped: no sweep, S or E at the centre, or
    // a missing endpoint.
    for (const auto& bad :
         {legacyArc("1 0", "1 0", "0 0"), legacyArc("2 0", "1 0", "0 0"), legacyArc("0 0", "1 0", "0 0"), legacyArc("1 0", "0 0", "0 0"),
          std::string("(arc (end 0 1) (radius (at 0 0) (length 1)))")}) {
        const auto parsed = qicad::SymbolLibrary::parse(library("(symbol \"A\" (symbol \"A_1_1\" " + bad + "))", "20200126"));
        REQUIRE_OK(parsed);
        CHECK(body(symbol(*parsed, "A"), 0).items.empty());
        const auto written = parsed->serialize();
        REQUIRE_OK(written);
        CHECK(written->find("arc") == std::string::npos);
    }
}

TEST_CASE("symbol library: library text angles are written in tenths of a degree") {
    auto parsed = qicad::SymbolLibrary::parse(library("(symbol \"A\" (symbol \"A_1_1\" (text \"t\" (at 1 2 900) (effects (font (size 1 1))))))"));
    REQUIRE_OK(parsed);
    auto content = parsed->content();
    auto& a = qicad::get<qicad::Symbol>(content.symbols.at(0));
    qicad::schematic::SymbolBody* b = nullptr;
    for (auto& item : a.items()) {
        if (auto* candidate = qicad::getIf<qicad::schematic::SymbolBody>(&item)) {
            b = candidate;
        }
    }
    REQUIRE(b != nullptr);
    auto& text = qicad::get<qicad::schematic::TextItem>(b->items.at(0));
    CHECK_EQ(text.position().angle, qicad::Angled::tenthsOfDegree(900.0));

    // An angle held in another unit is converted to tenths when written.
    text.setPosition(qicad::geo::RigidTransform{text.position().position, qicad::Angled::degrees(45.0)});
    const auto written = qicad::SymbolLibrary(content).serialize();
    REQUIRE_OK(written);
    CHECK(written->find("(at 1 2 450)") != std::string::npos);
}

TEST_CASE("symbol library: hidden text stays a text primitive in its body") {
    const std::string texts =
        "(symbol \"A\" (property \"Reference\" \"U\" (at 0 0 0)) (symbol \"A_2_1\" "
        "(text private \"secret\" (at 1 2 900) (effects (font (size 1 1)) (hide yes) (href \"https://x\")) "
        "(custom_property \"k\" \"v\")) "
        "(text \"bare\" (at 0 0 0) (effects (font (size 1 1)) hide)) "
        "(text \"shown\" (at 0 0 0) (effects (font (size 1 1)) (hide no)))))";
    for (const std::string version : {"20200126", "20261130"}) {  // at every version
        const auto parsed = qicad::SymbolLibrary::parse(library(texts, version));
        REQUIRE_OK(parsed);
        const auto& a = symbol(*parsed, "A");
        CHECK_EQ(all_of<qicad::schematic::Property>(a.items()).size(), 1U);  // no field is made
        const auto textsRead = all_of<qicad::schematic::TextItem>(body(a, 0).items);
        REQUIRE(textsRead.size() == 3U);
        const auto& t = textsRead[0];
        CHECK(t.isPrivate);
        CHECK_EQ(t.text.text, std::string("secret"));
        CHECK((t.position() == qicad::geo::RigidTransform{{1, 2}, qicad::Angled::tenthsOfDegree(900.0)}));  // tenths of a degree, as stored
        CHECK_EQ(*t.text.hidden, true);
        CHECK_EQ(*t.text.hyperlink, std::string("https://x"));
        CHECK_EQ(t.customProperties.at(0).value, std::string("v"));
        CHECK_EQ(*textsRead[1].text.hidden, true);  // a bare hide means hidden
        CHECK_EQ(*textsRead[2].text.hidden, false);

        // Written in place, with an explicit (hide yes), and read back unchanged.
        const auto text = parsed->serialize();
        REQUIRE_OK(text);
        CHECK(text->find("(text private \"secret\"") > positionOf(*text, "(symbol \"A_2_1\""));
        CHECK(text->find("(property \"\"") == std::string::npos);
        CHECK(text->find(" hide)") == std::string::npos);
        const auto again = qicad::SymbolLibrary::parse(*text);
        REQUIRE_OK(again);
        CHECK((symbol(*again, "A").items() == a.items()));
    }

    // Text with members graphic text cannot carry is kept whole, verbatim.
    for (const std::string extension :
         {"(uuid \"a0000000-0000-4000-8000-0000000000aa\")", "(locked yes)", "(exclude_from_sim no)", "(fields_autoplaced yes)",
          "(property \"p\" \"v\" (at 0 0 0))"}) {
        const auto odd =
            qicad::SymbolLibrary::parse(library("(symbol \"A\" (symbol \"A_1_1\" (text \"t\" (at 0 0 0) "
                                                "(effects (font (size 1 1)) (hide yes)) " +
                                                extension + ")))"));
        REQUIRE_OK(odd);
        const auto& items = body(symbol(*odd, "A"), 0).items;
        CHECK(all_of<qicad::schematic::TextItem>(items).empty());
        CHECK_EQ(rawLists(items, "text").size(), 1U);
        const auto oddText = odd->serialize();
        REQUIRE_OK(oddText);
        CHECK(test::flat(*oddText).find(extension) != std::string::npos);
    }

    // A library symbol cached in a schematic keeps it as text too.
    const auto sch = qicad::Schematic::parse(
        "(kicad_sch (version 20261130) (uuid \"a0000000-0000-4000-8000-0000000000aa\")\n"
        "(lib_symbols (symbol \"L:S\" (symbol \"S_1_1\" (text \"t\" (at 0 0 1800) "
        "(effects (font (size 1 1)) hide))))))");
    REQUIRE_OK(sch);
    const auto& cached = body(qicad::get<qicad::Symbol>(sch->librarySymbols().at(0)), 0);
    REQUIRE(qicad::holdsAlternative<qicad::schematic::TextItem>(cached.items.at(0)));
    CHECK_EQ(qicad::get<qicad::schematic::TextItem>(cached.items[0]).position().angle, qicad::Angled::tenthsOfDegree(1800.0));
    CHECK_EQ(*qicad::get<qicad::schematic::TextItem>(cached.items[0]).text.hidden, true);
    const auto schematicText = sch->serialize();
    REQUIRE_OK(schematicText);
    REQUIRE_OK(qicad::Schematic::parse(*schematicText));
}

TEST_CASE("symbol library: a field is not valid inside a body") {
    expectError(library("(symbol \"A\" (symbol \"A_1_1\" (property \"p\" \"v\" (at 0 0 0))))"), ErrorCode::InvalidValue, "not valid inside a body");
}

TEST_CASE("symbol library: the De Morgan style is inferred from an alternate body") {
    const std::string two = "(symbol \"A\" (symbol \"A_1_1\") (symbol \"A_1_2\"))";
    const auto old = qicad::SymbolLibrary::parse(library(two, "20250826"));
    REQUIRE_OK(old);
    REQUIRE(symbol(*old, "A").bodyStyles());
    CHECK(symbol(*old, "A").bodyStyles()->demorgan);
    CHECK(symbol(*old, "A").bodyStyles()->names.empty());
    const auto text = old->serialize();
    REQUIRE_OK(text);
    CHECK(text->find("(body_styles demorgan)") != std::string::npos);

    const auto normalOnly = qicad::SymbolLibrary::parse(library("(symbol \"A\" (symbol \"A_1_1\"))", "20250826"));
    REQUIRE_OK(normalOnly);
    CHECK(!symbol(*normalOnly, "A").bodyStyles());  // not manufactured
    const auto current = qicad::SymbolLibrary::parse(library(two, "20250827"));
    REQUIRE_OK(current);
    CHECK(!symbol(*current, "A").bodyStyles());
    const auto declared = qicad::SymbolLibrary::parse(library("(symbol \"A\" (body_styles \"Alt\") (symbol \"A_1_1\") (symbol \"A_1_2\"))", "20250826"));
    REQUIRE_OK(declared);
    CHECK(!symbol(*declared, "A").bodyStyles()->demorgan);
}

TEST_CASE("symbol library: older pin numbers are respelled in stacked-pin notation") {
    const auto withNumber = [](const std::string& number, const std::string& version) {
        const auto parsed = qicad::SymbolLibrary::parse(
            library("(symbol \"A\" (symbol \"A_1_1\" (pin input line (at 0 0 0) (length 1) (name \"\") (number \"" + number + "\"))))", version));
        if (!parsed) {
            test::fail(__FILE__, __LINE__, "parse failed: " + parsed.error().message);
            throw test::Abort{};
        }
        return all_of<qicad::schematic::LibraryPin>(body(symbol(*parsed, "A"), 0).items).at(0).number->text.text;
    };
    // Before 20250901 a [...] number is one literal number.
    CHECK_EQ(withNumber("[1,2]", "20250831"), std::string("[\\[1\\,2\\]]"));
    CHECK_EQ(withNumber("[A-B\\\\C]", "20250831"), std::string("[\\[A\\-B\\\\C\\]]"));
    CHECK_EQ(withNumber("1,2", "20250831"), std::string("1,2"));  // not stacked notation
    // Before 20260622 a backslash in a stacked number was literal.
    CHECK_EQ(withNumber("[1-4,A1]", "20250901"), std::string("[1-4,A1]"));
    CHECK_EQ(withNumber("[A\\\\B,C]", "20250901"), std::string("[A\\\\B,C]"));  // [A\B,C] -> [A\\B,C]
    CHECK_EQ(withNumber("[A\\\\B,C]", "20260621"), std::string("[A\\\\B,C]"));
    CHECK_EQ(withNumber("A\\\\B", "20250901"), std::string("A\\B"));  // not stacked notation
    CHECK_EQ(withNumber("[A\\\\-B]", "20260622"), std::string("[A\\-B]"));
}

TEST_CASE("symbol library: embedded-file checksums are kept verbatim across upgrades") {
    const auto early =
        qicad::SymbolLibrary::parse(library("(symbol \"A\" (embedded_files (file (name \"f\") (type font) (data | QUJD |) (checksum \"1\"))))", "20240818"));
    REQUIRE_OK(early);
    const auto text = early->serialize();
    REQUIRE_OK(text);
    CHECK(text->find("(checksum \"1\")") != std::string::npos);
}

TEST_CASE("symbol library: names are local and canonical") {
    const auto qualified =
        qicad::SymbolLibrary::parse(library("(symbol \"Lib:Part\" (symbol \"Lib:Part_1_1\") (symbol \"Lib:Part_odd\")) (symbol \"D\" (extends \"Part\"))"));
    REQUIRE_OK(qualified);
    const auto& part = symbol(*qualified, "Part");
    CHECK_EQ(body(part, 0).name, std::string("Part_1_1"));
    CHECK_EQ(body(part, 1).name, std::string("Lib:Part_odd"));  // not a body name of the convention: kept
    const auto text = qualified->serialize();
    REQUIRE_OK(text);
    CHECK(text->find("(symbol \"Part\"") != std::string::npos);
    CHECK(text->find("\"Lib:Part\"") == std::string::npos);

    expectError(library("(symbol \"\")"), ErrorCode::InvalidValue, "not a valid symbol name");
    expectError(library("(symbol \"a<b\")"), ErrorCode::InvalidValue, "a<b");
    expectError(library("(symbol \"Lib:a:b\")"), ErrorCode::InvalidValue, "a:b");
    expectError(library("(symbol \"P\") (symbol \"C\" (extends \"Lib:P\"))"), ErrorCode::InvalidValue, "parent name");
    REQUIRE_OK(qicad::SymbolLibrary::parse(library("(symbol \"a/b é\")")));  // slash and UTF-8 are fine
    CHECK(qicad::isCanonicalSymbolName("a/b"));
    CHECK(!qicad::isCanonicalSymbolName("a\tb"));

    // Only canonical names are written.
    auto l = qicad::SymbolLibrary();
    qicad::Symbol bad;
    bad.libraryId() = "Lib:Part";
    REQUIRE_OK(l.transaction("Edit", [&](auto& m) { m.addSymbol(bad); }));
    const auto refused = l.serialize();
    CHECK(!refused && refused.error().code == ErrorCode::InvalidValue);
}

TEST_CASE("symbol library: a derived symbol types only its canonical members") {
    const auto parsed = qicad::SymbolLibrary::parse(library("(symbol \"P\" (symbol \"P_1_1\" " + pin("1") +
                                                            ")) "
                                                            "(symbol \"C\" (extends \"P\") (power) (pin_names (offset 1)) (in_bom no) "
                                                            "(property \"Value\" \"C\" (at 0 0 0)) (symbol \"C_1_1\" (rectangle (start 0 0) (end 1 1))) "
                                                            "(associated_footprints (footprint \"F:X\")) (pin_maps (pin_map \"m\" (entry \"1\" \"A\"))) "
                                                            "(embedded_fonts no))"));
    REQUIRE_OK(parsed);
    const auto& c = symbol(*parsed, "C");
    CHECK(!c.power());
    CHECK(!c.pinNames());
    CHECK_EQ(*c.inBom(), false);  // a recognized override
    CHECK(all_of<qicad::schematic::SymbolBody>(c.items()).empty());
    CHECK_EQ(rawLists(c.items(), "power").size(), 1U);
    CHECK_EQ(rawLists(c.items(), "symbol").size(), 1U);  // kept verbatim, never applied
    CHECK_EQ(all_of<qicad::schematic::Property>(c.items()).size(), 1U);
    CHECK(c.associatedFootprints() && c.pinMaps() && c.embeddedFonts());
    const auto text = parsed->serialize();
    REQUIRE_OK(text);
    const auto again = qicad::SymbolLibrary::parse(*text);
    REQUIRE_OK(again);
    CHECK(*again == *parsed);

    CHECK(text->find("(in_bom no)") != std::string::npos);

    // Typed non-canonical members on a derived symbol are refused strictly.
    auto typed = parsed->content();
    for (auto& entry : typed.symbols) {
        if (auto* s = qicad::getIf<qicad::Symbol>(&entry); s && s->libraryId() == "C") {
            s->power() = qicad::schematic::PowerKind::Global;
        }
    }
    const auto refused = qicad::SymbolLibrary(typed).serialize();
    CHECK(!refused && refused.error().code == ErrorCode::InvalidValue);
    CHECK(qicad::SymbolLibrary(typed).serialize(qicad::WriteOptions{.validation = qicad::Validation::Lenient}));
}

TEST_CASE("symbol library: pin maps and associations") {
    // A later pin_map of the same name replaces the earlier one.
    const auto maps =
        qicad::SymbolLibrary::parse(library("(symbol \"A\" (associated_footprints (footprint \"F:X\" (map \"none\"))) (pin_maps "
                                            "(pin_map \"m\" (entry \"1\" \"A\")) (pin_map \"n\" (entry \"1\" \"C\")) "
                                            "(pin_map \"m\" (entry \"1\" \"B\"))))"));
    REQUIRE_OK(maps);
    const auto& a = symbol(*maps, "A");
    REQUIRE(a.pinMaps() && a.pinMaps()->maps.size() == 2U);
    CHECK_EQ(a.pinMaps()->maps[0].name, std::string("m"));  // in the first one's place
    CHECK_EQ(a.pinMaps()->maps[1].name, std::string("n"));
    CHECK((a.pinMaps()->maps[0].entries.at(0) == qicad::schematic::SymbolPinMapEntry{"1", "B"}));
    // An association naming no map is kept.
    CHECK_EQ(*a.associatedFootprints()->footprints.at(0).map, std::string("none"));
    const auto text = maps->serialize();
    REQUIRE_OK(text);
    CHECK(text->find("(entry \"1\" \"A\")") == std::string::npos);
    CHECK(text->find("(map \"none\")") != std::string::npos);
}

TEST_CASE("symbol library: tolerant reading and compatibility forms") {
    // Stacked pin numbers are opaque when read.
    for (const std::string number : {"[1,,2]", "[A1-B4]", "[]", "[1-"}) {
        const auto parsed = qicad::SymbolLibrary::parse(library("(symbol \"A\" (symbol \"A_1_1\" " + pin(number) + "))"));
        REQUIRE_OK(parsed);
        CHECK_EQ(all_of<qicad::schematic::LibraryPin>(body(symbol(*parsed, "A"), 0).items).at(0).number->text.text, number);
    }

    // private marks shapes, text and text boxes at every version, never pins.
    const auto oldPrivate = qicad::SymbolLibrary::parse(
        library("(symbol \"A\" (symbol \"A_1_1\" (circle private (center 0 0) (radius 1) (stroke (width 0) (type default)))))", "20200126"));
    REQUIRE_OK(oldPrivate);
    CHECK(all_of<qicad::schematic::ShapeItem>(body(symbol(*oldPrivate, "A"), 0).items).at(0).isPrivate);
    expectError(library("(symbol \"A\" (symbol \"A_1_1\" (pin private input line (at 0 0 0) (length 1) (name \"\") "
                        "(number \"1\"))))"),
                ErrorCode::InvalidValue, "private");

    // Historical presence booleans mean yes, and are written explicitly.
    const auto presence =
        qicad::SymbolLibrary::parse(library("(symbol \"A\" (property \"p\" \"v\" (at 0 0 0) (show_name) (do_not_autoplace) "
                                            "(effects (font (size 1 1) (bold) (italic)))))"));
    REQUIRE_OK(presence);
    const auto field = all_of<qicad::schematic::Property>(symbol(*presence, "A").items()).at(0);
    CHECK_EQ(*field.showName, true);
    CHECK_EQ(*field.doNotAutoplace, true);
    CHECK_EQ(*field.text.font.bold, true);
    CHECK_EQ(*field.text.font.italic, true);
    const auto presenceText = presence->serialize();
    REQUIRE_OK(presenceText);
    CHECK(presenceText->find("(show_name yes)") != std::string::npos);
    CHECK(presenceText->find("(italic yes)") != std::string::npos);

    // A pin missing members is read, but not written strictly.
    const auto loose = qicad::SymbolLibrary::parse(library("(symbol \"A\" (symbol \"A_1_1\" (pin input line (number \"1\"))))"));
    REQUIRE_OK(loose);
    CHECK_EQ(all_of<qicad::schematic::LibraryPin>(body(symbol(*loose, "A"), 0).items).size(), 1U);
    const auto strict = loose->serialize();
    CHECK(!strict && strict.error().code == ErrorCode::MissingRequiredField);

    // A shape without a stroke has the stored default: width 0, type default.
    const auto bare = qicad::SymbolLibrary::parse(library("(symbol \"A\" (symbol \"A_1_1\" (rectangle (start 0 0) (end 1 1))))", "20200126"));
    REQUIRE_OK(bare);
    const auto shape = all_of<qicad::schematic::ShapeItem>(body(symbol(*bare, "A"), 0).items).at(0);
    REQUIRE(shape.stroke);
    CHECK_EQ(*shape.stroke->width, 0.0);
    CHECK(*shape.stroke->type == qicad::StrokeType::Default);
    const auto bareText = bare->serialize();
    REQUIRE_OK(bareText);
    CHECK(test::flat(*bareText).find("(stroke (width 0) (type default))") != std::string::npos);
    // A typed shape built without one is written with it too.
    auto built = bare->content();
    auto& builtSymbol = qicad::get<qicad::Symbol>(built.symbols.at(0));
    qicad::get<qicad::schematic::ShapeItem>(qicad::get<qicad::schematic::SymbolBody>(builtSymbol.items().at(0)).items.at(0)).stroke.reset();
    const auto builtText = qicad::SymbolLibrary(built).serialize();
    REQUIRE_OK(builtText);
    CHECK(test::flat(*builtText).find("(stroke (width 0) (type default))") != std::string::npos);
}

TEST_CASE("symbol library: legacy arcs in a schematic's cache are selected by their form") {
    const auto sch = qicad::Schematic::parse(
        "(kicad_sch (version 20261130) (uuid \"a0000000-0000-4000-8000-0000000000aa\")\n"
        "(lib_symbols (symbol \"L:S\" (symbol \"S_1_1\" "
        "(arc (start 1 0) (end 0 1) (radius (at 0 0) (length 1) (angles 0 90)) (stroke (width 0) (type default))) "
        "(arc (start 1 0) (end 1 0) (radius (at 0 0) (length 1) (angles 0 0)) (stroke (width 0) (type default)))))))");
    REQUIRE_OK(sch);
    const auto& cached = body(qicad::get<qicad::Symbol>(sch->librarySymbols().at(0)), 0);
    REQUIRE(cached.items.size() == 1U);  // the degenerate one is dropped
    const auto arcs = all_of<qicad::schematic::ShapeItem>(cached.items);
    REQUIRE(arcs.size() == 1U);
    CHECK(near(arcOf(arcs[0]).midPoint(), qicad::Point2d{0.707107, 0.707107}));
}

TEST_CASE("symbol library: writer policy") {
    // A pin without the members a current writer emits.
    const auto bare = qicad::SymbolLibrary::parse(library("(symbol \"A\" (symbol \"A_1_1\" (pin input line (at 0 0 0))))"));
    REQUIRE_OK(bare);
    const auto strict = bare->serialize();
    CHECK(!strict && strict.error().code == ErrorCode::MissingRequiredField);
    CHECK(bare->serialize(qicad::WriteOptions{.validation = qicad::Validation::Lenient}));
    CHECK(!bare->validate().empty());

    // Pin angles are cardinal.
    const auto angled =
        qicad::SymbolLibrary::parse(library("(symbol \"A\" (symbol \"A_1_1\" (pin input line (at 0 0 45) (length 1) (name \"\") (number \"1\"))))"));
    REQUIRE_OK(angled);
    const auto refused = angled->serialize();
    CHECK(!refused && refused.error().code == ErrorCode::InvalidValue);

    // Names and strings are quoted; keywords are not.
    const auto atoms =
        qicad::SymbolLibrary::parse(library("(symbol A (property Value R (at 0 0 0)) (symbol A_1_1 (pin input line (at 0 0 0) (length 1) "
                                            "(name IN) (number 1))))"));
    REQUIRE_OK(atoms);
    const auto text = atoms->serialize();
    REQUIRE_OK(text);
    CHECK(text->find("(symbol \"A\"") != std::string::npos);
    CHECK(text->find("(property \"Value\" \"R\"") != std::string::npos);
    CHECK(text->find("(pin input line") != std::string::npos);
    CHECK(text->find("(number \"1\"") != std::string::npos);
}

TEST_CASE("symbol library: files") {
    const auto directory = std::filesystem::temp_directory_path() / "qicad_symbol_library_test";
    std::filesystem::create_directories(directory);
    const auto path = directory / "lib.kicad_sym";
    const auto parsed = qicad::SymbolLibrary::parse(fixture("full.kicad_sym"));
    REQUIRE_OK(parsed);
    REQUIRE_OK(parsed->write(path));
    const auto read = qicad::SymbolLibrary::read(path);
    REQUIRE_OK(read);
    CHECK(*read == *parsed);

    const auto wrong = parsed->write(directory / "lib.kicad_sch");
    CHECK(!wrong && wrong.error().code == ErrorCode::InvalidFileName);
    const auto missing = qicad::SymbolLibrary::read(directory / "missing.kicad_sym");
    CHECK(!missing && missing.error().code == ErrorCode::IoError);

    // A newer file on disk is not overwritten without an explicit downgrade.
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << "(kicad_symbol_lib (version 20990101))\n";
    }
    const auto newer = parsed->write(path);
    CHECK(!newer && newer.error().code == ErrorCode::UnsupportedVersion);
    REQUIRE_OK(parsed->write(path, qicad::WriteOptions{.allowVersionDowngrade = true}));
    std::filesystem::remove_all(directory);
}

TEST_CASE("symbol library: items outside a body in a schematic's cache move into unit 1, style 1") {
    const auto s = qicad::Schematic::parse(
        "(kicad_sch (version 20261130) (uuid \"a0000000-0000-4000-8000-0000000000aa\")\n"
        "(lib_symbols (symbol \"L:S\" (property \"Reference\" \"U\" (at 0 0 0)) (symbol \"S_0_1\" "
        "(circle (center 0 0) (radius 1))) "
        "(rectangle (start 0 0) (end 1 1) (stroke (width 0) (type default))) " +
        pin("1") + ")))");
    REQUIRE_OK(s);
    const auto& cached = qicad::get<qicad::Symbol>(s->librarySymbols().at(0));
    REQUIRE(cached.items().size() == 3U);
    // A cached shape without a stroke has the stored default too.
    const auto circle = all_of<qicad::schematic::ShapeItem>(body(cached, 0).items).at(0);
    REQUIRE(circle.stroke);
    CHECK_EQ(*circle.stroke->width, 0.0);
    CHECK(*circle.stroke->type == qicad::StrokeType::Default);
    const auto& unit = body(cached, 1);
    CHECK_EQ(unit.name, std::string("S_1_1"));
    REQUIRE(unit.items.size() == 2U);
    CHECK(qicad::holdsAlternative<qicad::schematic::ShapeItem>(unit.items[0]));
    CHECK(qicad::holdsAlternative<qicad::schematic::LibraryPin>(unit.items[1]));
    const auto text = s->serialize();
    REQUIRE_OK(text);
    CHECK(text->find("(rectangle") > positionOf(*text, "(symbol \"S_1_1\""));
    CHECK(test::flat(*text).find("(radius 1) (stroke (width 0) (type default))") != std::string::npos);
    const auto again = qicad::Schematic::parse(*text);
    REQUIRE_OK(again);
    CHECK((qicad::get<qicad::Symbol>(again->librarySymbols().at(0)).items() == cached.items()));
}

TEST_CASE("symbol library: schematic caches type the footprint members the schematic format lists") {
    const auto s = qicad::Schematic::parse(
        "(kicad_sch (version 20261130) (uuid \"a0000000-0000-4000-8000-0000000000aa\")\n"
        "(lib_symbols (symbol \"L:S\" (associated_footprints (footprint \"F:A\" (map \"m\"))) (pin_maps (pin_map \"m\" (entry \"1\" \"2\"))) "
        "(symbol \"S_1_1\" (unit_name \"U\")))))");
    REQUIRE_OK(s);
    const auto& cached = qicad::get<qicad::Symbol>(s->librarySymbols().at(0));
    // The schematic format lists footprint associations and pin maps among a
    // cached definition's members, so they are typed as in a library.
    REQUIRE(cached.pinMaps());
    REQUIRE(cached.pinMaps()->maps.size() == 1);
    CHECK_EQ(cached.pinMaps()->maps[0].entries.at(0).pad, std::string("2"));
    CHECK(rawLists(cached.items(), "pin_maps").empty());
    REQUIRE(cached.associatedFootprints());
    CHECK_EQ(cached.associatedFootprints()->footprints.at(0).footprint, std::string("F:A"));
    const auto text = s->serialize();
    REQUIRE_OK(text);
    const auto again = qicad::Schematic::parse(*text);
    REQUIRE_OK(again);
    CHECK(qicad::get<qicad::Symbol>(again->librarySymbols().at(0)) == cached);
    // unit_name is read in a cache too: KiCad writes it there, and the
    // reference's unit suffix uses it.
    REQUIRE(body(cached, 0).unitName);
    CHECK_EQ(*body(cached, 0).unitName, std::string("U"));
}

TEST_CASE("symbol library: how a stacked pin's number is shown") {
    using qicad::schematic::PinNumberDisplay;
    const auto pin = [](const std::string& more) {
        return "(symbol \"A\" (symbol \"A_1_1\" (pin input line (at 0 0 0) (length 1) (name \"N\") (number \"[1-3]\") " + more + ")))";
    };
    for (const auto& [name, display] :
         {std::pair{"first", PinNumberDisplay::First}, std::pair{"first_and_icon", PinNumberDisplay::FirstAndIcon},
          std::pair{"first_and_count", PinNumberDisplay::FirstAndCount}, std::pair{"icon_only", PinNumberDisplay::IconOnly}}) {
        const auto parsed = qicad::SymbolLibrary::parse(library(pin(std::string("(number_display ") + name + ") (stack_icon_on_name yes)")));
        REQUIRE_OK(parsed);
        const auto text = parsed->serialize();
        REQUIRE_OK(text);
        const auto again = qicad::SymbolLibrary::parse(*text);
        REQUIRE_OK(again);
        const auto read = all_of<qicad::schematic::LibraryPin>(body(symbol(*again, "A"), 0).items).at(0);
        CHECK(read.numberDisplay == display);
        CHECK(read.stackIconOnName);
        CHECK(!parsed->compatibility(qicad::KiCadRelease::V10).exact());
    }
    // The defaults are not written.
    const auto plain = qicad::SymbolLibrary::parse(library(pin("(number_display all) (stack_icon_on_name no)")));
    REQUIRE_OK(plain);
    CHECK(plain->serialize()->find("number_display") == std::string::npos);
    CHECK(plain->serialize()->find("stack_icon_on_name") == std::string::npos);
}
