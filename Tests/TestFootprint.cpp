/// @file
/// Reading, writing and validating .kicad_mod footprint-library files.
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <variant>

#include "Detail/Shapes.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Board/FootprintText.hpp"
#include "QiCad/Board/FootprintVariant.hpp"
#include "QiCad/Board/Model3D.hpp"
#include "QiCad/Board/PadItem.hpp"
#include "QiCad/Board/ShapeItem.hpp"
#include "QiCad/Board/TextItem.hpp"
#include "QiCad/Board/ZoneItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/EmbeddedFiles.hpp"
#include "QiCad/Footprint.hpp"
#include "QiCad/FootprintPadIterator.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Unrecognized.hpp"
#include "TestFramework.hpp"

namespace {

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

    /// A minimal footprint around `body`, at `version`.
    std::string footprint(const std::string& body, const std::string& version = "20260206") {
        return "(footprint \"X\" (version " + version + ") (layer \"F.Cu\")\n" + body + "\n)";
    }

    void expectError(const std::string& text, ErrorCode code, const std::string& fragment) {
        const auto result = qicad::Footprint::parse(text);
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

    const qicad::WriteOptions keepInstance{.keepBoardInstanceData = true};
    const qicad::ReadOptions lenientRead{.validation = qicad::Validation::Lenient};
    const std::string currentVersion = "(version " + std::to_string(qicad::board::footprintVersions::current) + ")";

}  // namespace

TEST_CASE("footprint: full fixture parses with typed values") {
    const auto file = qicad::Footprint::parse(fixture("full.kicad_mod"));
    REQUIRE_OK(file);
    REQUIRE(file->leadingComments().size() == 1U);
    REQUIRE(file->trailingComments().size() == 1U);
    const auto& footprint = *file;
    CHECK_EQ(footprint.libraryId(), std::string("SOIC-8_Test"));
    CHECK_EQ(*footprint.version(), std::int64_t{20260206});
    CHECK_EQ(footprint.generator()->name, std::string("pcbnew"));
    CHECK_EQ(*footprint.description(), std::string("SOIC, 8 pins, \"test\" footprint"));
    CHECK((footprint.attributes() == qicad::StringList{"smd", "exclude_from_bom"}));
    CHECK((footprint.privateLayers() == qicad::StringList{"User.1"}));
    CHECK((footprint.netTiePadGroups() == qicad::StringList{"1,2"}));
    CHECK_EQ(*footprint.duplicatePadNumbersAreJumpers(), false);
    REQUIRE(!footprint.jumperPadGroups().empty());
    REQUIRE(footprint.jumperPadGroups().size() == 2U);
    CHECK(((footprint.jumperPadGroups())[0] == qicad::StringList{"3", "4"}));
    CHECK(((footprint.jumperPadGroups())[1] == qicad::StringList{"A", "B"}));
    CHECK_EQ(*footprint.solderMaskMargin(), 0.05);
    CHECK_EQ(*footprint.solderPasteMargin(), -0.02);
    CHECK_EQ(*footprint.solderPasteMarginRatio(), -0.1);
    CHECK_EQ(*footprint.clearance(), 0.2);
    CHECK_EQ(*footprint.zoneConnect(), std::int64_t{1});
    CHECK((footprint.componentClasses() == qicad::StringList{"Analog", "Power"}));
    CHECK_EQ(*footprint.embeddedFonts(), false);
    CHECK((footprint.stackup() == qicad::StringList{"F.Cu", "B.Cu"}));
    REQUIRE(!footprint.units().empty() && footprint.units().size() == 2U);
    CHECK_EQ((footprint.units())[1].name, std::string("B"));
    CHECK(((footprint.units())[1].pins == qicad::StringList{"5", "6", "7"}));

    const auto props = all_of<qicad::board::FootprintProperty>(footprint.items());
    REQUIRE(props.size() == 3U);
    CHECK_EQ(props[0].attributes.text.text, std::string("REF**"));
    CHECK_EQ(*props[1].attributes.unlocked, true);
    CHECK_EQ(*props[2].attributes.text.hidden, true);
    const auto texts = all_of<qicad::board::FootprintText>(footprint.items());
    REQUIRE(texts.size() == 1U);
    CHECK_EQ(texts[0].position.angle, qicad::Angled::degrees(90.0));
    CHECK_EQ(texts[0].attributes.text.font.color->b(), std::int64_t{30});
    CHECK_EQ(*texts[0].attributes.text.hidden, true);  // read from inside effects
    CHECK(texts[0].attributes.effectsExtra.empty());

    const auto graphics = all_of<qicad::board::ShapeItem>(footprint.items());
    REQUIRE(graphics.size() == 6U);
    CHECK_EQ(qicad::get<qicad::geo::RoundBox2d>(graphics[1].shape).radius, 0.1);
    CHECK(graphics[2].fill->type == qicad::board::FillType::Solid);
    CHECK_EQ(qicad::detail::arcPoints(qicad::get<qicad::geo::Arc2d>(graphics[3].shape)).mid.y(), -1.45);
    CHECK(qicad::holdsAlternative<qicad::geo::Bezier2d>(graphics[5].shape));

    const auto pads = all_of<qicad::board::PadItem>(footprint.items());
    REQUIRE(pads.size() == 4U);
    CHECK(pads[0].shape == qicad::board::PadShape::RoundRectangle);
    CHECK(pads[0].chamfer->topLeft && pads[0].chamfer->bottomLeft && !pads[0].chamfer->topRight);
    CHECK_EQ(*pads[0].pinFunction, std::string("IN"));
    CHECK_EQ(pads[1].net->name, std::string("GND"));
    CHECK(pads[1].shape == qicad::board::PadShape::Trapezoid);
    CHECK((*pads[1].rectangleDelta == qicad::Point2d{0.1, 0}));
    CHECK_EQ(*pads[1].dieDelay, 12.5);
    CHECK(!pads[1]._legacy.dieDelayLength);
    CHECK(pads[2].type == qicad::board::PadType::ThroughHole);
    CHECK(*pads[2].property == qicad::board::PadProperty::Heatsink);
    CHECK_EQ(pads[2].extra.size(), 1U);  // an unknown member, kept verbatim
    CHECK_EQ(*pads[2].zoneConnect, std::int64_t{2});
    CHECK((pads[2].zoneLayerConnections == qicad::StringList{"F.Cu", "In1.Cu"}));
    CHECK_EQ(*pads[2].thermalBridgeWidth, 0.5);  // legacy thermal_width spelling
    CHECK_EQ(*pads[2].thermalBridgeAngle, qicad::Angled::degrees(45.0));
    CHECK_EQ(*pads[2].backdrill->size, 1.0);
    CHECK_EQ(*pads[2].backdrill->endLayer, std::string("In2.Cu"));
    CHECK(pads[2].frontPostMachining->kind == qicad::board::PostMachiningKind::Countersink);
    CHECK_EQ(*pads[2].frontPostMachining->angle, qicad::Angled::degrees(90.0));
    CHECK(!pads[2].frontPostMachining->depth);
    CHECK_EQ(pads[2].drill->offset->y(), 0.1);
    CHECK(pads[3].type == qicad::board::PadType::NonPlatedThroughHole);
    CHECK(pads[3].drill->oval);
    CHECK_EQ(pads[3].number, std::string(""));

    CHECK_EQ(all_of<qicad::board::ZoneItem>(footprint.items()).size(), 1U);
    CHECK_EQ(all_of<qicad::GroupItem>(footprint.items()).size(), 1U);
    const auto models = all_of<qicad::board::Model3D>(footprint.items());
    REQUIRE(models.size() == 1U);
    CHECK_EQ(*models[0].hide, false);
    CHECK_EQ(*models[0].opacity, 0.8);
    CHECK((*models[0].rotate == qicad::Vector3d{0, 0, -90}));
    const auto variants = all_of<qicad::board::FootprintVariant>(footprint.items());
    REQUIRE(variants.size() == 1U);
    CHECK_EQ(variants[0].name, std::string("Lite"));
    CHECK_EQ(*variants[0].dnp, true);
    CHECK(!variants[0].excludeFromPositionFiles);
    REQUIRE(variants[0].fields.size() == 1U);
    CHECK_EQ(variants[0].fields[0].value, std::string("SOIC-8_Lite"));

    const auto box = all_of<qicad::board::TextBoxItem>(footprint.items()).at(0);
    CHECK_EQ(box.text.text, std::string("box"));
    CHECK((*box.end == qicad::Point2d{1, 1}));
    CHECK_EQ(box.layer(), std::string("Cmts.User"));
    REQUIRE(!footprint.embeddedFiles().empty() && footprint.embeddedFiles().size() == 1U);
    const auto& model = qicad::get<qicad::EmbeddedFile>(footprint.embeddedFiles().at(0));
    CHECK_EQ(model.name, std::string("x.step"));
    CHECK(model.type == qicad::EmbeddedFileType::Model);
    CHECK((*model.data == qicad::StringList{"KLUv/QBY"}));
    CHECK_EQ(rawLists(footprint.items(), "future_extension").size(), 1U);
}

TEST_CASE("footprint: lossless round trip") {
    const auto file = qicad::Footprint::parse(fixture("full.kicad_mod"));
    REQUIRE_OK(file);
    const auto text = file->serialize(keepInstance);
    REQUIRE_OK(text);
    CHECK(text->starts_with("# Hand-written"));
    CHECK(text->find(currentVersion) != std::string::npos);
    CHECK(test::flat(*text).find("(jumper_pad_groups (\"3\" \"4\") (\"A\" \"B\"))") != std::string::npos);
    CHECK(text->find("(property pad_prop_heatsink)") != std::string::npos);
    CHECK(text->find("(thermal_bridge_width 0.5)") != std::string::npos);
    CHECK(text->find("thermal_width") == std::string::npos);
    CHECK(test::flat(*text).find("(front_post_machining countersink (size 2) (angle 90))") != std::string::npos);
    CHECK(text->find("(data | KLUv/QBY |)") != std::string::npos);
    const auto reread = qicad::Footprint::parse(*text);
    REQUIRE_OK(reread);
    CHECK(*reread == *file);
    // Writing is stable.
    CHECK(reread->serialize(keepInstance).value_or("") == *text);
    CHECK(file->validate().empty());
}

TEST_CASE("footprint: library writing omits board-instance data") {
    const std::string text = R"((footprint "Lib:Part" (version 20260206) (layer "F.Cu")
        (uuid "u") (placed yes) (path "/abc") (sheetname "/") (sheetfile "a.kicad_sch")
        (transform (translate 10 20) (rotate 90) (scale 1 1))
        (property "Reference" "U1" (at 0 0) (layer "F.SilkS") (uuid "p1") (effects (font (size 1 1))))
        (pad "1" smd rect (at 0 0) (size 1 1) (layers "F.Cu") (net "GND") (pinfunction "A") (pintype "passive")
            (uuid "pad1"))
        (pad "2" smd rect (at 1 0) (size 1 1) (layers "F.Cu") (uuid "pad2"))
        (group "g" (uuid "g1") (members "pad2"))
        (zone (net "GND") (layer "F.Cu") (polygon (pts (xy 0 0) (xy 1 0) (xy 1 1))))
        (fp_line (start 0 0) (end 1 0) (stroke (width 0.1) (type solid)) (layer "F.Cu") (net "GND"))))";
    const auto file = qicad::Footprint::parse(text);
    REQUIRE_OK(file);
    // A footprint file has no placement: the members that place a footprint on
    // a board are dropped, with a diagnostic when reading leniently.
    const auto noted = qicad::Footprint::parse(text, lenientRead);
    REQUIRE_OK(noted);
    REQUIRE(noted->diagnostics.size() == 1U);
    CHECK(noted->diagnostics[0].message.find("(uuid, placement, placed, path, sheetname, sheetfile)") != std::string::npos);

    const auto library = file->serialize();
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
    CHECK(file->validate().empty());

    const auto instance = file->serialize(keepInstance);
    REQUIRE_OK(instance);
    const auto reread = qicad::Footprint::parse(*instance);
    REQUIRE_OK(reread);
    qicad::Footprint expected{*file};
    REQUIRE_OK(expected.transaction(
        "Edit", [&](auto& m) { m.setGenerator(qicad::Generator::currentLibQiCad); }));  // the writer names itself when no generator is given
    CHECK(*reread == expected);
}

