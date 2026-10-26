// Reading, writing and validating .kicad_mod footprint-library files.
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <variant>

#include "kicad/kicad.hpp"
#include "test_framework.hpp"

namespace {

    using kicad::ErrorCode;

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

    /// Unrecognized (kept) items with the given name.
    template <class Items>
    std::vector<kicad::Unrecognized> raw_lists(const Items& items, const std::string& head) {
        std::vector<kicad::Unrecognized> out;
        for (const auto& item : items) {
            if (const auto* kept = std::get_if<kicad::Unrecognized>(&item); kept && kept->name() == head) {
                out.push_back(*kept);
            }
        }
        return out;
    }

    /// A minimal footprint around `body`, at `version`.
    std::string footprint(const std::string& body, const std::string& version = "20260206") {
        return "(footprint \"X\" (version " + version + ") (layer \"F.Cu\")\n" + body + "\n)";
    }

    void expect_error(const std::string& text, ErrorCode code, const std::string& fragment) {
        const auto result = kicad::parse_footprint(text);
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

    const kicad::WriteOptions keep_instance{.keep_board_instance_data = true};
    const kicad::ReadOptions lenient_read{.validation = kicad::Validation::Lenient};
    const std::string current_version = "(version " + std::to_string(kicad::board::footprint_versions::current) + ")";

}  // namespace

TEST_CASE("footprint: full fixture parses with typed values") {
    const auto file = kicad::parse_footprint(fixture("full.kicad_mod"));
    REQUIRE_OK(file);
    REQUIRE(file->leading_comments().size() == 1U);
    REQUIRE(file->trailing_comments().size() == 1U);
    const auto& fp = file->footprint();
    CHECK_EQ(fp.lib_id, std::string("SOIC-8_Test"));
    CHECK_EQ(*fp.version, std::int64_t{20260206});
    CHECK_EQ(*fp.generator, std::string("pcbnew"));
    CHECK_EQ(*fp.layer, std::string("F.Cu"));
    CHECK_EQ(*fp.descr, std::string("SOIC, 8 pins, \"test\" footprint"));
    CHECK((*fp.attributes == kicad::StringList{"smd", "exclude_from_bom"}));
    CHECK((*fp.private_layers == kicad::StringList{"User.1"}));
    CHECK((*fp.net_tie_pad_groups == kicad::StringList{"1,2"}));
    CHECK_EQ(*fp.duplicate_pad_numbers_are_jumpers, false);
    REQUIRE(fp.jumper_pad_groups.has_value());
    REQUIRE(fp.jumper_pad_groups->size() == 2U);
    CHECK(((*fp.jumper_pad_groups)[0] == kicad::StringList{"3", "4"}));
    CHECK(((*fp.jumper_pad_groups)[1] == kicad::StringList{"A", "B"}));
    CHECK_EQ(*fp.solder_mask_margin, 0.05);
    CHECK_EQ(*fp.solder_paste_margin, -0.02);
    CHECK_EQ(*fp.solder_paste_margin_ratio, -0.1);
    CHECK_EQ(*fp.clearance, 0.2);
    CHECK_EQ(*fp.zone_connect, std::int64_t{1});
    CHECK((*fp.component_classes == kicad::StringList{"Analog", "Power"}));
    CHECK_EQ(*fp.embedded_fonts, false);
    CHECK((*fp.stackup == kicad::StringList{"F.Cu", "B.Cu"}));
    REQUIRE(fp.units && fp.units->size() == 2U);
    CHECK_EQ((*fp.units)[1].name, std::string("B"));
    CHECK(((*fp.units)[1].pins == kicad::StringList{"5", "6", "7"}));

    const auto props = all_of<kicad::board::FootprintProperty>(fp.items);
    REQUIRE(props.size() == 3U);
    CHECK_EQ(props[0].value, std::string("REF**"));
    CHECK_EQ(*props[1].attributes.unlocked, true);
    CHECK_EQ(*props[2].attributes.hide, true);
    const auto texts = all_of<kicad::board::FootprintText>(fp.items);
    REQUIRE(texts.size() == 1U);
    CHECK_EQ(*texts[0].attributes.at->angle, 90.0);
    CHECK_EQ(texts[0].attributes.effects->font.color->b, std::int64_t{30});
    CHECK_EQ(*texts[0].attributes.hide, true);  // read from inside effects
    CHECK(texts[0].attributes.effects->extra.empty());

    const auto graphics = all_of<kicad::board::Graphic>(fp.items);
    REQUIRE(graphics.size() == 6U);
    CHECK(graphics[1].shape == kicad::board::GraphicShape::Rect);
    CHECK_EQ(*graphics[1].radius, 0.1);
    CHECK(graphics[2].fill->type == kicad::board::FillType::Yes);
    CHECK(graphics[3].shape == kicad::board::GraphicShape::Arc);
    CHECK_EQ(graphics[3].mid->y, -1.45);
    CHECK(graphics[5].shape == kicad::board::GraphicShape::Curve);

    const auto pads = all_of<kicad::board::Pad>(fp.items);
    REQUIRE(pads.size() == 4U);
    CHECK(pads[0].shape == kicad::board::PadShape::RoundRect);
    CHECK(pads[0].chamfer->top_left && pads[0].chamfer->bottom_left && !pads[0].chamfer->top_right);
    CHECK_EQ(*pads[0].pinfunction, std::string("IN"));
    CHECK_EQ(pads[1].net->name, std::string("GND"));
    CHECK(pads[1].shape == kicad::board::PadShape::Trapezoid);
    CHECK((*pads[1].rect_delta == kicad::Point{0.1, 0}));
    CHECK_EQ(*pads[1].die_delay, 12.5);
    CHECK(!pads[1].legacy_die_delay_length);
    CHECK(pads[2].type == kicad::board::PadType::ThruHole);
    CHECK(*pads[2].property == kicad::board::PadProperty::Heatsink);
    CHECK_EQ(pads[2].extra.size(), 1U);  // an unknown member, kept verbatim
    CHECK_EQ(*pads[2].zone_connect, std::int64_t{2});
    CHECK((*pads[2].zone_layer_connections == kicad::StringList{"F.Cu", "In1.Cu"}));
    CHECK_EQ(*pads[2].thermal_bridge_width, 0.5);  // legacy thermal_width spelling
    CHECK_EQ(*pads[2].thermal_bridge_angle, 45.0);
    CHECK_EQ(*pads[2].backdrill->size, 1.0);
    CHECK_EQ(*pads[2].backdrill->end_layer, std::string("In2.Cu"));
    CHECK(pads[2].front_post_machining->kind == kicad::board::PostMachiningKind::Countersink);
    CHECK_EQ(*pads[2].front_post_machining->angle, 90.0);
    CHECK(!pads[2].front_post_machining->depth);
    CHECK_EQ(pads[2].drill->offset->y, 0.1);
    CHECK(pads[3].type == kicad::board::PadType::NpThruHole);
    CHECK(pads[3].drill->oval);
    CHECK_EQ(pads[3].number, std::string(""));

    CHECK_EQ(all_of<kicad::board::Zone>(fp.items).size(), 1U);
    CHECK_EQ(all_of<kicad::Group>(fp.items).size(), 1U);
    const auto models = all_of<kicad::board::Model3D>(fp.items);
    REQUIRE(models.size() == 1U);
    CHECK_EQ(*models[0].hide, false);
    CHECK_EQ(*models[0].opacity, 0.8);
    CHECK((*models[0].rotate == kicad::board::Vector3{0, 0, -90}));
    const auto variants = all_of<kicad::board::FootprintVariant>(fp.items);
    REQUIRE(variants.size() == 1U);
    CHECK_EQ(variants[0].name, std::string("Lite"));
    CHECK_EQ(*variants[0].dnp, true);
    CHECK(!variants[0].exclude_from_pos_files);
    REQUIRE(variants[0].fields.size() == 1U);
    CHECK_EQ(variants[0].fields[0].value, std::string("SOIC-8_Lite"));

    const auto box = all_of<kicad::board::TextBox>(fp.items).at(0);
    CHECK_EQ(box.text, std::string("box"));
    CHECK((*box.end == kicad::Point{1, 1}));
    CHECK_EQ(*box.layer, std::string("Cmts.User"));
    REQUIRE(fp.embedded_files && fp.embedded_files->size() == 1U);
    const auto& model = std::get<kicad::EmbeddedFile>(fp.embedded_files->at(0));
    CHECK_EQ(model.name, std::string("x.step"));
    CHECK(model.type == kicad::EmbeddedFileType::Model);
    CHECK((*model.data == kicad::StringList{"KLUv/QBY"}));
    CHECK_EQ(raw_lists(fp.items, "future_extension").size(), 1U);
}

TEST_CASE("footprint: lossless round trip") {
    const auto file = kicad::parse_footprint(fixture("full.kicad_mod"));
    REQUIRE_OK(file);
    const auto text = kicad::serialize_footprint(*file, keep_instance);
    REQUIRE_OK(text);
    CHECK(text->starts_with("# Hand-written"));
    CHECK(text->find(current_version) != std::string::npos);
    CHECK(test::flat(*text).find("(jumper_pad_groups (\"3\" \"4\") (\"A\" \"B\"))") != std::string::npos);
    CHECK(text->find("(property pad_prop_heatsink)") != std::string::npos);
    CHECK(text->find("(thermal_bridge_width 0.5)") != std::string::npos);
    CHECK(text->find("thermal_width") == std::string::npos);
    CHECK(test::flat(*text).find("(front_post_machining countersink (size 2) (angle 90))") != std::string::npos);
    CHECK(text->find("(data | KLUv/QBY |)") != std::string::npos);
    const auto reread = kicad::parse_footprint(*text);
    REQUIRE_OK(reread);
    CHECK(*reread == *file);
    // Writing is stable.
    CHECK(kicad::serialize_footprint(*reread, keep_instance).value_or("") == *text);
    CHECK(kicad::validate_footprint(*file).empty());
}

TEST_CASE("footprint: library writing omits board-instance data") {
    const auto file = kicad::parse_footprint(R"((footprint "Lib:Part" (version 20260206) (layer "F.Cu")
        (uuid "u") (placed yes) (path "/abc") (sheetname "/") (sheetfile "a.kicad_sch")
        (transform (translate 10 20) (rotate 90) (scale 1 1))
        (property "Reference" "U1" (at 0 0) (layer "F.SilkS") (uuid "p1") (effects (font (size 1 1))))
        (pad "1" smd rect (at 0 0) (size 1 1) (layers "F.Cu") (net "GND") (pinfunction "A") (pintype "passive")
            (uuid "pad1"))
        (pad "2" smd rect (at 1 0) (size 1 1) (layers "F.Cu") (uuid "pad2"))
        (group "g" (uuid "g1") (members "pad2"))
        (zone (net "GND") (layer "F.Cu") (polygon (pts (xy 0 0) (xy 1 0) (xy 1 1))))
        (fp_line (start 0 0) (end 1 0) (stroke (width 0.1) (type solid)) (layer "F.Cu") (net "GND"))))");
    REQUIRE_OK(file);
    REQUIRE(file->footprint().transform.has_value());
    CHECK_EQ(file->footprint().transform->rotate, 90.0);

