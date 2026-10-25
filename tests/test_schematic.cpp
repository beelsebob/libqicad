// Reading, writing and validating .kicad_sch schematics.
#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <variant>

#include "kicad/kicad.hpp"
#include "test_framework.hpp"

namespace {

std::string fixture(const std::string& name) {
    std::ifstream in(std::string(KICAD_RW_TEST_DATA_DIR) + "/" + name, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

template <class T, class Items>
std::vector<T> all_of(const Items& items) {
    std::vector<T> out;
    for (const auto& item : items) {
        if (std::holds_alternative<T>(item)) {
            out.push_back(std::get<T>(item));
        }
    }
    return out;
}

template <class Items>
std::vector<kicad::sexpr::List> raw_lists(const Items& items, const std::string& head) {
    std::vector<kicad::sexpr::List> out;
    for (const auto& item : items) {
        if (std::holds_alternative<kicad::sexpr::Node>(item)) {
            const auto& node = std::get<kicad::sexpr::Node>(item);
            if (node.is_list() && node.list().head == head) {
                out.push_back(node.list());
            }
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
           ") (unit 1) (body_style 0) (exclude_from_sim no) (in_bom yes) (on_board yes) (in_pos_files yes) (dnp no) " +
           U + " " + more + ")";
}

void expect_error(const std::string& text, kicad::ErrorCode code, const std::string& fragment) {
    const auto result = kicad::parse_schematic(text);
    if (result) {
        test::fail(__FILE__, __LINE__, "expected failure for: " + text);
        return;
    }
    if (result.error().code != code || result.error().message.find(fragment) == std::string::npos) {
        test::fail(__FILE__, __LINE__,
                   "unexpected error " + std::string(kicad::to_string(result.error().code)) + ": " +
                       result.error().message + " (wanted \"" + fragment + "\")");
    }
}

bool canonical_uuid(const std::string& s) {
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

} // namespace

TEST_CASE("schematic: full fixture parses with typed values") {
    const auto parsed = kicad::parse_schematic(fixture("full.kicad_sch"));
    REQUIRE_OK(parsed);
    const kicad::Schematic& s = *parsed;
    CHECK_EQ(s.version, 20261015);
    CHECK_EQ(*s.uuid, std::string("a0000000-0000-4000-8000-000000000001"));
    CHECK_EQ(s.paper->name, std::string("A4"));
    CHECK_EQ(*s.embedded_fonts, false);
    CHECK(s.upgrade_blockers.empty());

    // Library cache.
    REQUIRE(s.lib_symbols && s.lib_symbols->size() == 1U);
    const auto& lib = std::get<kicad::LibSymbol>(s.lib_symbols->at(0));
    CHECK(*lib.power == kicad::PowerKind::Local);
    CHECK_EQ(*lib.pin_numbers->hide, true);
    CHECK_EQ(*lib.pin_names->offset, 0.0);
    CHECK(lib.body_styles->demorgan);
    CHECK((lib.body_styles->names == kicad::StringList{"Alt"}));
    CHECK_EQ(*lib.in_pos_files, true);
    CHECK_EQ(*lib.duplicate_pin_numbers_are_jumpers, false);
    const auto lib_props = all_of<kicad::SchProperty>(lib.items);
    REQUIRE(lib_props.size() == 3U);
    CHECK(lib_props[2].is_private);
    const auto bodies = all_of<kicad::LibSymbolBody>(lib.items);
    REQUIRE(bodies.size() == 2U);
    CHECK((kicad::body_unit_and_style(lib, bodies[0]) == std::pair<std::int64_t, std::int64_t>{0, 1}));
    CHECK((kicad::body_unit_and_style(lib, bodies[1]) == std::pair<std::int64_t, std::int64_t>{1, 1}));
    CHECK(all_of<kicad::SchGraphic>(bodies[0].items).at(0).shape == kicad::SchShape::Rectangle);
    const auto pins = all_of<kicad::LibPin>(bodies[1].items);
    REQUIRE(pins.size() == 2U);
    CHECK(pins[0].type == kicad::PinElectricalType::Passive);
    CHECK(pins[0].style == kicad::PinGraphicStyle::Line);
    CHECK_EQ(pins[0].name->text, std::string("~")); // a literal tilde in a current file
    CHECK_EQ(pins[0].number->text, std::string("1"));
    REQUIRE(pins[0].alternates.size() == 1U);
    CHECK(pins[0].alternates[0].style == kicad::PinGraphicStyle::Inverted);
    CHECK_EQ(pins[0].custom_properties.at(0).value, std::string("test"));
    CHECK(pins[1].style == kicad::PinGraphicStyle::Clock);
    CHECK_EQ(*pins[1].hide, true);
    CHECK_EQ(raw_lists(lib.items, "embedded_fonts").size(), 1U); // unknown member kept

    // Sheet content.
    CHECK_EQ(all_of<kicad::SchJunction>(s.items).at(0).color->a, 0.0);
    CHECK((*all_of<kicad::SchBusEntry>(s.items).at(0).size == kicad::Point{2.54, -2.54})); // signed displacement
    const auto wires = all_of<kicad::SchWire>(s.items);
    REQUIRE(wires.size() == 2U);
    CHECK_EQ(wires[0].custom_properties.at(0).name, std::string("net"));
    CHECK(wires[1].bus);
    const auto graphics = all_of<kicad::SchGraphic>(s.items);
    REQUIRE(graphics.size() == 5U);
    CHECK(graphics[0].end_shape->style == kicad::LineEndingStyle::Arrow);
    CHECK_EQ(*graphics[0].end_shape->width, 0.5);
    CHECK(graphics[1].fill->type == kicad::SchFillType::Color);
    CHECK(graphics[3].shape == kicad::SchShape::Bezier);
    CHECK(graphics[4].shape == kicad::SchShape::EllipseArc);
    CHECK_EQ(*graphics[4].end_angle, 90.0);

    const auto texts = all_of<kicad::SchText>(s.items);
    REQUIRE(texts.size() == 5U);
    CHECK_EQ(*texts[0].exclude_from_sim, false);
    CHECK_EQ(*texts[0].effects->hyperlink, std::string("https://example.com"));
    CHECK_EQ(*texts[1].fields_autoplaced, true);
    CHECK(*texts[2].shape == kicad::LabelShape::Diamond);
    CHECK(*texts[4].shape == kicad::LabelShape::Round);
    CHECK_EQ(*texts[4].length, 2.54);

    const auto box = all_of<kicad::SchTextBox>(s.items).at(0);
    CHECK((box.size == kicad::Size{10, 5}));
    CHECK((*box.margins == kicad::Margins{1, 1, 1, 1}));
    const auto table = all_of<kicad::SchTable>(s.items).at(0);
    CHECK_EQ(*table.column_count, 2);
    CHECK_EQ(*table.border->header, true);
    CHECK((*table.column_widths == std::vector<double>{10, 20}));
    REQUIRE(table.cells.size() == 2U);
    CHECK_EQ(table.cells[1].text, std::string("B"));
    CHECK((*table.cells[1].span == kicad::CellSpan{1, 1}));
    const auto img = all_of<kicad::SchImage>(s.items).at(0);
    CHECK_EQ(*img.scale, 1.5);
    CHECK_EQ(img.data.size(), 2U);
    const auto area = all_of<kicad::SchRuleArea>(s.items).at(0);
    CHECK_EQ(area.boundary.pts->size(), 3U);
    CHECK_EQ(*area.in_bom, true);

    const auto symbol = all_of<kicad::SchSymbol>(s.items).at(0);
    CHECK_EQ(*symbol.body_style, 0);
    CHECK(symbol.mirror->x && symbol.mirror->y);
    CHECK_EQ(*symbol.in_pos_files, true);
    REQUIRE(symbol.pins.size() == 2U);
    CHECK_EQ(*symbol.pins[1].alternate, std::string("ALT"));
    REQUIRE(symbol.instances && symbol.instances->size() == 1U);
    const auto& project = symbol.instances->at(0);
    CHECK_EQ(project.name, std::string("test"));
    CHECK_EQ(*project.paths.at(0).reference, std::string("R1"));
    CHECK_EQ(project.paths.at(0).extra.size(), 1U); // the variant, kept verbatim
    CHECK_EQ(symbol.custom_properties.at(0).value, std::string("ACME"));

    const auto sheet = all_of<kicad::SchSheet>(s.items).at(0);
    CHECK_EQ(*sheet.sheet_name(), std::string("Child"));
    CHECK_EQ(*sheet.sheet_file(), std::string("child.kicad_sch"));
    REQUIRE(sheet.pins.size() == 1U);
    CHECK(sheet.pins[0].shape == kicad::LabelShape::Input);
    CHECK_EQ(*sheet.instances->at(0).paths.at(0).page, std::string("2"));

    const auto chain = all_of<kicad::NetChain>(s.items).at(0);
    CHECK_EQ(chain.from->reference, std::string("R1"));
    CHECK_EQ(chain.to->pin, std::string("2"));
    CHECK_EQ(*chain.net_class, std::string("Fast"));
    CHECK_EQ(chain.nets->size(), 2U);
    CHECK_EQ(raw_lists(s.items, "embedded_files").size(), 1U);
    REQUIRE(s.sheet_instances && s.sheet_instances->size() == 1U);
    CHECK_EQ(s.sheet_instances->at(0).path, std::string("/"));
}

TEST_CASE("schematic: round trip is lossless") {
    const auto first = kicad::parse_schematic(fixture("full.kicad_sch"));
    REQUIRE_OK(first);
    const auto text = kicad::serialize_schematic(*first);
    REQUIRE_OK(text);
    const auto second = kicad::parse_schematic(*text);
    REQUIRE_OK(second);
    CHECK(*first == *second);
    const auto again = kicad::serialize_schematic(*second);
    REQUIRE_OK(again);
    CHECK_EQ(*again, *text);
    for (const std::string_view piece :
         {std::string_view("(pin passive line"), std::string_view("(alternate \"ALT\" input inverted)"),
          std::string_view("(power local)"), std::string_view("(body_styles demorgan \"Alt\")"),
          std::string_view("(hyperlink \"https://example.com\")"),
          std::string_view("(data iVBORw0KGgo AAAANSUhEUg==)"), std::string_view("(variant (name \"Lite\") (dnp yes))")}) {
        CHECK(text->find(piece) != std::string::npos);
    }
}

TEST_CASE("schematic: field validation") {
    using kicad::ErrorCode;
    expect_error(sch("(junction (diameter 1) " + U + ")"), ErrorCode::MissingRequiredField, "(at ...)");
    expect_error(sch("(wire (pts (xy 0 0)) " + U + ")"), ErrorCode::InvalidDimensions, "two xy points");
    expect_error(sch("(wire (pts (xy 0 0) (xy 1 1)))"), ErrorCode::MissingRequiredField, "(uuid ...)");
    expect_error(sch("(global_label \"X\" (at 0 0 0) " + U + ")"), ErrorCode::MissingRequiredField, "(shape ...)");
    expect_error(sch("(global_label \"X\" (shape sideways) (at 0 0 0) " + U + ")"), ErrorCode::InvalidValue,
                 "sideways");
    expect_error(sch("(sheet (at 0 0) (size 1 1) " + U + " (pin \"P\" diamond (at 0 0 0) " + U + "))"),
                 ErrorCode::InvalidValue, "diamond"); // sheet pins use the first five shapes
    expect_error(sch("(label \"X\" (at 0 0) " + U + ")"), ErrorCode::InvalidDimensions, "label[0]/at");
    expect_error(sch("(sheet (at 0 0 0) (size 1 1) " + U + ")"), ErrorCode::InvalidDimensions, "sheet[0]/at");
    expect_error(sch(placed("(mirror z)")), ErrorCode::InvalidValue, "\"z\"");
    expect_error(sch(placed("(pin \"1\" " + U + " (number \"1\"))")), ErrorCode::InvalidValue, "exactly");
    expect_error(sch("(symbol (lib_id \"L:S\") (at 0 0 0) " + U + ")"), ErrorCode::MissingRequiredField, "(unit ...)");
    expect_error(sch(placed("(instances (path \"/x\"))")), ErrorCode::InvalidValue, "(project ...)");
    expect_error(sch(placed("(instances (project \"p\" (path \"x\" (reference \"R\"))))")), ErrorCode::InvalidValue,
                 "must begin with '/'");
    expect_error(sch("(bezier (pts (xy 0 0) (xy 1 1) (xy 2 2)) " + U + ")"), ErrorCode::InvalidDimensions,
                 "exactly four");
    expect_error(sch("(polyline (pts (xy 0 0)) " + U + ")"), ErrorCode::InvalidDimensions, "two or more");
    expect_error(sch("(ellipse (center 0 0) (major_radius 1) (minor_radius 1) " + U + ")"),
                 ErrorCode::MissingRequiredField, "(rotation_angle ...)");
    expect_error(sch("(polyline (pts (xy 0 0) (xy 1 1)) (start_shape barb) " + U + ")"), ErrorCode::InvalidValue,
                 "barb");
    expect_error(sch("(image (at 0 0) " + U + " (data \"quoted\"))"), ErrorCode::InvalidValue, "base64");
    expect_error(sch("(rule_area (dnp no))"), ErrorCode::MissingRequiredField, "(polyline ...)");
    expect_error(sch("(rule_area (polyline (pts (xy 0 0) (xy 1 1))) (polyline (pts (xy 0 0) (xy 1 1))))"),
                 ErrorCode::DuplicateEntry, "polyline");
    expect_error(sch("(lib_symbols (symbol \"L:S\" (power somewhere)))"), ErrorCode::InvalidValue, "somewhere");
    expect_error(sch("(lib_symbols (symbol \"L:S\" (symbol \"L:S_1_1\" (pin passive squiggle))))"),
                 ErrorCode::InvalidValue, "squiggle");
    expect_error(sch("(lib_symbols (symbol \"L:S\") (symbol \"L:S\"))"), ErrorCode::DuplicateEntry, "L:S");
    expect_error(sch("(wire (pts (xy 0 0) (xy 1 1)) (custom_property \"only-name\") " + U + ")"),
                 ErrorCode::InvalidDimensions, "custom_property");
    // The assembly flags are explicit yes/no, never presence forms.
    expect_error(sch("(symbol (lib_id \"L:S\") (at 0 0 0) (in_bom) " + U + ")", "20250101"),
                 ErrorCode::InvalidDimensions, "in_bom");
    expect_error(sch("(paper \"A4\") (paper \"A3\")"), ErrorCode::DuplicateEntry, "paper");
    expect_error("(kicad_sch (version 20261015))", ErrorCode::MissingRequiredField, "root (uuid ...)");
    // Values out of range are retained, not rejected.
    CHECK(kicad::parse_schematic(sch("(junction (at 0 0) (diameter -1) (color 999 0 0 7) " + U + ")")).has_value());
}

TEST_CASE("schematic: booleans follow the version rules") {
    using kicad::ErrorCode;
    // Bare hide in pin_names, pin_numbers and library pins before 20241004 only.
    const auto old = kicad::parse_schematic(
        sch("(lib_symbols (symbol \"L:S\" (pin_names hide) (pin_numbers hide) "
            "(symbol \"L:S_1_1\" (pin input line hide))))",
            "20240901"));
    REQUIRE_OK(old);
    const auto& lib = std::get<kicad::LibSymbol>(old->lib_symbols->at(0));
    CHECK(*lib.pin_names->hide && *lib.pin_numbers->hide);
    expect_error(sch("(lib_symbols (symbol \"L:S\" (pin_names (hide))))"), ErrorCode::InvalidDimensions, "hide");
    // Property hide is never a presence form; show_name, do_not_autoplace and locked may be.
    expect_error(sch(placed("(property \"R\" \"1\" (at 0 0 0) (hide))")), ErrorCode::InvalidDimensions, "hide");
    CHECK(kicad::parse_schematic(sch(placed("(property \"R\" \"1\" (at 0 0 0) (show_name) (do_not_autoplace))")))
              .has_value());
    CHECK(kicad::parse_schematic(sch("(wire (pts (xy 0 0) (xy 1 1)) (locked) " + U + ")")).has_value());
}

TEST_CASE("schematic: defined upgrades are applied on read") {
    // page -> paper (20200506), literal ~ (20250318), unconnected (20210123),
    // field id (20220929), text box start/end (20220328).
    const auto s = kicad::parse_schematic(
        sch("(page \"A3\")\n"
            "(lib_symbols (symbol \"L:S\" (property \"Value\" \"~\" (at 0 0 0) (id 1))\n"
            "  (symbol \"L:S_1_1\" (pin unconnected line (name \"~\") (number \"~\")))))\n"
            "(text_box \"T\" (start 1 2) (end 11 7) " + U + ")",
            "20200401"));
    REQUIRE_OK(s);
    CHECK_EQ(s->paper->name, std::string("A3"));
    const auto& lib = std::get<kicad::LibSymbol>(s->lib_symbols->at(0));
    const auto prop = all_of<kicad::SchProperty>(lib.items).at(0);
    CHECK_EQ(prop.value, std::string(""));
    CHECK(prop.extra.empty()); // legacy id dropped
    const auto pin = all_of<kicad::LibPin>(all_of<kicad::LibSymbolBody>(lib.items).at(0).items).at(0);
    CHECK(pin.type == kicad::PinElectricalType::NoConnect);
    CHECK_EQ(pin.name->text, std::string(""));
    const auto box = all_of<kicad::SchTextBox>(s->items).at(0);
    CHECK((box.at == kicad::Placement{1, 2, 0.0}));
    CHECK((box.size == kicad::Size{10, 5}));

    // The first format's sheet fields are the sheet name and file.
    const auto first = kicad::parse_schematic(
        sch("(sheet (at 0 0) (size 1 1) (property \"Field0\" \"Child\" (at 0 0 0)) "
            "(property \"Field1\" \"child.kicad_sch\" (at 0 0 0)))",
            "20200310"));
    REQUIRE_OK(first);
    const auto sheet = all_of<kicad::SchSheet>(first->items).at(0);
    CHECK_EQ(*sheet.sheet_name(), std::string("Child"));
    CHECK_EQ(*sheet.sheet_file(), std::string("child.kicad_sch"));
}

TEST_CASE("schematic: UUIDs are allocated for files that predate them") {
    const auto old = kicad::parse_schematic(
        "(kicad_sch (version 20210101) (wire (pts (xy 0 0) (xy 1 1))) (junction (at 0 0)))");
    REQUIRE_OK(old);
    REQUIRE(old->uuid.has_value());
    CHECK(canonical_uuid(*old->uuid));
    const auto wire = all_of<kicad::SchWire>(old->items).at(0);
    CHECK(canonical_uuid(*wire.uuid));
    CHECK(*wire.uuid != *old->uuid);
    CHECK(canonical_uuid(*all_of<kicad::SchJunction>(old->items).at(0).uuid));

    // Junction UUIDs came later than other items.
    const auto mid = kicad::parse_schematic(sch("(junction (at 0 0))", "20211001"));
    REQUIRE_OK(mid);
    CHECK(all_of<kicad::SchJunction>(mid->items).at(0).uuid.has_value());
    expect_error(sch("(junction (at 0 0))", "20211123"), kicad::ErrorCode::MissingRequiredField, "(uuid ...)");

    // 20210126 duplicated the symbol's UUID into its pins: they are regenerated.
    const auto dup = kicad::parse_schematic(
        sch("(symbol (lib_id \"L:S\") (at 0 0 0) " + U + " (pin \"1\" " + U + "))", "20210126"));
    REQUIRE_OK(dup);
    const auto sym = all_of<kicad::SchSymbol>(dup->items).at(0);
    CHECK(*sym.pins.at(0).uuid != *sym.uuid);
    CHECK(canonical_uuid(*sym.pins.at(0).uuid));
}

TEST_CASE("schematic: undefined conversions block writing") {
    // Before 20210621 (overbar) and 20221126 (instance locations).
    const auto old = kicad::parse_schematic(fixture("full.kicad_sch").replace(
        fixture("full.kicad_sch").find("(version 20261015)"), 18, "(version 20210701)"));
    REQUIRE_OK(old);
    REQUIRE(old->upgrade_blockers.size() == 3U); // instance locations, image scale, variants
    const auto refused = kicad::serialize_schematic(*old);
    REQUIRE(!refused);
    CHECK(refused.error().code == kicad::ErrorCode::ConversionRefused);
    CHECK_EQ(kicad::validate_schematic(*old).size(), 3U);
    // An application that resolved them may clear the list.
    kicad::Schematic resolved = *old;
    resolved.upgrade_blockers.clear();
    const auto written = kicad::serialize_schematic(resolved);
    REQUIRE_OK(written);
    CHECK(written->find("(version 20261015)") != std::string::npos);

    using kicad::ErrorCode;
    const auto legacy_store = kicad::parse_schematic(
        sch("(symbol_instances (path \"/a/b\" (reference \"R1\") (unit 1) (value \"10k\")))", "20230101"));
    REQUIRE_OK(legacy_store);
    REQUIRE(legacy_store->upgrade_blockers.size() == 1U);
    CHECK(legacy_store->upgrade_blockers[0].message.find("symbol_instances") != std::string::npos);
    CHECK_EQ(*legacy_store->symbol_instances->at(0).value, std::string("10k"));

    const auto overbar = kicad::parse_schematic(sch("", "20210601"));
    REQUIRE_OK(overbar);
    CHECK(overbar->upgrade_blockers.at(0).message.find("overbar") != std::string::npos);

    // A current file has none, and a symbol_instances store in it is kept.
    const auto current = kicad::parse_schematic(sch("(symbol_instances (path \"/a\" (reference \"R1\")))"));
    REQUIRE_OK(current);
    CHECK(current->upgrade_blockers.empty());
}

TEST_CASE("schematic: writer policy and current-file requirements") {
    // A non-cardinal label angle is retained on read but not written strictly.
    const auto odd = kicad::parse_schematic(sch("(label \"X\" (at 0 0 45) " + U + ")"));
    REQUIRE_OK(odd);
    CHECK_EQ(*all_of<kicad::SchText>(odd->items).at(0).at.angle, 45.0);
    const auto strict = kicad::serialize_schematic(*odd);
    REQUIRE(!strict);
    CHECK(strict.error().code == kicad::ErrorCode::InvalidValue);
    CHECK(strict.error().message.find("0, 90, 180 or 270") != std::string::npos);
    CHECK(kicad::serialize_schematic(*odd, kicad::WriteOptions{.validation = kicad::Validation::Lenient}).has_value());
    CHECK(kicad::parse_schematic(sch(placed("", "450"))).has_value());
    CHECK(!kicad::serialize_schematic(*kicad::parse_schematic(sch(placed("", "30")))).has_value());
    CHECK(kicad::serialize_schematic(*kicad::parse_schematic(sch(placed("", "-90")))).has_value());

    // Members required in current output are optional in older files.
    const auto older = kicad::parse_schematic(sch("(symbol (lib_id \"L:S\") (at 0 0 0) " + U + ")", "20250101"));
    REQUIRE_OK(older);
    // ...but must be supplied before the schematic can be written.
    CHECK(!kicad::serialize_schematic(*older).has_value());
}

TEST_CASE("schematic: versions and the vertical bar") {
    using kicad::ErrorCode;
    expect_error(sch("", "20261016"), ErrorCode::UnsupportedVersion, "newer");
    expect_error("(kicad_sch (uuid \"x\"))", ErrorCode::MissingRequiredField, "(version ...)");
    expect_error("(kicad_pcb (version 20261015))", ErrorCode::InvalidValue, "kicad_sch");
    expect_error(sch("(page \"A3\")"), ErrorCode::InvalidValue, "spelling before format 20200506");
    expect_error(sch("(paper \"A3\")", "20200505"), ErrorCode::InvalidValue, "begins at format 20200506");
    expect_error(sch("(text a|b (at 0 0 0) " + U + ")"), ErrorCode::InvalidSyntax, "'|'");
    CHECK(kicad::parse_schematic(sch("(text a|b (at 0 0 0) " + U + ")", "20240619")).has_value());
    const auto newer = kicad::parse_schematic(sch("", "20300101"),
                                              kicad::ReadOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(newer);
    CHECK(!kicad::serialize_schematic(newer->value).has_value());
    CHECK(kicad::serialize_schematic(newer->value, kicad::WriteOptions{.allow_version_downgrade = true}).has_value());
}

TEST_CASE("schematic: lenient mode keeps invalid data verbatim") {
    const std::string text = sch("(junction (at 0 0) (diameter big) " + U + ")\n(wire (pts (xy 0 0)) " + U + ")");
    CHECK(!kicad::parse_schematic(text).has_value());
    const auto result = kicad::parse_schematic(text, kicad::ReadOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(result);
    CHECK_EQ(result->diagnostics.size(), 2U);
    CHECK_EQ(all_of<kicad::SchJunction>(result->value.items).at(0).extra.size(), 1U);
    CHECK_EQ(all_of<kicad::SchWire>(result->value.items).at(0).extra.at(0).list().head, std::string("pts"));
    const auto out =
        kicad::serialize_schematic(result->value, kicad::WriteOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(out);
    CHECK(out->find("(diameter big)") != std::string::npos);
    CHECK(!kicad::validate_schematic(result->value).empty());
}

TEST_CASE("schematic: building a schematic from code") {
    kicad::Schematic s = kicad::Schematic::make_new();
    REQUIRE(s.uuid.has_value());
    CHECK(canonical_uuid(*s.uuid));
    kicad::SchWire w;
    w.pts = {kicad::Point{0, 0}, kicad::Point{10, 0}};
    w.uuid = kicad::new_uuid();
    s.items.emplace_back(w);
    kicad::SchText label;
    label.kind = kicad::SchTextKind::HierarchicalLabel;
    label.text = "OUT";
    label.shape = kicad::LabelShape::Output;
    label.at = kicad::Placement{10, 0, 180.0};
    label.uuid = kicad::new_uuid();
    s.items.emplace_back(label);
    kicad::SchSymbol sym;
    sym.lib_id = "Device:R";
    sym.at = kicad::Placement{5, 5, 0.0};
    sym.unit = 1;
    sym.body_style = 0;
    sym.exclude_from_sim = false;
    sym.in_bom = true;
    sym.on_board = true;
    sym.in_pos_files = true;
    sym.dnp = false;
    sym.mirror = kicad::Mirror{false, true};
    sym.uuid = kicad::new_uuid();
    kicad::SchProperty ref;
    ref.name = "Reference";
    ref.value = "R1";
    ref.at = kicad::Placement{5, 4, 0.0};
    sym.properties.push_back(ref);
    sym.pins.push_back(kicad::SchSymbolPin{"1", kicad::new_uuid(), std::nullopt});
    s.items.emplace_back(sym);

    const auto text = kicad::serialize_schematic(s);
    REQUIRE_OK(text);
    CHECK(text->find("(hierarchical_label \"OUT\"\n    (shape output)\n    (at 10 0 180)") != std::string::npos);
    CHECK(text->find("(mirror y)") != std::string::npos);
    const auto reread = kicad::parse_schematic(*text);
    REQUIRE_OK(reread);
    CHECK(*reread == s);

    // Required members are enforced on write.
    kicad::Schematic bad = kicad::Schematic::make_new();
    kicad::SchWire nameless;
    nameless.pts = {kicad::Point{0, 0}, kicad::Point{1, 0}};
    bad.items.emplace_back(nameless);
    const auto refused = kicad::serialize_schematic(bad);
    REQUIRE(!refused);
    CHECK(refused.error().code == kicad::ErrorCode::MissingRequiredField);
}

TEST_CASE("schematic: files") {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "kicad_rw_schematic_test";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const auto source = kicad::read_schematic(fs::path(KICAD_RW_TEST_DATA_DIR) / "full.kicad_sch");
    REQUIRE_OK(source);
    REQUIRE_OK(kicad::write_schematic(dir / "copy.kicad_sch", *source));
    const auto reread = kicad::read_schematic(dir / "copy.kicad_sch");
    REQUIRE_OK(reread);
    CHECK(*reread == *source);
    CHECK(kicad::read_schematic(dir / "copy.kicad_pcb").error().code == kicad::ErrorCode::InvalidFileName);
    std::ofstream(dir / "newer.kicad_sch") << "(kicad_sch (version 20990101))";
    const auto refused = kicad::write_schematic(dir / "newer.kicad_sch", *source);
    REQUIRE(!refused);
    CHECK(refused.error().code == kicad::ErrorCode::UnsupportedVersion);
    fs::remove_all(dir);
}