TEST_CASE("footprint: writer declares the current version and a generator") {
    auto file = qicad::Footprint("New");
    REQUIRE_OK(file.transaction("Edit", [&](auto& m) { m.setGenerator(std::nullopt); }));
    REQUIRE_OK(file.transaction("Edit", [&](auto& m) { m.setVersion(20200101); }));
    const auto text = file.serialize();
    REQUIRE_OK(text);
    CHECK(text->find("(footprint \"New\"") != std::string::npos);
    CHECK(text->find(currentVersion) != std::string::npos);
    CHECK(text->find("(generator \"qicad\")") != std::string::npos);
    CHECK(text->ends_with(")\n") || text->ends_with(")"));

    REQUIRE_OK(file.transaction("Edit", [&](auto& m) { m.setVersion(20990101); }));
    const auto newer = file.serialize();
    REQUIRE(!newer);
    CHECK(newer.error().code == ErrorCode::UnsupportedVersion);
    CHECK_EQ(file.validate().size(), 1U);
    CHECK(file.serialize(qicad::WriteOptions{.allowVersionDowngrade = true}).has_value());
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
    const auto file = qicad::Footprint::parse(text);
    REQUIRE_OK(file);
    const auto& footprint = *file;
    CHECK_EQ(*footprint.version(), std::int64_t{20200101});
    // Its board identity (the tstamp) and its identity placement are dropped.
    CHECK((footprint.attributes() == qicad::StringList{"exclude_from_pos_files", "exclude_from_bom", "smd"}));
    const auto texts = all_of<qicad::board::FootprintText>(footprint.items());
    REQUIRE(texts.size() == 2U);
    CHECK(texts[0].role == qicad::board::TextRole::Reference);
    CHECK_EQ(*texts[0].attributes.text.hidden, true);
    CHECK_EQ(*texts[0].attributes.text.font.bold, true);
    CHECK(texts[1].role == qicad::board::TextRole::Value);
    const auto graphics = all_of<qicad::board::ShapeItem>(footprint.items());
    REQUIRE(graphics.size() == 2U);
    CHECK_EQ(*graphics[0].stroke->width, 0.12);
    CHECK(*graphics[0].stroke->type == qicad::StrokeType::Solid);
    // Legacy arc: centre (0 0), start (1 0), 90 degrees.
    const auto arc = qicad::detail::arcPoints(qicad::get<qicad::geo::Arc2d>(graphics[1].shape));
    CHECK((arc.start == qicad::Point2d{1, 0}));
    CHECK((arc.end == qicad::Point2d{0, 1}));
    CHECK(std::abs(arc.mid.x() - 0.707107) < 1e-9);
    const auto pads = all_of<qicad::board::PadItem>(footprint.items());
    REQUIRE(pads.size() == 1U);
    CHECK_EQ(pads[0].net->name, std::string("GND"));  // the name, never the code
    CHECK_EQ(pads[0].locked(), true);

    const auto written = file->serialize();
    REQUIRE_OK(written);
    CHECK(written->starts_with("(footprint \"Old\""));
    CHECK(written->find(currentVersion) != std::string::npos);
    CHECK(written->find("tstamp") == std::string::npos);
    CHECK(written->find("virtual") == std::string::npos);
    CHECK(file->serialize(keepInstance).value_or("").find("5F0C3B1E") == std::string::npos);  // dropped on read
    CHECK(written->find("(locked yes)") != std::string::npos);
    CHECK(written->find("(transform") == std::string::npos);  // board-instance data, omitted
    CHECK(qicad::Footprint::parse(*written).has_value());
}