    const auto library = kicad::serialize_footprint(*file);
    REQUIRE_OK(library);
    for (const std::string_view absent : {"transform", "placed", "path", "sheetname", "sheetfile", "net", "pinfunction", "pintype"}) {
        if (library->find("(" + std::string(absent)) != std::string::npos) {
            test::fail(__FILE__, __LINE__, "library output contains (" + std::string(absent) + " ...)");
        }
    }
    CHECK(library->starts_with("(footprint \"Part\""));         // unqualified name
    CHECK(library->find("(uuid \"u\")") == std::string::npos);  // UUIDs are omitted...
    CHECK(library->find("(uuid \"p1\")") == std::string::npos);
    CHECK(library->find("(uuid \"pad1\")") == std::string::npos);
    CHECK(library->find("(uuid \"g1\")") != std::string::npos);    // ...except a group's own
    CHECK(library->find("(uuid \"pad2\")") != std::string::npos);  // and its members'
    CHECK(kicad::validate_footprint(*file).empty());

    const auto instance = kicad::serialize_footprint(*file, keep_instance);
    REQUIRE_OK(instance);
    const auto reread = kicad::parse_footprint(*instance);
    REQUIRE_OK(reread);
    auto expected = *file;
    expected.footprint().generator = "kicad_rw";  // the writer names itself when no generator is given
    CHECK(*reread == expected);
}