TEST_CASE("footprint: legacy placement and net references without a board") {
    // A code-only reference is valid legacy syntax, but there is no net table
    // to resolve it, and a footprint file's net assignments are board-instance
    // data: it is dropped.
    const std::string zone = R"((zone (net 3) (layer "F.Cu") (polygon (pts (xy 0 0) (xy 1 0) (xy 1 1)))))";
    const auto coded = qicad::Footprint::parse(footprint(zone, "20240101"));
    REQUIRE_OK(coded);
    const auto zones = all_of<qicad::board::ZoneItem>(coded->items());
    REQUIRE(zones.size() == 1U);
    CHECK(!zones[0].net);
    const auto instance = coded->serialize(keepInstance);
    REQUIRE_OK(instance);
    CHECK(instance->find("(net") == std::string::npos);
    // In a current file (net 3) is a name.
    CHECK_EQ(all_of<qicad::board::ZoneItem>(qicad::Footprint::parse(footprint(zone))->items()).at(0).net->name, std::string("3"));
    auto lenient = qicad::Footprint::parse(footprint(zone, "20240101"), lenientRead);
    REQUIRE_OK(lenient);
    CHECK(lenient->diagnostics.empty());  // nothing is wrong with the input

    // A text box, whose legacy frame is unspecified, cannot be mapped into the
    // footprint's own frame, and a footprint file has no placement to keep it
    // under: such a file is refused, in either mode.
    const std::string boxed = R"((at 5 5 90) (fp_text_box "t" (start 0 0) (end 1 1)))";
    expectError(footprint(boxed, "20250101"), ErrorCode::ConversionRefused, "legacy frame");
    const auto boxedLenient = qicad::Footprint::parse(footprint(boxed, "20250101"), lenientRead);
    REQUIRE(!boxedLenient);
    CHECK(boxedLenient.error().code == ErrorCode::ConversionRefused);
    // A zone's unknown outline record is dropped, so it does not stop the zone
    // being mapped.
    const std::string oddZone = R"((at 5 5 90) (zone (layer "F.Cu") (polygon (pts (xy 0 0) (bezier (xy 1 1))))))";
    REQUIRE_OK(qicad::Footprint::parse(footprint(oddZone, "20250101")));
    // Under an identity placement the frames coincide, so both are read.
    REQUIRE_OK(qicad::Footprint::parse(footprint(R"((at 0 0) (fp_text_box "t" (start 0 0) (end 1 1)))", "20250101")));

    // A non-identity placement converts as a board footprint does.
    const std::string text = R"((fp_text user "t" (at 1 0 90) (layer "F.Fab") (effects (font (size 1 1)))))";
    const auto placed = qicad::Footprint::parse(footprint("(at 5 5 90) " + text, "20250101"));
    REQUIRE_OK(placed);
    const auto texts = all_of<qicad::board::FootprintText>(placed->items());
    REQUIRE(texts.size() == 1U);
    CHECK_EQ(texts[0].position.angle, qicad::Angled::degrees(0.0));  // absolute 90 relative to a 90 footprint
    // From 20260616 the children are already footprint-relative, whichever
    // placement form is used.
    const auto current = qicad::Footprint::parse(footprint("(at 5 5 90) " + text, "20260616"));
    REQUIRE_OK(current);
    CHECK_EQ(all_of<qicad::board::FootprintText>(current->items()).at(0).position.angle, qicad::Angled::degrees(90.0));
    // Before it, a transform is read as the equivalent legacy placement.
    const auto recovered = qicad::Footprint::parse(footprint("(transform (translate 5 5) (rotate 90) (scale 1 1)) " + text, "20250101"));
    REQUIRE_OK(recovered);
    CHECK_EQ(all_of<qicad::board::FootprintText>(recovered->items()).at(0).position.angle, qicad::Angled::degrees(0.0));

    expectError(footprint("(at 0 0) (transform (translate 0 0) (rotate 0) (scale 1 1))"), ErrorCode::DuplicateEntry, "not both");
}

TEST_CASE("footprint: reader rejects malformed documents") {
    expectError("(kicad_pcb (version 20260206))", ErrorCode::InvalidValue, "(footprint ...)");
    expectError(footprint("", "20990101"), ErrorCode::UnsupportedVersion, "newer");
    expectError(footprint("(pad \"1\" smd)"), ErrorCode::MissingRequiredField, "pad shape");
    expectError(footprint("(pad \"1\" surface rect)"), ErrorCode::InvalidValue, "surface");
    expectError(footprint("(pad \"1\" smd round-rect)"), ErrorCode::InvalidValue, "round-rect");
    expectError(footprint("(pad \"1\" smd rect (at 0 x))"), ErrorCode::TypeMismatch, "number");
    expectError(footprint("(pad \"1\" smd rect (property pad_prop_magic))"), ErrorCode::InvalidValue, "pad_prop_magic");
    expectError(footprint("(locked maybe)"), ErrorCode::InvalidValue, "boolean");
    expectError(footprint("(fp_line (start 0 0) (layer \"F.Cu\"))"), ErrorCode::MissingRequiredField, "end");
    expectError(footprint("(fp_line (start 0 0) (end 1 1)"), ErrorCode::InvalidSyntax, "");
    expectError(footprint("(descr \"unterminated)"), ErrorCode::InvalidSyntax, "");
    expectError(footprint("(tags a|b)"), ErrorCode::InvalidDimensions, "found 3");  // a | b
    expectError(footprint("(jumper_pad_groups (1 2))"), ErrorCode::TypeMismatch, "must be quoted");
    expectError(footprint("(jumper_pad_groups (\"1\" 2))"), ErrorCode::TypeMismatch, "must be quoted");
    expectError(footprint("(embedded_fonts)"), ErrorCode::InvalidDimensions, "found 0");
    expectError(footprint("(variant (name \"v\") (dnp))"), ErrorCode::InvalidDimensions, "found 0");
    expectError(footprint("(pad \"1\" thru_hole circle (front_post_machining drill))"), ErrorCode::InvalidValue, "drill");
    expectError(footprint("(pad \"1\" smd rect (thermal_width 1) (thermal_bridge_width 2))"), ErrorCode::DuplicateEntry, "different values");
    expectError(footprint("(model \"m\" (at (xyz 0 0 0)) (offset (xyz 1 0 0)))"), ErrorCode::DuplicateEntry, "different values");
    // Agreeing duplicates are accepted (judged in millimetres for models).
    CHECK(qicad::Footprint::parse(footprint("(pad \"1\" smd rect (thermal_width 1) (thermal_bridge_width 1))")));
    CHECK(qicad::Footprint::parse(footprint("(model \"m\" (at (xyz 0.1 0 0)) (offset (xyz 2.54 0 0)))")));
    // Exactly: values that differ in any decimal place conflict.
    expectError(footprint("(model \"m\" (at (xyz 0.1 0 0)) (offset (xyz 2.5400000001 0 0)))"), ErrorCode::DuplicateEntry, "different values");
    // The converted offset is the double nearest the exact product.
    const auto inches = qicad::Footprint::parse(footprint("(model \"m\" (at (xyz 0.1 1e-1 -.3)))"));
    REQUIRE_OK(inches);
    CHECK((*all_of<qicad::board::Model3D>(inches->items()).at(0).offset == qicad::Vector3d{2.54, 2.54, -7.62}));
    expectError(footprint("(descr (\"headless\"))"), ErrorCode::InvalidSyntax, "head atom");
    expectError(footprint("(model \"m\" (offset (xyz 0 0)))"), ErrorCode::InvalidDimensions, "3");
    expectError(footprint("(variant (dnp yes))"), ErrorCode::MissingRequiredField, "(name ...)");
    expectError(footprint("(component_classes \"Analog\")"), ErrorCode::InvalidValue, "(class ...)");
    expectError(footprint("(version 20260206)"), ErrorCode::DuplicateEntry, "once");
    expectError(footprint("") + "\n(footprint \"Y\" (version 20260206))", ErrorCode::InvalidSyntax, "exactly one");

    // Leniently, an invalid child is kept verbatim and reported.
    const auto lenient = qicad::Footprint::parse(footprint("(pad \"1\" smd round-rect) (height x)"), lenientRead);
    REQUIRE_OK(lenient);
    CHECK_EQ(lenient->diagnostics.size(), 2U);
    CHECK_EQ(rawLists(lenient->value.items(), "pad").size(), 1U);
    CHECK_EQ(rawLists(lenient->value.items(), "height").size(), 1U);
}