TEST_CASE("footprint: writer declares the current version and a generator") {
    auto file = kicad::FootprintFile("New");
    file.footprint().generator.reset();
    file.footprint().version = 20200101;
    const auto text = kicad::serialize_footprint(file);
    REQUIRE_OK(text);
    CHECK(text->find("(footprint \"New\"") != std::string::npos);
    CHECK(text->find(current_version) != std::string::npos);
    CHECK(text->find("(generator \"kicad_rw\")") != std::string::npos);
    CHECK(text->ends_with(")\n") || text->ends_with(")"));

    file.footprint().version = 20990101;
    const auto newer = kicad::serialize_footprint(file);
    REQUIRE(!newer);
    CHECK(newer.error().code == ErrorCode::UnsupportedVersion);
    CHECK_EQ(kicad::validate_footprint(file).size(), 1U);
    CHECK(kicad::serialize_footprint(file, kicad::WriteOptions{.allow_version_downgrade = true}).has_value());
}

TEST_CASE("footprint: legacy forms are converted") {
    const std::string text = R"((module "Old" (version 20200101) (layer F.Cu) (tstamp 5F0C3B1E)
        (at 0 0)
        (attr virtual smd)
        (fp_text reference REF** (at 0 -2) (layer F.SilkS) hide (effects (font (size 1 1) (thickness 0.15) bold)))
        (fp_text value Old (at 0 2) (layer F.Fab) (effects (font (size 1 1))))
        (fp_line (start 0 0) (end 1 0) (layer F.SilkS) (width 0.12))
        (fp_arc (start 0 0) (end 1 0) (angle 90) (layer F.SilkS) (width 0.1))
        (pad 1 smd rect (at 0 0) (size 1 1) (layers F.Cu) (net 1 "GND") (locked))
    ))";
    const auto file = kicad::parse_footprint(text);
    REQUIRE_OK(file);
    const auto& fp = file->footprint();
    CHECK_EQ(*fp.version, std::int64_t{20200101});
    CHECK_EQ(*fp.uuid, kicad::Uuid("5F0C3B1E"));
    // An identity legacy placement becomes an identity transform.
    REQUIRE(fp.transform.has_value());
    CHECK((fp.transform->translate == kicad::Point{0, 0}));
    CHECK((*fp.attributes == kicad::StringList{"exclude_from_pos_files", "exclude_from_bom", "smd"}));
    const auto texts = all_of<kicad::board::FootprintText>(fp.items);
    REQUIRE(texts.size() == 2U);
    CHECK(texts[0].role == kicad::board::TextRole::Reference);
    CHECK_EQ(*texts[0].attributes.hide, true);
    CHECK_EQ(*texts[0].attributes.effects->font.bold, true);
    CHECK(texts[1].role == kicad::board::TextRole::Value);
    const auto graphics = all_of<kicad::board::Graphic>(fp.items);
    REQUIRE(graphics.size() == 2U);
    CHECK_EQ(*graphics[0].stroke->width, 0.12);
    CHECK(*graphics[0].stroke->type == kicad::StrokeType::Solid);
    // Legacy arc: centre (0 0), start (1 0), 90 degrees.
    CHECK((*graphics[1].start == kicad::Point{1, 0}));
    CHECK((*graphics[1].end == kicad::Point{0, 1}));
    CHECK_EQ(graphics[1].mid->x, 0.707107);
    const auto pads = all_of<kicad::board::Pad>(fp.items);
    REQUIRE(pads.size() == 1U);
    CHECK_EQ(pads[0].net->name, std::string("GND"));  // the name, never the code
    CHECK_EQ(*pads[0].locked, true);

    const auto written = kicad::serialize_footprint(*file);
    REQUIRE_OK(written);
    CHECK(written->starts_with("(footprint \"Old\""));
    CHECK(written->find(current_version) != std::string::npos);
    CHECK(written->find("tstamp") == std::string::npos);
    CHECK(written->find("virtual") == std::string::npos);
    CHECK(kicad::serialize_footprint(*file, keep_instance).value_or("").find("(uuid \"5F0C3B1E\")") != std::string::npos);
    CHECK(written->find("(locked yes)") != std::string::npos);
    CHECK(written->find("(transform") == std::string::npos);  // board-instance data, omitted
    CHECK(kicad::parse_footprint(*written).has_value());
}

TEST_CASE("footprint: legacy placement and net references without a board") {
    // A code-only reference is valid legacy syntax, kept unresolved: there is
    // no net table to resolve it.
    const std::string zone = R"((zone (net 3) (layer "F.Cu") (polygon (pts (xy 0 0) (xy 1 0) (xy 1 1)))))";
    const auto coded = kicad::parse_footprint(footprint(zone, "20240101"));
    REQUIRE_OK(coded);
    const auto zones = all_of<kicad::board::Zone>(coded->footprint().items);
    REQUIRE(zones.size() == 1U);
    CHECK_EQ(*zones[0].net->code, std::int64_t{3});
    CHECK(zones[0].net->name.empty());
    // A library write omits it with the other net assignments; writing it as
    // board-instance data is refused, since (net 3) would now name net "3".
    const auto library = kicad::serialize_footprint(*coded);
    REQUIRE_OK(library);
    CHECK(library->find("(net") == std::string::npos);
    const auto instance = kicad::serialize_footprint(*coded, keep_instance);
    REQUIRE(!instance);
    CHECK(instance.error().code == ErrorCode::ConversionRefused);
    // In a current file (net 3) is a name.
    CHECK_EQ(all_of<kicad::board::Zone>(kicad::parse_footprint(footprint(zone))->footprint().items).at(0).net->name, std::string("3"));
    auto lenient = kicad::parse_footprint(footprint(zone, "20240101"), lenient_read);
    REQUIRE_OK(lenient);
    CHECK(lenient->diagnostics.empty());  // nothing is wrong with the input

    // A text box, whose legacy frame is unspecified, stays as read under
    // its placement: written with it, but not into a library without it.
    const std::string boxed = R"((at 5 5 90) (fp_text_box "t" (start 0 0) (end 1 1)))";
    const auto kept = kicad::parse_footprint(footprint(boxed, "20250101"));
    REQUIRE_OK(kept);
    REQUIRE(kept->footprint().unresolved_frame.has_value());
    const auto library_refused = kicad::serialize_footprint(*kept);
    REQUIRE(!library_refused);
    CHECK(library_refused.error().code == ErrorCode::ConversionRefused);
    const auto with_placement = kicad::serialize_footprint(*kept, keep_instance);
    REQUIRE_OK(with_placement);
    CHECK(with_placement->find("(at 5 5 90)") != std::string::npos);
    // An unknown zone outline record keeps the placement too: the zone stays
    // in its frame, and a library write is refused.
    const std::string odd_zone = R"((at 5 5 90) (zone (layer "F.Cu") (polygon (pts (xy 0 0) (bezier (xy 1 1))))))";
    const auto odd = kicad::parse_footprint(footprint(odd_zone, "20250101"));
    REQUIRE_OK(odd);
    CHECK(odd->footprint().transform.has_value());
    CHECK(odd->footprint().unresolved_frame.has_value());
    REQUIRE(!kicad::serialize_footprint(*odd));
    CHECK(kicad::serialize_footprint(*odd, keep_instance).has_value());

    // A non-identity placement converts as a board footprint does.
    const std::string text = R"((fp_text user "t" (at 1 0 90) (layer "F.Fab") (effects (font (size 1 1)))))";
    const auto placed = kicad::parse_footprint(footprint("(at 5 5 90) " + text, "20250101"));
    REQUIRE_OK(placed);
    CHECK((placed->footprint().transform->translate == kicad::Point{5, 5}));
    const auto texts = all_of<kicad::board::FootprintText>(placed->footprint().items);
    REQUIRE(texts.size() == 1U);
    CHECK_EQ(*texts[0].attributes.at->angle, 0.0);  // absolute 90 relative to a 90 footprint
    // From 20260616 the children are already footprint-relative, whichever
    // placement form is used.
    const auto current = kicad::parse_footprint(footprint("(at 5 5 90) " + text, "20260616"));
    REQUIRE_OK(current);
    CHECK_EQ(current->footprint().transform->rotate, 90.0);
    CHECK_EQ(*all_of<kicad::board::FootprintText>(current->footprint().items).at(0).attributes.at->angle, 90.0);
    // Before it, a transform is read as the equivalent legacy placement.
    const auto recovered = kicad::parse_footprint(footprint("(transform (translate 5 5) (rotate 90) (scale 1 1)) " + text, "20250101"));
    REQUIRE_OK(recovered);
    CHECK_EQ(*all_of<kicad::board::FootprintText>(recovered->footprint().items).at(0).attributes.at->angle, 0.0);

    expect_error(footprint("(at 0 0) (transform (translate 0 0) (rotate 0) (scale 1 1))"), ErrorCode::DuplicateEntry, "not both");
}