TEST_CASE("footprint: a missing version means 20201115") {
    const auto file = qicad::Footprint::parse(R"((footprint "Old" (layer F.Cu) (tags a|b)
        (fp_line (start 0 0) (end 1 0) (layer F.SilkS) (width 0.1))))");
    REQUIRE_OK(file);
    CHECK(!file->version());                      // absent stays absent in the model
    CHECK_EQ(*file->tags(), std::string("a|b"));  // '|' is an atom character before 20240706
    const auto lines = all_of<qicad::board::ShapeItem>(file->items());
    REQUIRE(lines.size() == 1U);
    CHECK_EQ(*lines[0].stroke->width, 0.1);  // legacy width, before 20211229
    const auto text = file->serialize();
    REQUIRE_OK(text);
    CHECK(text->find(currentVersion) != std::string::npos);
    CHECK(text->find("(tags \"a|b\")") != std::string::npos);
}

TEST_CASE("footprint: die_delay is a length before 20250927") {
    const std::string pad = R"((pad "1" smd rect (die_delay 3)))";
    const auto old = qicad::Footprint::parse(footprint(pad, "20250101"));
    REQUIRE_OK(old);
    const auto pads = all_of<qicad::board::PadItem>(old->items());
    REQUIRE(pads.size() == 1U);
    CHECK(!pads[0].dieDelay);
    CHECK_EQ(*pads[0]._legacy.dieDelayLength, 3.0);
    // There is no current representation of a length, even leniently.
    const auto refused = old->serialize(qicad::WriteOptions{.validation = qicad::Validation::Lenient});
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::ConversionRefused);
    CHECK_EQ(old->validate().size(), 1U);

    const auto current = qicad::Footprint::parse(footprint(pad, "20250927"));
    REQUIRE_OK(current);
    CHECK_EQ(*all_of<qicad::board::PadItem>(current->items()).at(0).dieDelay, 3.0);
}

TEST_CASE("footprint: cached fills map arc records too") {
    const auto file = qicad::Footprint::parse(footprint(R"((at 5 5 90) (zone (layer "F.Cu")
        (polygon (pts (xy 6 5) (xy 5 6) (xy 4 5)))
        (filled_polygon (layer "F.Cu") (pts (xy 6 5) (arc (start 6 5) (mid 5 6) (end 4 5))))))",
                                                        "20250101"));
    REQUIRE_OK(file);
    const auto& arc = qicad::get<qicad::geo::Arc2d>(file->content().zoneFills.at(0).polygons.at(0).shape.loops.at(0).edges.at(0));
    CHECK(((arc.startPoint() - qicad::Point2d{0, 1}).magnitude() < 1e-9));
    CHECK(((arc.midPoint() - qicad::Point2d{-1, 0}).magnitude() < 1e-9));
    CHECK(((arc.endPoint() - qicad::Point2d{0, -1}).magnitude() < 1e-9));
    // Written in the footprint's own frame (a footprint file has no
    // placement), the arc flattened to points on it.
    const auto text = file->serialize(keepInstance);
    REQUIRE_OK(text);
    const std::string flat = test::flat(*text);
    const auto filled = flat.find("(filled_polygon");
    REQUIRE(filled != std::string::npos);
    CHECK(flat.find("(arc", filled) == std::string::npos);
    const auto reread = qicad::Footprint::parse(*text);
    REQUIRE_OK(reread);
    const auto loop = reread->content().zoneFills.at(0).polygons.at(0).shape.loops.at(0);
    REQUIRE(loop.edges.size() > 3);
    for (const auto& edge : loop.edges) {
        const qicad::Point2d start = qicad::geo::BRep2d::startPoint(edge);
        CHECK(std::abs(start.magnitude() - 1.0) < 1e-5);  // to the nanometre
        CHECK(start.x() < 1e-6);
    }
    CHECK(((qicad::geo::BRep2d::startPoint(loop.edges.front()) - qicad::Point2d{0, 1}).magnitude() < 1e-6));
}

TEST_CASE("footprint: typed 3D bodies are read and refused on output") {
    for (const std::string type : {"extruded", "future_body"}) {
        const auto file = qicad::Footprint::parse(footprint("(model (type " + type + ") (hide no) (offset (xyz 0 0 0)))", "20261018"));
        REQUIRE_OK(file);
        CHECK(all_of<qicad::board::Model3D>(file->items()).empty());
        if (type == "extruded") {
            const auto body = all_of<qicad::board::ExtrudedBody>(file->items()).at(0);
            CHECK(!*body.hide);
            CHECK((*body.offset == qicad::Vector3d{0, 0, 0}));
        } else {
            CHECK_EQ(rawLists(file->items(), "model").size(), 1U);  // an unknown type is kept
        }
        auto options = keepInstance;
        options.allowVersionDowngrade = true;
        const auto written = file->serialize(options);
        REQUIRE(!written);
        CHECK(written.error().code == ErrorCode::ConversionRefused);
    }
}