TEST_CASE("footprint: reader rejects malformed documents") {
    expect_error("(kicad_pcb (version 20260206))", ErrorCode::InvalidValue, "(footprint ...)");
    expect_error(footprint("", "20990101"), ErrorCode::UnsupportedVersion, "newer");
    expect_error(footprint("(pad \"1\" smd)"), ErrorCode::MissingRequiredField, "pad shape");
    expect_error(footprint("(pad \"1\" surface rect)"), ErrorCode::InvalidValue, "surface");
    expect_error(footprint("(pad \"1\" smd round-rect)"), ErrorCode::InvalidValue, "round-rect");
    expect_error(footprint("(pad \"1\" smd rect (at 0 x))"), ErrorCode::TypeMismatch, "number");
    expect_error(footprint("(pad \"1\" smd rect (property pad_prop_magic))"), ErrorCode::InvalidValue, "pad_prop_magic");
    expect_error(footprint("(locked maybe)"), ErrorCode::InvalidValue, "boolean");
    expect_error(footprint("(fp_line (start 0 0) (layer \"F.Cu\"))"), ErrorCode::MissingRequiredField, "end");
    expect_error(footprint("(fp_line (start 0 0) (end 1 1)"), ErrorCode::InvalidSyntax, "");
    expect_error(footprint("(descr \"unterminated)"), ErrorCode::InvalidSyntax, "");
    expect_error(footprint("(tags a|b)"), ErrorCode::InvalidDimensions, "found 3");  // a | b
    expect_error(footprint("(jumper_pad_groups (1 2))"), ErrorCode::TypeMismatch, "must be quoted");
    expect_error(footprint("(jumper_pad_groups (\"1\" 2))"), ErrorCode::TypeMismatch, "must be quoted");
    expect_error(footprint("(embedded_fonts)"), ErrorCode::InvalidDimensions, "found 0");
    expect_error(footprint("(variant (name \"v\") (dnp))"), ErrorCode::InvalidDimensions, "found 0");
    expect_error(footprint("(pad \"1\" thru_hole circle (front_post_machining drill))"), ErrorCode::InvalidValue, "drill");
    expect_error(footprint("(pad \"1\" smd rect (thermal_width 1) (thermal_bridge_width 2))"), ErrorCode::DuplicateEntry, "different values");
    expect_error(footprint("(model \"m\" (at (xyz 0 0 0)) (offset (xyz 1 0 0)))"), ErrorCode::DuplicateEntry, "different values");
    // Agreeing duplicates are accepted (judged in millimetres for models).
    CHECK(kicad::parse_footprint(footprint("(pad \"1\" smd rect (thermal_width 1) (thermal_bridge_width 1))")));
    CHECK(kicad::parse_footprint(footprint("(model \"m\" (at (xyz 0.1 0 0)) (offset (xyz 2.54 0 0)))")));
    // Exactly: values that differ in any decimal place conflict.
    expect_error(footprint("(model \"m\" (at (xyz 0.1 0 0)) (offset (xyz 2.5400000001 0 0)))"), ErrorCode::DuplicateEntry, "different values");
    // The converted offset is the double nearest the exact product.
    const auto inches = kicad::parse_footprint(footprint("(model \"m\" (at (xyz 0.1 1e-1 -.3)))"));
    REQUIRE_OK(inches);
    CHECK((*all_of<kicad::board::Model3D>(inches->footprint().items).at(0).offset == kicad::board::Vector3{2.54, 2.54, -7.62}));
    expect_error(footprint("(descr (\"headless\"))"), ErrorCode::InvalidSyntax, "head atom");
    expect_error(footprint("(model \"m\" (offset (xyz 0 0)))"), ErrorCode::InvalidDimensions, "3");
    expect_error(footprint("(variant (dnp yes))"), ErrorCode::MissingRequiredField, "(name ...)");
    expect_error(footprint("(component_classes \"Analog\")"), ErrorCode::InvalidValue, "(class ...)");
    expect_error(footprint("(version 20260206)"), ErrorCode::DuplicateEntry, "once");
    expect_error(footprint("") + "\n(footprint \"Y\" (version 20260206))", ErrorCode::InvalidSyntax, "exactly one");

    // Leniently, an invalid child is kept verbatim and reported.
    const auto lenient = kicad::parse_footprint(footprint("(pad \"1\" smd round-rect) (height x)"), lenient_read);
    REQUIRE_OK(lenient);
    CHECK_EQ(lenient->diagnostics.size(), 2U);
    CHECK_EQ(raw_lists(lenient->value.footprint().items, "pad").size(), 1U);
    CHECK_EQ(raw_lists(lenient->value.footprint().items, "height").size(), 1U);
}

TEST_CASE("footprint: a missing version means 20201115") {
    const auto file = kicad::parse_footprint(R"((footprint "Old" (layer F.Cu) (tags a|b)
        (fp_line (start 0 0) (end 1 0) (layer F.SilkS) (width 0.1))))");
    REQUIRE_OK(file);
    CHECK(!file->footprint().version);                      // absent stays absent in the model
    CHECK_EQ(*file->footprint().tags, std::string("a|b"));  // '|' is an atom character before 20240706
    const auto lines = all_of<kicad::board::Graphic>(file->footprint().items);
    REQUIRE(lines.size() == 1U);
    CHECK_EQ(*lines[0].stroke->width, 0.1);  // legacy width, before 20211229
    const auto text = kicad::serialize_footprint(*file);
    REQUIRE_OK(text);
    CHECK(text->find(current_version) != std::string::npos);
    CHECK(text->find("(tags \"a|b\")") != std::string::npos);
}

TEST_CASE("footprint: die_delay is a length before 20250927") {
    const std::string pad = R"((pad "1" smd rect (die_delay 3)))";
    const auto old = kicad::parse_footprint(footprint(pad, "20250101"));
    REQUIRE_OK(old);
    const auto pads = all_of<kicad::board::Pad>(old->footprint().items);
    REQUIRE(pads.size() == 1U);
    CHECK(!pads[0].die_delay);
    CHECK_EQ(*pads[0].legacy_die_delay_length, 3.0);
    // There is no current representation of a length, even leniently.
    const auto refused = kicad::serialize_footprint(*old, kicad::WriteOptions{.validation = kicad::Validation::Lenient});
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::ConversionRefused);
    CHECK_EQ(kicad::validate_footprint(*old).size(), 1U);

    const auto current = kicad::parse_footprint(footprint(pad, "20250927"));
    REQUIRE_OK(current);
    CHECK_EQ(*all_of<kicad::board::Pad>(current->footprint().items).at(0).die_delay, 3.0);
}

TEST_CASE("footprint: cached fills map arc records too") {
    const auto file = kicad::parse_footprint(footprint(R"((at 5 5 90) (zone (layer "F.Cu")
        (polygon (pts (xy 6 5) (xy 5 6) (xy 4 5)))
        (filled_polygon (layer "F.Cu") (pts (xy 6 5) (arc (start 6 5) (mid 5 6) (end 4 5))))))",
                                                       "20250101"));
    REQUIRE_OK(file);
    CHECK(!file->footprint().unresolved_frame);
    const auto zone = all_of<kicad::board::Zone>(file->footprint().items).at(0);
    CHECK((std::get<kicad::PathArc>(zone.filled_polygons.at(0).pts.at(1)) == kicad::PathArc{{0, -1}, {1, 0}, {0, 1}}));
    const auto text = kicad::serialize_footprint(*file, keep_instance);
    REQUIRE_OK(text);
    CHECK(test::flat(*text).find("(arc (start 6 5) (mid 5 6) (end 4 5))") != std::string::npos);
}

TEST_CASE("footprint: typed 3D bodies are read and refused on output") {
    for (const std::string type : {"extruded", "future_body"}) {
        const auto file = kicad::parse_footprint(footprint("(model (type " + type + ") (hide no) (offset (xyz 0 0 0)))", "20261018"));
        REQUIRE_OK(file);
        CHECK(all_of<kicad::board::Model3D>(file->footprint().items).empty());
        if (type == "extruded") {
            const auto body = all_of<kicad::board::ExtrudedBody>(file->footprint().items).at(0);
            CHECK(!*body.hide);
            CHECK((*body.offset == kicad::board::Vector3{0, 0, 0}));
        } else {
            CHECK_EQ(raw_lists(file->footprint().items, "model").size(), 1U);  // an unknown type is kept
        }
        auto options = keep_instance;
        options.allow_version_downgrade = true;
        const auto written = kicad::serialize_footprint(*file, options);
        REQUIRE(!written);
        CHECK(written.error().code == ErrorCode::ConversionRefused);
    }
}