TEST_CASE("footprint: images use the footprint's effective version") {
    // 37.8 px/cm: corrected PPI 96, legacy PPI 94.
    const std::string png = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAACXBIWXMAAA7EAAAOxAGVKw4bAAAADElEQVR4nGP4z8AAAAMBAQDJ/pLvAAAAAElFTkSuQmCC";
    const std::string image = "(image (at 0 0) (layer \"F.Fab\") (scale 2) (data |" + png + "|))";
    const auto newer = qicad::Footprint::parse(footprint(image, "20260623"));
    REQUIRE_OK(newer);
    auto options = keepInstance;
    options.allowVersionDowngrade = true;
    const auto text = newer->serialize(options);
    REQUIRE_OK(text);
    CHECK(text->find("(scale 1.9583333333333333)") != std::string::npos);  // 2 x 94 / 96, shortest round trip
    // A board footprint whose own version is newer than the board's.
    const auto b = qicad::Board::parse("(kicad_pcb (version 20260206) (footprint \"L:F\" (version 20260623) " + image + "))");
    REQUIRE_OK(b);
    const auto out = b->serialize(qicad::WriteOptions{.allowVersionDowngrade = true});
    REQUIRE_OK(out);
    CHECK(out->find("(scale 1.9583333333333333)") != std::string::npos);
}

TEST_CASE("footprint: legacy model offsets are inches") {
    const auto file = qicad::Footprint::parse(footprint(R"((model "m.wrl" (at (xyz 1 0 -0.5)) (hide)))"));
    REQUIRE_OK(file);
    const auto models = all_of<qicad::board::Model3D>(file->items());
    REQUIRE(models.size() == 1U);
    CHECK((*models[0].offset == qicad::Vector3d{25.4, 0, -12.7}));
    CHECK_EQ(*models[0].hide, true);
    CHECK(!models[0].scale);
    const auto text = file->serialize();
    REQUIRE_OK(text);
    CHECK(test::flat(*text).find("(offset (xyz 25.4 0 -12.7))") != std::string::npos);
    CHECK(text->find("(at ") == std::string::npos);
}

TEST_CASE("footprint: hide inside effects moves to the text") {
    const auto file = qicad::Footprint::parse(footprint(R"(
        (fp_text reference "R1" (at 0 0) (layer "F.SilkS") (effects (font (size 1 1)) hide))
        (fp_text value "1k" (at 0 0) (layer "F.Fab") (hide yes) (effects (font (size 1 1)) (hide yes))))"));
    REQUIRE_OK(file);
    const auto texts = all_of<qicad::board::FootprintText>(file->items());
    REQUIRE(texts.size() == 2U);
    CHECK_EQ(*texts[0].attributes.text.hidden, true);
    CHECK_EQ(*texts[1].attributes.text.hidden, true);  // agreeing duplicates are fine
    const auto text = file->serialize();
    REQUIRE_OK(text);
    CHECK(test::flat(*text).find("(effects (font (size 1 1)))") != std::string::npos);
    CHECK(text->find("(hide yes)") != std::string::npos);

    // Contradictory duplicates: strict reading refuses them; leniently the
    // later one in the file wins.
    const std::string laterEffects = R"((fp_text value "1k" (layer "F.Fab") (hide no) (effects (font (size 1 1)) (hide yes))))";
    const std::string laterSibling = R"((fp_text value "1k" (layer "F.Fab") (effects (font (size 1 1)) (hide yes)) (hide no)))";
    expectError(footprint(laterEffects), ErrorCode::DuplicateEntry, "different values");
    const auto first = qicad::Footprint::parse(footprint(laterEffects), lenientRead);
    REQUIRE_OK(first);
    CHECK_EQ(first->diagnostics.size(), 1U);
    CHECK_EQ(*all_of<qicad::board::FootprintText>(first->value.items()).at(0).attributes.text.hidden, true);
    const auto second = qicad::Footprint::parse(footprint(laterSibling), lenientRead);
    REQUIRE_OK(second);
    CHECK_EQ(*all_of<qicad::board::FootprintText>(second->value.items()).at(0).attributes.text.hidden, false);
}

TEST_CASE("footprint: legacy spellings given twice - the later one wins") {
    expectError(footprint("(pad \"1\" smd rect (thermal_width 1) (thermal_bridge_width 2))"), ErrorCode::DuplicateEntry, "legacy spelling");
    auto lenient = qicad::Footprint::parse(footprint("(pad \"1\" smd rect (thermal_bridge_width 2) (thermal_width 1))"), lenientRead);
    REQUIRE_OK(lenient);
    CHECK_EQ(lenient->diagnostics.size(), 1U);
    CHECK_EQ(*all_of<qicad::board::PadItem>(lenient->value.items()).at(0).thermalBridgeWidth, 1.0);

    lenient = qicad::Footprint::parse(footprint("(model \"m\" (offset (xyz 1 2 3)) (at (xyz 1 0 0)))"), lenientRead);
    REQUIRE_OK(lenient);
    CHECK((*all_of<qicad::board::Model3D>(lenient->value.items()).at(0).offset == qicad::Vector3d{25.4, 0, 0}));
    lenient = qicad::Footprint::parse(footprint("(model \"m\" (at (xyz 1 0 0)) (offset (xyz 1 2 3)))"), lenientRead);
    REQUIRE_OK(lenient);
    CHECK((*all_of<qicad::board::Model3D>(lenient->value.items()).at(0).offset == qicad::Vector3d{1, 2, 3}));
}

TEST_CASE("footprint: zone_connect values") {
    const auto file = qicad::Footprint::parse(footprint(R"((zone_connect -1) (pad "1" smd rect (zone_connect 3)))"));
    REQUIRE_OK(file);
    CHECK_EQ(*file->zoneConnect(), std::int64_t{-1});
    const auto text = file->serialize();
    REQUIRE_OK(text);
    CHECK(text->find("(zone_connect -1)") == std::string::npos);  // inherited: not written
    CHECK(text->find("(zone_connect 3)") != std::string::npos);

    expectError(footprint("(zone_connect 4)"), ErrorCode::OutOfRange, "zone_connect 4");
    expectError(footprint("(pad \"1\" smd rect (zone_connect -2))"), ErrorCode::OutOfRange, "zone_connect -2");
    // Leniently another integer is kept verbatim, and strict writing refuses it.
    const auto lenient = qicad::Footprint::parse(footprint("(zone_connect 7)"), lenientRead);
    REQUIRE_OK(lenient);
    CHECK(!lenient->value.zoneConnect());
    REQUIRE(!lenient->value.serialize());
}

TEST_CASE("footprint: versions") {
    // Unversioned: before every date gate, so a centre/start/angle arc is legacy.
    const auto old = qicad::Footprint::parse(R"((module "Old" (layer F.Cu)
        (fp_arc (start 0 0) (end 1 0) (angle 90) (layer F.SilkS) (width 0.1))))");
    REQUIRE_OK(old);
    CHECK(
        (qicad::detail::arcPoints(qicad::get<qicad::geo::Arc2d>(all_of<qicad::board::ShapeItem>(old->items()).at(0).shape)).end == qicad::Point2d{0, 1}));

    // The transform milestone is read, but writing it is a downgrade.
    const auto newer =
        qicad::Footprint::parse(footprint(R"((transform (translate 1 2) (rotate 90) (scale 1 1)) (fp_text user "t" (at 0 0 30) (layer "F.Fab")))", "20260616"));
    REQUIRE_OK(newer);
    const auto refused = newer->serialize();
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::UnsupportedVersion);
    auto options = keepInstance;
    options.allowVersionDowngrade = true;
    const auto text = newer->serialize(options);
    REQUIRE_OK(text);
    CHECK(text->find("(version 20260206)") != std::string::npos);
    // The placement is dropped, and the text keeps its footprint-relative angle.
    CHECK(text->find("(at 1 2 90)") == std::string::npos);
    CHECK(text->find("(at 0 0 30)") != std::string::npos);
    expectError(footprint("", "20261218"), ErrorCode::UnsupportedVersion, "20261217");
    // A group in the unversioned baseline, before groups began, is still
    // accepted with `id` as its identity.
    const auto early = qicad::Footprint::parse(R"((footprint "X" (group "g" (id "1") (members))))");
    REQUIRE_OK(early);
    CHECK_EQ(*all_of<qicad::GroupItem>(early->items()).at(0).uuid, qicad::Uuid("1"));

    // The item name cannot contain a colon after the library separator.
    auto colon = qicad::Footprint("Lib:Bad:Name");
    const auto bad = colon.serialize(qicad::WriteOptions{.validation = qicad::Validation::Lenient});
    REQUIRE(!bad);
    CHECK(bad.error().code == ErrorCode::InvalidValue);
}