TEST_CASE("footprint: images use the footprint's effective version") {
    // 37.8 px/cm: corrected PPI 96, legacy PPI 94.
    const std::string png = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAACXBIWXMAAA7EAAAOxAGVKw4bAAAADElEQVR4nGP4z8AAAAMBAQDJ/pLvAAAAAElFTkSuQmCC";
    const std::string image = "(image (at 0 0) (layer \"F.Fab\") (scale 2) (data |" + png + "|))";
    const auto newer = kicad::parse_footprint(footprint(image, "20260623"));
    REQUIRE_OK(newer);
    auto options = keep_instance;
    options.allow_version_downgrade = true;
    const auto text = kicad::serialize_footprint(*newer, options);
    REQUIRE_OK(text);
    CHECK(text->find("(scale 1.9583333333333333)") != std::string::npos);  // 2 x 94 / 96, shortest round trip
    // A board footprint whose own version is newer than the board's.
    const auto b = kicad::parse_board("(kicad_pcb (version 20260206) (footprint \"L:F\" (version 20260623) " + image + "))");
    REQUIRE_OK(b);
    const auto out = kicad::serialize_board(*b, kicad::WriteOptions{.allow_version_downgrade = true});
    REQUIRE_OK(out);
    CHECK(out->find("(scale 1.9583333333333333)") != std::string::npos);
}

TEST_CASE("footprint: legacy model offsets are inches") {
    const auto file = kicad::parse_footprint(footprint(R"((model "m.wrl" (at (xyz 1 0 -0.5)) (hide)))"));
    REQUIRE_OK(file);
    const auto models = all_of<kicad::board::Model3D>(file->footprint().items);
    REQUIRE(models.size() == 1U);
    CHECK((*models[0].offset == kicad::board::Vector3{25.4, 0, -12.7}));
    CHECK_EQ(*models[0].hide, true);
    CHECK(!models[0].scale);
    const auto text = kicad::serialize_footprint(*file);
    REQUIRE_OK(text);
    CHECK(test::flat(*text).find("(offset (xyz 25.4 0 -12.7))") != std::string::npos);
    CHECK(text->find("(at ") == std::string::npos);
}

TEST_CASE("footprint: hide inside effects moves to the text") {
    const auto file = kicad::parse_footprint(footprint(R"(
        (fp_text reference "R1" (at 0 0) (layer "F.SilkS") (effects (font (size 1 1)) hide))
        (fp_text value "1k" (at 0 0) (layer "F.Fab") (hide yes) (effects (font (size 1 1)) (hide yes))))"));
    REQUIRE_OK(file);
    const auto texts = all_of<kicad::board::FootprintText>(file->footprint().items);
    REQUIRE(texts.size() == 2U);
    CHECK_EQ(*texts[0].attributes.hide, true);
    CHECK_EQ(*texts[1].attributes.hide, true);  // agreeing duplicates are fine
    const auto text = kicad::serialize_footprint(*file);
    REQUIRE_OK(text);
    CHECK(test::flat(*text).find("(effects (font (size 1 1)))") != std::string::npos);
    CHECK(text->find("(hide yes)") != std::string::npos);

    // Contradictory duplicates: strict reading refuses them; leniently the
    // later one in the file wins.
    const std::string later_effects = R"((fp_text value "1k" (layer "F.Fab") (hide no) (effects (font (size 1 1)) (hide yes))))";
    const std::string later_sibling = R"((fp_text value "1k" (layer "F.Fab") (effects (font (size 1 1)) (hide yes)) (hide no)))";
    expect_error(footprint(later_effects), ErrorCode::DuplicateEntry, "different values");
    const auto first = kicad::parse_footprint(footprint(later_effects), lenient_read);
    REQUIRE_OK(first);
    CHECK_EQ(first->diagnostics.size(), 1U);
    CHECK_EQ(*all_of<kicad::board::FootprintText>(first->value.footprint().items).at(0).attributes.hide, true);
    const auto second = kicad::parse_footprint(footprint(later_sibling), lenient_read);
    REQUIRE_OK(second);
    CHECK_EQ(*all_of<kicad::board::FootprintText>(second->value.footprint().items).at(0).attributes.hide, false);
}

TEST_CASE("footprint: legacy spellings given twice - the later one wins") {
    expect_error(footprint("(pad \"1\" smd rect (thermal_width 1) (thermal_bridge_width 2))"), ErrorCode::DuplicateEntry, "legacy spelling");
    auto lenient = kicad::parse_footprint(footprint("(pad \"1\" smd rect (thermal_bridge_width 2) (thermal_width 1))"), lenient_read);
    REQUIRE_OK(lenient);
    CHECK_EQ(lenient->diagnostics.size(), 1U);
    CHECK_EQ(*all_of<kicad::board::Pad>(lenient->value.footprint().items).at(0).thermal_bridge_width, 1.0);

    lenient = kicad::parse_footprint(footprint("(model \"m\" (offset (xyz 1 2 3)) (at (xyz 1 0 0)))"), lenient_read);
    REQUIRE_OK(lenient);
    CHECK((*all_of<kicad::board::Model3D>(lenient->value.footprint().items).at(0).offset == kicad::board::Vector3{25.4, 0, 0}));
    lenient = kicad::parse_footprint(footprint("(model \"m\" (at (xyz 1 0 0)) (offset (xyz 1 2 3)))"), lenient_read);
    REQUIRE_OK(lenient);
    CHECK((*all_of<kicad::board::Model3D>(lenient->value.footprint().items).at(0).offset == kicad::board::Vector3{1, 2, 3}));
}

TEST_CASE("footprint: zone_connect values") {
    const auto file = kicad::parse_footprint(footprint(R"((zone_connect -1) (pad "1" smd rect (zone_connect 3)))"));
    REQUIRE_OK(file);
    CHECK_EQ(*file->footprint().zone_connect, std::int64_t{-1});
    const auto text = kicad::serialize_footprint(*file);
    REQUIRE_OK(text);
    CHECK(text->find("(zone_connect -1)") == std::string::npos);  // inherited: not written
    CHECK(text->find("(zone_connect 3)") != std::string::npos);

    expect_error(footprint("(zone_connect 4)"), ErrorCode::OutOfRange, "zone_connect 4");
    expect_error(footprint("(pad \"1\" smd rect (zone_connect -2))"), ErrorCode::OutOfRange, "zone_connect -2");
    // Leniently another integer is kept verbatim, and strict writing refuses it.
    const auto lenient = kicad::parse_footprint(footprint("(zone_connect 7)"), lenient_read);
    REQUIRE_OK(lenient);
    CHECK(!lenient->value.footprint().zone_connect);
    REQUIRE(!kicad::serialize_footprint(lenient->value));
}

TEST_CASE("footprint: versions") {
    // Unversioned: before every date gate, so a centre/start/angle arc is legacy.
    const auto old = kicad::parse_footprint(R"((module "Old" (layer F.Cu)
        (fp_arc (start 0 0) (end 1 0) (angle 90) (layer F.SilkS) (width 0.1))))");
    REQUIRE_OK(old);
    CHECK((*all_of<kicad::board::Graphic>(old->footprint().items).at(0).end == kicad::Point{0, 1}));

    // The transform milestone is read, but writing it is a downgrade.
    const auto newer =
        kicad::parse_footprint(footprint(R"((transform (translate 1 2) (rotate 90) (scale 1 1)) (fp_text user "t" (at 0 0 30) (layer "F.Fab")))", "20260616"));
    REQUIRE_OK(newer);
    const auto refused = kicad::serialize_footprint(*newer);
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::UnsupportedVersion);
    auto options = keep_instance;
    options.allow_version_downgrade = true;
    const auto text = kicad::serialize_footprint(*newer, options);
    REQUIRE_OK(text);
    CHECK(text->find("(version 20260206)") != std::string::npos);
    CHECK(text->find("(at 1 2 90)") != std::string::npos);
    CHECK(text->find("(at 0 0 120)") != std::string::npos);
    expect_error(footprint("", "20261019"), ErrorCode::UnsupportedVersion, "20261018");
    // A group in the unversioned baseline, before groups began, is still
    // accepted with `id` as its identity.
    const auto early = kicad::parse_footprint(R"((footprint "X" (group "g" (id "1") (members))))");
    REQUIRE_OK(early);
    CHECK_EQ(*all_of<kicad::Group>(early->footprint().items).at(0).uuid, kicad::Uuid("1"));

    // The item name cannot contain a colon after the library separator.
    auto colon = kicad::FootprintFile("Lib:Bad:Name");
    const auto bad = kicad::serialize_footprint(colon, kicad::WriteOptions{.validation = kicad::Validation::Lenient});
    REQUIRE(!bad);
    CHECK(bad.error().code == ErrorCode::InvalidValue);
}

TEST_CASE("footprint: board footprints share the new members") {
    const auto board = kicad::parse_board(R"((kicad_pcb (version 20260206)
        (footprint "Lib:J" (layer "F.Cu") (transform (translate 0 0) (rotate 0) (scale 1 1))
            (duplicate_pad_numbers_are_jumpers yes) (jumper_pad_groups ("1" "2"))
            (pad "1" smd rect (at 0 0) (size 1 1) (layers "F.Cu") (property pad_prop_testpoint)))))");
    REQUIRE_OK(board);
    const auto fps = all_of<kicad::board::Footprint>(board->items());
    REQUIRE(fps.size() == 1U);
    CHECK(((*fps[0].jumper_pad_groups)[0] == kicad::StringList{"1", "2"}));
    const auto text = kicad::serialize_board(*board);
    REQUIRE_OK(text);
    CHECK(test::flat(*text).find("(jumper_pad_groups (\"1\" \"2\"))") != std::string::npos);
}

TEST_CASE("footprint: files") {
    const auto dir = std::filesystem::temp_directory_path() / "kicad_rw_footprint_test";
    std::filesystem::create_directories(dir);
    const auto path = dir / "Part.kicad_mod";
    std::filesystem::remove(path);

    auto file = kicad::FootprintFile("Part");
    REQUIRE_OK(kicad::write_footprint(path, file));
    const auto read = kicad::read_footprint(path);
    REQUIRE_OK(read);
    CHECK(*read == file);

    const auto wrong = kicad::read_footprint(dir / "Part.kicad_pcb");
    REQUIRE(!wrong);
    CHECK(wrong.error().code == ErrorCode::InvalidFileName);

    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << "(footprint \"Part\" (version 20990101))\n";
    }
    const auto refused = kicad::write_footprint(path, file);
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::UnsupportedVersion);
    CHECK(kicad::write_footprint(path, file, kicad::WriteOptions{.allow_version_downgrade = true}).has_value());
    std::filesystem::remove_all(dir);
}