TEST_CASE("footprint: board footprints share the new members") {
    const auto board = qicad::Board::parse(R"((kicad_pcb (version 20260206)
        (footprint "Lib:J" (layer "F.Cu") (transform (translate 0 0) (rotate 0) (scale 1 1))
            (duplicate_pad_numbers_are_jumpers yes) (jumper_pad_groups ("1" "2"))
            (pad "1" smd rect (at 0 0) (size 1 1) (layers "F.Cu") (property pad_prop_testpoint)))))");
    REQUIRE_OK(board);
    const auto footprints = all_of<qicad::board::FootprintInstanceItem>(board->items());
    REQUIRE(footprints.size() == 1U);
    CHECK(((footprints[0].footprint.jumperPadGroups)[0] == qicad::StringList{"1", "2"}));
    const auto text = board->serialize();
    REQUIRE_OK(text);
    CHECK(test::flat(*text).find("(jumper_pad_groups (\"1\" \"2\"))") != std::string::npos);
}

TEST_CASE("footprint: files") {
    const auto directory = std::filesystem::temp_directory_path() / "qicad_footprint_test";
    std::filesystem::create_directories(directory);
    const auto path = directory / "Part.kicad_mod";
    std::filesystem::remove(path);

    auto file = qicad::Footprint("Part");
    REQUIRE_OK(file.write(path));
    const auto read = qicad::Footprint::read(path);
    REQUIRE_OK(read);
    CHECK(*read == file);

    const auto wrong = qicad::Footprint::read(directory / "Part.kicad_pcb");
    REQUIRE(!wrong);
    CHECK(wrong.error().code == ErrorCode::InvalidFileName);

    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << "(footprint \"Part\" (version 20990101))\n";
    }
    const auto refused = file.write(path);
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::UnsupportedVersion);
    CHECK(file.write(path, qicad::WriteOptions{.allowVersionDowngrade = true}).has_value());
    std::filesystem::remove_all(directory);
}

TEST_CASE("footprint: pad iterator walks the pads of each footprint in turn") {
    std::vector<qicad::Footprint> footprints;
    for (const auto& text :
         {fixture("full.kicad_mod"), footprint("(fp_line (start 0 0) (end 1 1) (layer \"F.SilkS\"))"),
          footprint("(pad \"A\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\"))")}) {
        auto file = qicad::Footprint::parse(text);
        REQUIRE_OK(file);
        footprints.push_back(*file);
    }
    std::vector<std::string> numbers;
    std::vector<std::string> owners;
    for (auto it = qicad::FootprintPadIterator(footprints); it != qicad::FootprintPadIterator(); ++it) {
        numbers.push_back(it->number);
        owners.push_back(it.footprint().libraryId);
    }
    CHECK(numbers == (std::vector<std::string>{"1", "2", "9", "", "A"}));
    CHECK(owners == (std::vector<std::string>{"SOIC-8_Test", "SOIC-8_Test", "SOIC-8_Test", "SOIC-8_Test", "X"}));
    std::size_t count = 0;
    for ([[maybe_unused]] const auto& pad : qicad::FootprintPadIterator(footprints)) {
        ++count;
    }
    CHECK_EQ(count, std::size_t{5});
    CHECK(qicad::FootprintPadIterator(std::vector<qicad::Footprint>{}) == qicad::FootprintPadIterator());
}

TEST_CASE("footprint: pads() iterates the footprint's pads") {
    const auto file = qicad::Footprint::parse(fixture("full.kicad_mod"));
    REQUIRE_OK(file);
    std::vector<std::string> numbers;
    for (const auto& pad : file->pads()) {
        numbers.push_back(pad.number);
    }
    CHECK(numbers == (std::vector<std::string>{"1", "2", "9", ""}));
}

TEST_CASE("footprint: non-component pads are read, and not written") {
    const auto text = [](std::string_view version) {
        return "(footprint \"X\" (version " + std::string(version) + ") (layer \"F.Cu\") (pad \"1\" non_component rect (at 0 0) (size 1 1) (drill 0.5) (layers \"F.Cu\")))";
    };
    // The format began with 20261031, but is recognised in a file with an earlier date.
    for (const std::string_view version : {"20261031", "20261018"}) {
        const auto read = qicad::Footprint::parse(text(version));
        REQUIRE_OK(read);
        const auto* pad = qicad::getIf<qicad::board::PadItem>(&read->items().at(0));
        REQUIRE(pad != nullptr);
        CHECK(pad->type == qicad::board::PadType::NonComponent);
        CHECK(pad->drill && pad->drill->diameter == 0.0);
        const auto written = read->serialize(qicad::WriteOptions{.allowVersionDowngrade = true});
        CHECK(!written && written.error().code == qicad::ErrorCode::ConversionRefused);
        CHECK(!written && written.error().message.contains("non_component"));
    }
}

TEST_CASE("footprint: a library file's outer record is taken off") {
    using qicad::ErrorCode;
    const std::string pad = "(layer \"F.Cu\") (pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\"))";
    const auto file = qicad::Footprint::parse("# first\n(kicad_footprint_lib\n# second\n(version 20261028) (generator \"kicad_footprint_editor\") (generator_version \"11.0\") (footprint \"X\" " + pad + "))\n");
    REQUIRE_OK(file);
    CHECK(file->version() == 20261028);
    REQUIRE(file->generator().has_value());
    CHECK_EQ(file->generator()->name, std::string("kicad_footprint_editor"));
    CHECK_EQ(file->pads().begin()->number, std::string("1"));
    REQUIRE(file->leadingComments().size() == 2);
    CHECK(file->leadingComments()[0].text.contains("first"));

    // It is written as the written format has it.
    CHECK(!file->serialize());
    const auto written = file->serialize(qicad::WriteOptions{.allowVersionDowngrade = true});
    REQUIRE_OK(written);
    CHECK(!written->contains("kicad_footprint_lib"));
    CHECK(written->contains("(version 20260206)"));

    // The footprint's own version can only raise the file's.
    const auto versions = [&](std::string_view outer, std::string_view own) {
        const auto read = qicad::Footprint::parse(std::format("(kicad_footprint_lib (version {}) (footprint \"X\" (version {}) {}))", outer, own, pad));
        return read ? read->version().value_or(0) : 0;
    };
    CHECK_EQ(versions("20261028", "20261031"), 20261031);
    CHECK_EQ(versions("20261031", "20200101"), 20261031);
    expectError("(kicad_footprint_lib (version 20261028) (footprint \"X\" (version 20261218)))", ErrorCode::UnsupportedVersion, "20261217");

    const std::string inner = "(footprint \"X\" " + pad + ")";
    expectError("(kicad_footprint_lib " + inner + ")", ErrorCode::MissingRequiredField, "version");
    expectError("(kicad_footprint_lib " + inner + " (version 20261028))", ErrorCode::MissingRequiredField, "version");
    expectError("(kicad_footprint_lib (version 20261028) (version 20261028) " + inner + ")", ErrorCode::DuplicateEntry, "version");
    expectError("(kicad_footprint_lib (version 20261218) " + inner + ")", ErrorCode::UnsupportedVersion, "20261217");
    expectError("(kicad_footprint_lib (version 20261028) (gizmo 1) " + inner + ")", ErrorCode::InvalidValue, "gizmo");
    expectError("(kicad_footprint_lib (version 20261028))", ErrorCode::MissingRequiredField, "no footprint");

    // Of several, the first by name.
    const std::string several = "(kicad_footprint_lib (version 20261028) (footprint \"L:B\" " + pad + ") (footprint \"M:A\" " + pad + "))";
    const auto first = qicad::Footprint::parse(several);
    REQUIRE_OK(first);
    CHECK_EQ(first->content().libraryId, std::string("M:A"));
    const auto told = qicad::Footprint::parse(several, qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(told);
    CHECK(told->diagnostics.size() == 1);
}

TEST_CASE("footprint: a newer library file is not written over unasked") {
    const auto directory = std::filesystem::temp_directory_path() / "qicad_footprint_library_header_test";
    std::filesystem::create_directories(directory);
    const auto path = directory / "X.kicad_mod";
    const auto held = [&] {
        std::ifstream in(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    const std::string newer = "(kicad_footprint_lib (version 20261028) (footprint \"X\" (layer \"F.Cu\") (descr \"old\")))";
    std::ofstream(path, std::ios::binary | std::ios::trunc) << newer;
    const auto file = qicad::Footprint::parse("(footprint \"X\" (version 20260206) (layer \"F.Cu\") (descr \"new\"))");
    REQUIRE_OK(file);
    const auto refused = file->write(path);
    CHECK(!refused && refused.error().code == qicad::ErrorCode::UnsupportedVersion);
    CHECK_EQ(held(), newer);
    REQUIRE_OK(file->write(path, qicad::WriteOptions{.allowVersionDowngrade = true}));
    const auto again = qicad::Footprint::read(path);
    REQUIRE_OK(again);
    CHECK(again->version() == 20260206);
    CHECK(!held().contains("kicad_footprint_lib"));
    std::filesystem::remove_all(directory);
}
