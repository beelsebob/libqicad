/// @file
/// Stylesheets: their defaults, reading and writing.
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <set>
#include <string>

#include <variant>

#include "QiCad/Geometry/Bezier.hpp"
#include "QiCad/Stylesheet.hpp"
#include "QiCad/Worksheet/Items.hpp"
#include "TestFramework.hpp"

using qicad::Color4f;
using qicad::ItemStyle;
using qicad::Stylesheet;
using qicad::board::FillType;

namespace {

    bool valid(const ItemStyle& style) {
        for (std::size_t i = 0; i < 3; ++i) {
            if (!(style.color[i] >= 0.0f && style.color[i] <= 255.0f)) {
                return false;
            }
        }
        return style.color[3] >= 0.0f && style.color[3] <= 1.0f && style.strokeWidth >= 0.0;
    }

}  // namespace

TEST_CASE("stylesheet: defaults cover every standard layer") {
    const Stylesheet sheet;
    for (const char* name : {"F.Cu", "B.Cu", "F.SilkS", "B.SilkS", "F.Mask", "B.Mask", "F.Paste", "B.Paste", "F.Adhes", "B.Adhes",
                             "F.CrtYd", "B.CrtYd", "F.Fab", "B.Fab", "Edge.Cuts", "Margin", "Dwgs.User", "Cmts.User", "Eco1.User",
                             "Eco2.User"}) {
        CHECK(sheet.pcb.layers.contains(name));
    }
    for (int i = 1; i <= 30; ++i) {
        CHECK(sheet.pcb.layers.contains(std::format("In{}.Cu", i)));
    }
    for (int i = 1; i <= 45; ++i) {
        CHECK(sheet.pcb.layers.contains(std::format("User.{}", i)));
    }
    CHECK(sheet.pcb.layers.size() == 20 + 30 + 45);
}

TEST_CASE("stylesheet: default styles are in range") {
    const Stylesheet sheet;
    for (const auto& [name, style] : sheet.pcb.layers) {
        CHECK(valid(style));
    }
    for (const ItemStyle* style : {&sheet.pcb.otherLayer, &sheet.pcb.background, &sheet.pcb.boardArea, &sheet.pcb.courtyardOverlap, &sheet.pcb.drcError,
                                   &sheet.pcb.drcWarning, &sheet.pcb.drcExclusion, &sheet.pcb.worksheetLines, &sheet.pcb.pageBorder, &sheet.pcb.grid,
                                   &sheet.pcb.gridAxes, &sheet.pcb.lockedShadow, &sheet.pcb.nonPlatedHole, &sheet.pcb.via, &sheet.pcb.padName,
                                   &sheet.pcb.trackNetName, &sheet.pcb.viaNetName, &sheet.pcb.dnp, &sheet.pcb.ratsNest, &sheet.pcb.vacuum}) {
        CHECK(valid(*style));
    }
}

TEST_CASE("stylesheet: default fills and strokes") {
    const Stylesheet sheet;
    for (const ItemStyle* style : {&sheet.pcb.background, &sheet.pcb.boardArea, &sheet.pcb.courtyardOverlap, &sheet.pcb.lockedShadow,
                                   &sheet.pcb.nonPlatedHole, &sheet.pcb.via}) {
        CHECK(style->fill == FillType::Solid);
    }
    for (const ItemStyle* style : {&sheet.pcb.drcError, &sheet.pcb.drcWarning, &sheet.pcb.drcExclusion, &sheet.pcb.worksheetLines, &sheet.pcb.pageBorder,
                                   &sheet.pcb.grid, &sheet.pcb.gridAxes, &sheet.pcb.padName, &sheet.pcb.trackNetName, &sheet.pcb.viaNetName, &sheet.pcb.dnp,
                                   &sheet.pcb.ratsNest}) {
        CHECK(style->fill == FillType::None);
        CHECK(style->strokeWidth > 0.0);
    }
}

TEST_CASE("stylesheet: neighbouring inner copper layers differ") {
    const Stylesheet sheet;
    for (int i = 1; i < 30; ++i) {
        CHECK(sheet.pcb.layerStyle(std::format("In{}.Cu", i)).color != sheet.pcb.layerStyle(std::format("In{}.Cu", i + 1)).color);
    }
    CHECK(sheet.pcb.layerStyle("F.Cu").color != sheet.pcb.layerStyle("B.Cu").color);
}

TEST_CASE("stylesheet: layerStyle falls back to otherLayer") {
    Stylesheet sheet;
    CHECK(sheet.pcb.layerStyle("No.Such.Layer") == sheet.pcb.otherLayer);
    const ItemStyle custom{Color4f(1, 2, 3, 0.5f), 0.25, FillType::Hatch};
    sheet.pcb.layers["F.Cu"] = custom;
    CHECK(sheet.pcb.layerStyle("F.Cu") == custom);
    sheet.pcb.layers.erase("F.Cu");
    CHECK(sheet.pcb.layerStyle("F.Cu") == sheet.pcb.otherLayer);
}

TEST_CASE("stylesheet: styles take part in equality") {
    const Stylesheet a;
    Stylesheet b;
    CHECK(a == b);
    b.pcb.via.fill = FillType::CrossHatch;
    CHECK(!(a == b));
    b = a;
    b.schematic.wire.strokeWidth = 1.0;
    CHECK(!(a == b));
}

TEST_CASE("stylesheet: default DNP marker spans the footprint's box") {
    const Stylesheet sheet;
    CHECK(sheet.pcb.dnpMarker.size() == 2);
    for (const auto& shape : sheet.pcb.dnpMarker) {
        const auto box = shape.boundingBox();
        CHECK((box.min() == qicad::Point2d(-0.5, -0.5)));
        CHECK((box.max() == qicad::Point2d(0.5, 0.5)));
    }
}

TEST_CASE("stylesheet: default worksheet is valid and drawn in the page") {
    const Stylesheet sheet;
    CHECK(!sheet.worksheet.items.empty());
    const qicad::Worksheet document{sheet.worksheet};
    CHECK(document.validate().empty());
    const qicad::Vector2d a4(297, 210);
    for (const auto& item : sheet.worksheet.items) {
        if (const auto* geometry = std::get_if<qicad::worksheet::GeometryItemPtr>(&item)) {
            const auto box = (*geometry)->boundingBox(sheet.worksheet.setup, a4);
            CHECK(box.has_value());
            CHECK(box->min().x() >= 0.0);
            CHECK(box->min().y() >= 0.0);
            CHECK(box->max().x() <= a4.x());
            CHECK(box->max().y() <= a4.y());
        }
    }
    const auto again = qicad::Worksheet::parse(*document.serialize());
    CHECK(again.has_value());
    CHECK((again->items() == document.items()));
}

TEST_CASE("stylesheet: default drawing settings") {
    Stylesheet sheet;
    CHECK(!sheet.pcb.drawing.refillZones);
    CHECK(!sheet.pcb.drawing.trimSilkscreenToSolderMask);
    CHECK(!sheet.pcb.drawing.netColours);
    CHECK(sheet.pcb.drawing.ratsNest);
    CHECK(sheet.pcb.drawing.layers.empty());
    CHECK(!sheet.pcb.drawing.variant);
    CHECK(sheet.schematic.drawing.font == "Lucida Grande");
    CHECK((sheet.pcb.drawing.transform == qicad::geo::Matrix3x3d::identity()));

    const Stylesheet before;
    sheet.pcb.drawing.layers.push_back({{std::size_t{0}, std::string("F.Mask")}, 1});
    CHECK(!(sheet == before));
}

TEST_CASE("stylesheet: silkscreen reference and value overrides") {
    Stylesheet sheet;
    CHECK(!sheet.pcb.frontSilkscreenReference);
    CHECK(!sheet.pcb.backSilkscreenReference);
    CHECK(!sheet.pcb.frontSilkscreenValue);
    CHECK(!sheet.pcb.backSilkscreenValue);

    const Stylesheet before;
    sheet.pcb.frontSilkscreenValue = ItemStyle{Color4f(1, 2, 3, 1.0f), 0.1, FillType::None};
    CHECK(!(sheet == before));
}

// --- files -----------------------------------------------------------------------

namespace {

    Stylesheet parsed(const std::string& text) {
        auto sheet = Stylesheet::parse(text);
        if (!sheet) {
            std::fprintf(stderr, "%s\n", sheet.error().message.c_str());
        }
        REQUIRE(sheet.has_value());
        return std::move(*sheet);
    }

    Stylesheet roundTripped(const Stylesheet& sheet) {
        const auto text = sheet.serialize();
        REQUIRE(text.has_value());
        return parsed(*text);
    }

}  // namespace

TEST_CASE("stylesheet file: empty is the default, and the default writes only its version") {
    CHECK((parsed("{}") == Stylesheet{}));
    CHECK((parsed("// nothing changed\n{ \"version\": 2, \"pcb\": {}, \"schematic\": {} }") == Stylesheet{}));
    CHECK((*Stylesheet{}.serialize() == "{\n  \"version\": 2\n}\n"));
}

TEST_CASE("stylesheet file: styles change only what they give") {
    const Stylesheet sheet = parsed(R"json({ "pcb": {
        "layers": {
            "F.Cu": "#ff0000",              // a colour alone
            "B.Cu": { "stroke_width": 0.5 }, // one member
            "User.9": null,                  // removed
            "My.Layer": "rgba(1, 2, 3, 0.25)"
        },
        "styles": { "via": { "fill": "cross_hatch", "color": "#01020304" } },
        "silkscreen": { "front_value": "#00ff00" }
    } })json");
    const Stylesheet defaults;
    CHECK((sheet.pcb.layers.at("F.Cu").color == Color4f(255, 0, 0, 1.0f)));
    CHECK(sheet.pcb.layers.at("F.Cu").fill == defaults.pcb.layers.at("F.Cu").fill);
    CHECK(sheet.pcb.layers.at("B.Cu").strokeWidth == 0.5);
    CHECK((sheet.pcb.layers.at("B.Cu").color == defaults.pcb.layers.at("B.Cu").color));
    CHECK(!sheet.pcb.layers.contains("User.9"));
    CHECK((sheet.pcb.layers.at("My.Layer").color == Color4f(1, 2, 3, 0.25f)));
    CHECK(sheet.pcb.via.fill == FillType::CrossHatch);
    CHECK((sheet.pcb.via.color == Color4f(1, 2, 3, 4.0f / 255.0f)));
    CHECK(sheet.pcb.via.strokeWidth == defaults.pcb.via.strokeWidth);
    REQUIRE(sheet.pcb.frontSilkscreenValue.has_value());
    CHECK((sheet.pcb.frontSilkscreenValue->color == Color4f(0, 255, 0, 1.0f)));
    CHECK(sheet.pcb.frontSilkscreenValue->fill == sheet.pcb.layerStyle("F.SilkS").fill);
    CHECK(!sheet.pcb.backSilkscreenValue);
}

TEST_CASE("stylesheet file: everything round-trips") {
    Stylesheet sheet;
    sheet.pcb.layers["F.Cu"] = ItemStyle{Color4f(10, 20, 30, 0.5f), 0.125, FillType::Hatch};
    sheet.pcb.layers["Odd.Layer"] = ItemStyle{Color4f(1.5f, 2, 3, 1.0f), 0.0, FillType::None};
    sheet.pcb.layers.erase("User.3");
    sheet.pcb.otherLayer.color = Color4f(1, 1, 1, 1.0f);
    sheet.pcb.drcWarning = ItemStyle{Color4f(9, 8, 7, 0.85f), 0.3, FillType::Solid};
    sheet.pcb.backSilkscreenReference = ItemStyle{Color4f(4, 5, 6, 1.0f), 0.2, FillType::None};
    sheet.pcb.drawing.refillZones = true;
    sheet.pcb.drawing.layers.push_back({{std::string("F.Cu"), std::size_t{31}, std::string("F.Mask")}, 2});
    sheet.pcb.drawing.layers.push_back({{std::size_t{0}}, 0});
    sheet.pcb.drawing.transform = qicad::geo::Matrix3x3d{{-1, 0, 0}, {0, 1, 0}, {250.5, 0, 1}};
    sheet.pcb.drawing.variant = "Lite";
    sheet.pcb.drawing.trimSilkscreenToSolderMask = true;
    sheet.pcb.drawing.netColours = true;
    sheet.pcb.drawing.ratsNest = false;
    sheet.pcb.ratsNest = ItemStyle{Color4f(7, 6, 5, 0.5f), 0.25, FillType::None};
    sheet.pcb.dnpMarker = {qicad::geo::BRep2d{{{{qicad::geo::Line2d{qicad::Point2d(-0.5, 0), qicad::Point2d(0.5, 0)}}}}}};
    sheet.worksheet.items.clear();
    sheet.schematic.wire = ItemStyle{Color4f(0, 100, 0, 1.0f), 0.2, FillType::None};
    sheet.schematic.ercExclusion.color = Color4f(1, 2, 3, 0.5f);
    sheet.schematic.drawing.itemColours = false;
    sheet.schematic.drawing.transform = qicad::geo::Matrix3x3d{{1, 0, 0}, {0, -1, 0}, {0, 297, 1}};
    sheet.schematic.drawing.variant = "Full";
    sheet.schematic.drawing.font = "Helvetica";
    sheet.schematic.sheetPins.erase(qicad::schematic::LabelShape::Passive);
    CHECK((roundTripped(sheet) == sheet));
}

TEST_CASE("stylesheet file: prototype paths with arcs") {
    const Stylesheet sheet = parsed(R"json({
        "pcb": { "prototypes": {
            "dnp_marker": [ { "paths": [ [[-0.5, -0.5], [0.5, 0.5]], [[-0.5, 0.5], [0.5, -0.5]] ] } ]
        } },
        "schematic": { "prototypes": {
            "no_connect": [ { "paths": [ [[0, 0], {"arc": [[1, 1], [2, 0]]}, [0, 0]] ], "stroke_width": 0.2, "fill": "color" } ],
            "sheet_pins": { "input": [ { "paths": [ [[0, 0], [1, 0]] ] } ] }
        } }
    })json");
    REQUIRE(sheet.schematic.noConnect.size() == 1);
    const auto& shape = std::get<qicad::geo::BRep2d>(sheet.schematic.noConnect[0].shape);
    REQUIRE(shape.loops.size() == 1);
    REQUIRE(shape.loops[0].edges.size() == 2);
    CHECK(std::holds_alternative<qicad::geo::Arc2d>(shape.loops[0].edges[0]));
    CHECK(sheet.schematic.noConnect[0].fill->type == qicad::schematic::FillType::Color);
    CHECK(sheet.schematic.sheetPins.at(qicad::schematic::LabelShape::Input).size() == 1);
    CHECK(sheet.schematic.sheetPins.size() == Stylesheet{}.schematic.sheetPins.size());
    REQUIRE(sheet.pcb.dnpMarker.size() == 1);
    CHECK(sheet.pcb.dnpMarker[0].loops.size() == 2);

    // Written and read again, the arc comes back through its midpoint.
    const Stylesheet again = roundTripped(sheet);
    const auto& arc = std::get<qicad::geo::Arc2d>(std::get<qicad::geo::BRep2d>(again.schematic.noConnect[0].shape).loops[0].edges[0]);
    CHECK(std::abs(arc.radius - 1.0) < 1e-9);
    CHECK(again.pcb.dnpMarker == sheet.pcb.dnpMarker);
}

TEST_CASE("stylesheet file: mistakes are reported") {
    // Strict reading refuses them.
    CHECK(!Stylesheet::parse(R"json({ "pcb": { "stlyes": {} } })json").has_value());
    CHECK(!Stylesheet::parse(R"json({ "pcb": { "styles": { "via": "red" } } })json").has_value());
    CHECK(!Stylesheet::parse(R"json({ "pcb": { "styles": { "via": { "fill": "solidly" } } } })json").has_value());
    CHECK(!Stylesheet::parse(R"json({ "pcb": { "drawing": { "layer_groups": [ { "layers": ["F.Cu"], "primary": "B.Cu" } ] } } })json").has_value());
    CHECK(!Stylesheet::parse(R"json({ "pcb": { "drawing": { "transform": [[1, 0], [0, 1]] } } })json").has_value());
    CHECK(!Stylesheet::parse(R"json({ "schematic": { "styles": { "wire": { "fill": "solid" } } } })json").has_value());
    CHECK(!Stylesheet::parse(R"json({ "schematic": { "styles": { "via": "#000000" } } })json").has_value());
    CHECK(!Stylesheet::parse(R"json({ "schematic": { "drawing": { "net_colours": true } } })json").has_value());
    CHECK(!Stylesheet::parse(R"json({ "schematic": { "prototypes": { "dnp_marker": [] } } })json").has_value());
    // Version 1's board members at the top level are unknown now.
    CHECK(!Stylesheet::parse(R"json({ "styles": {} })json").has_value());
    for (const char* text : {R"json({ "version": 1 })json", R"json({ "version": 3 })json"}) {
        const auto other = Stylesheet::parse(text);
        REQUIRE(!other.has_value());
        CHECK(other.error().code == qicad::ErrorCode::UnsupportedVersion);
    }

    // Lenient reading skips them, keeping the rest.
    const auto lenient = Stylesheet::parse(R"json({ "pcb": { "stlyes": {}, "styles": { "via": "red", "grid": "#010203" } } })json",
                                           qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE(lenient.has_value());
    CHECK(lenient->diagnostics.size() == 2);
    CHECK((lenient->value.pcb.grid.color == Color4f(1, 2, 3, 1.0f)));
    CHECK((lenient->value.pcb.via == Stylesheet{}.pcb.via));
}

TEST_CASE("stylesheet file: worksheets inline and from a file beside it") {
    const auto directory = std::filesystem::temp_directory_path() / "qicad_stylesheet_test";
    std::filesystem::create_directories(directory);
    Stylesheet sheet;
    sheet.worksheet.items.resize(1);
    const auto worksheetPath = directory / "frame.kicad_wks";
    REQUIRE(qicad::Worksheet(sheet.worksheet).write(worksheetPath).has_value());
    {
        std::ofstream out(directory / "style.json");
        out << R"json({ "worksheet": { "file": "frame.kicad_wks" } })json";
    }
    const auto read = Stylesheet::read(directory / "style.json");
    REQUIRE(read.has_value());
    CHECK((read->worksheet.items == sheet.worksheet.items));

    REQUIRE(read->write(directory / "again.json").has_value());
    const auto again = Stylesheet::read(directory / "again.json");
    REQUIRE(again.has_value());
    CHECK((again->worksheet.items == sheet.worksheet.items));
    std::filesystem::remove_all(directory);
}

TEST_CASE("stylesheet file: shapes the format cannot hold are refused") {
    Stylesheet sheet;
    sheet.pcb.dnpMarker = {qicad::geo::BRep2d{{{{qicad::geo::Bezier2d{}}}}}};
    const auto text = sheet.serialize();
    REQUIRE(!text.has_value());
    CHECK(text.error().code == qicad::ErrorCode::InvalidArgument);
}

TEST_CASE("stylesheet file: a schematic style's fill is refused") {
    Stylesheet sheet;
    sheet.schematic.bodyFill.fill = FillType::Solid;
    const auto text = sheet.serialize();
    REQUIRE(!text.has_value());
    CHECK(text.error().code == qicad::ErrorCode::InvalidArgument);
}

TEST_CASE("stylesheet file: schematic styles change only what they give") {
    const Stylesheet sheet = parsed(R"json({ "schematic": { "styles": {
        "background": "#ffffff",
        "bus": { "stroke_width": 0.4 },
        "global_label": { "color": "#010203", "stroke_width": 0.1 }
    } } })json");
    const Stylesheet defaults;
    CHECK((sheet.schematic.background.color == Color4f(255, 255, 255, 1.0f)));
    CHECK(sheet.schematic.bus.strokeWidth == 0.4);
    CHECK((sheet.schematic.bus.color == defaults.schematic.bus.color));
    CHECK((sheet.schematic.globalLabel == ItemStyle{Color4f(1, 2, 3, 1.0f), 0.1, FillType::None}));
    CHECK((sheet.pcb == defaults.pcb));
    CHECK((*sheet.serialize() == "{\n  \"version\": 2,\n  \"schematic\": {\n    \"styles\": {\n"
                                "      \"background\": \"#ffffff\",\n      \"bus\": {\"stroke_width\": 0.4},\n"
                                "      \"global_label\": {\"color\": \"#010203\", \"stroke_width\": 0.1}\n    }\n  }\n}\n"));
}

TEST_CASE("stylesheet: schematic defaults are dark on pale and in range") {
    const Stylesheet defaults;
    const qicad::SchematicStyles& sch = defaults.schematic;
    for (const ItemStyle* style : {&sch.background, &sch.worksheetLines, &sch.pageBorder, &sch.grid, &sch.wire, &sch.bus, &sch.busEntry,
                                   &sch.junction, &sch.noConnectFlag, &sch.text, &sch.localLabel, &sch.globalLabel, &sch.hierarchicalLabel,
                                   &sch.directiveLabel, &sch.bodyOutline, &sch.bodyFill, &sch.pin, &sch.pinName, &sch.pinNumber,
                                   &sch.reference, &sch.value, &sch.field, &sch.hiddenItem, &sch.sheetBorder, &sch.sheetFill,
                                   &sch.sheetName, &sch.sheetFileName, &sch.sheetField, &sch.sheetPin, &sch.notes, &sch.ruleArea,
                                   &sch.dnp, &sch.ercError, &sch.ercWarning, &sch.ercExclusion, &sch.vacuum}) {
        CHECK(valid(*style));
        CHECK(style->fill == FillType::None);
    }
    const auto brightness = [](const ItemStyle& style) { return style.color[0] + style.color[1] + style.color[2]; };
    CHECK(brightness(sch.background) > 3 * 230.0f);
    CHECK(brightness(sch.wire) < 3 * 150.0f);
    CHECK(sch.bus.strokeWidth > sch.wire.strokeWidth);
    CHECK(!(sch.globalLabel.color == sch.localLabel.color));
    CHECK(!(sch.hierarchicalLabel.color == sch.globalLabel.color));
    CHECK(!(sch.background == Stylesheet{}.pcb.background));
}

TEST_CASE("stylesheet: vacuum defaults to the background and round-trips") {
    const Stylesheet defaults;
    CHECK((defaults.pcb.vacuum == defaults.pcb.background));
    CHECK((defaults.schematic.vacuum == defaults.schematic.background));

    auto sheet = Stylesheet::parse(R"({
      "version": 2,
      "pcb": { "styles": { "vacuum": { "color": "#102030", "stroke_width": 0.25, "fill": "hatch" } } },
      "schematic": { "styles": { "vacuum": "#405060" } }
    })");
    REQUIRE(sheet);
    CHECK((sheet->pcb.vacuum.color == Color4f(16, 32, 48, 1.0f)));
    CHECK(sheet->pcb.vacuum.strokeWidth == 0.25);
    CHECK(sheet->pcb.vacuum.fill == FillType::Hatch);
    CHECK((sheet->pcb.background == defaults.pcb.background));
    CHECK((sheet->schematic.vacuum.color == Color4f(64, 80, 96, 1.0f)));
    CHECK((sheet->schematic.background == defaults.schematic.background));

    auto text = sheet->serialize();
    REQUIRE(text);
    CHECK(text->find("\"vacuum\"") != std::string::npos);
    auto again = Stylesheet::parse(*text);
    REQUIRE(again);
    CHECK((*again == *sheet));
}

TEST_CASE("stylesheet: an item's own colour wins unless unset or turned off") {
    qicad::SchematicStyles sch = Stylesheet{}.schematic;
    const Color4f own(10, 20, 30, 1.0f);
    CHECK((sch.colour(own, sch.wire) == own));
    CHECK((sch.colour(std::nullopt, sch.wire) == sch.wire.color));
    CHECK((sch.colour(Color4f(0, 0, 0, 0.0f), sch.wire) == sch.wire.color));
    CHECK((sch.colour(Color4f(0, 0, 0, 1.0f), sch.wire) == Color4f(0, 0, 0, 1.0f)));
    sch.drawing.itemColours = false;
    CHECK((sch.colour(own, sch.junction) == sch.junction.color));
}

TEST_CASE("stylesheet file: the schematic font") {
    const Stylesheet sheet = parsed(R"json({ "schematic": { "drawing": { "font": "Optima" } } })json");
    CHECK(sheet.schematic.drawing.font == "Optima");
    CHECK((parsed(*sheet.serialize()) == sheet));
}

TEST_CASE("stylesheet file: schematic hop-overs") {
    CHECK(Stylesheet().schematic.drawing.hopOvers);
    const Stylesheet sheet = parsed(R"json({ "schematic": { "drawing": { "hop_overs": false } } })json");
    CHECK(!sheet.schematic.drawing.hopOvers);
    CHECK((parsed(*sheet.serialize()) == sheet));
}

TEST_CASE("stylesheet file: schematic KiCad quirks") {
    using qicad::schematic::KiCadQuirk;
    CHECK(qicad::schematic::to_string(KiCadQuirk::VisibleHiddenLabels) == "visible-hidden-labels");
    CHECK(qicad::schematic::kicadQuirk("visible-hidden-labels") == KiCadQuirk::VisibleHiddenLabels);
    CHECK(!qicad::schematic::kicadQuirk("courtyard-inset"));
    CHECK(qicad::schematic::allKiCadQuirks().size() == 1);

    CHECK(Stylesheet().schematic.drawing.kicadQuirks.empty());
    const Stylesheet sheet = parsed(R"json({ "schematic": { "drawing": { "kicad_quirks": ["visible-hidden-labels"] } } })json");
    CHECK((sheet.schematic.drawing.kicadQuirks == std::set{KiCadQuirk::VisibleHiddenLabels}));
    CHECK(sheet.serialize()->find("visible-hidden-labels") != std::string::npos);
    CHECK((roundTripped(sheet) == sheet));
    CHECK(roundTripped(Stylesheet()).schematic.drawing.kicadQuirks.empty());

    // An unknown name, or a list that is not one, fails; leniently it is skipped.
    const std::string unknown = R"json({ "schematic": { "drawing": { "kicad_quirks": ["visible-hidden-labels", "no-such-quirk"] } } })json";
    CHECK(!Stylesheet::parse(unknown));
    CHECK(!Stylesheet::parse(R"json({ "schematic": { "drawing": { "kicad_quirks": "visible-hidden-labels" } } })json"));
    const auto lenient = Stylesheet::parse(unknown, qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE(lenient.has_value());
    CHECK(lenient->diagnostics.size() == 1);
    CHECK((lenient->value.schematic.drawing.kicadQuirks == std::set{KiCadQuirk::VisibleHiddenLabels}));
}

// --- 3D materials -------------------------------------------------------------------

TEST_CASE("stylesheet: 3d materials, PBR and Blinn-Phong") {
    const std::filesystem::path directory = std::filesystem::temp_directory_path() / "qicad_stylesheet_3d";
    std::filesystem::remove_all(directory);
    std::filesystem::create_directories(directory);
    {
        std::ofstream out(directory / "board.json");
        out << R"json({
          "version": 2,
          "3d": {
            "substrate": { // A PBR material, also giving the physical material
              "albedo": "#aabbccdd",
              "normal": "normal_map.png",
              "height": "height_map.png",
              "roughness": "roughness_map.png",
              "metalic": "metalic_map.png",
              "material": "Nan Ya NP-140F",
              "density": 1.85
            },
            "copper": { "albedo": "texture_map.jpg", "height": 0.0, "roughness": 0.1, "metalic": 1.0 },
            "prepreg": {
              "ambient": "#111111", "diffuse": "texture.jpg", "specular": "texture.jpg",
              "normal": "normal.jpg", "specularPower": 1.3
            },
            "mask_front": { "thickness": 0.03, "texture_size": 2.5 },
            "silkscreen": { "albedo": "rgba(250, 250, 250, 0.5)", "stackup_colour": true }
          }
        })json";
    }
    auto read = Stylesheet::read(directory / "board.json");
    REQUIRE_OK(read);
    const qicad::BoardMaterials& materials = read->materials;

    const auto* substrate = std::get_if<qicad::PbrAppearance>(&materials.substrate.appearance);
    REQUIRE(substrate != nullptr);
    CHECK(substrate->albedo == qicad::ColourSource(Color4f(0xaa, 0xbb, 0xcc, 0xdd / 255.0f)));
    CHECK(substrate->normal == qicad::TextureMap{directory / "normal_map.png"});
    CHECK(substrate->height == qicad::ValueSource(qicad::TextureMap{directory / "height_map.png"}));
    CHECK(substrate->roughness == qicad::ValueSource(qicad::TextureMap{directory / "roughness_map.png"}));
    CHECK(substrate->metallic == qicad::ValueSource(qicad::TextureMap{directory / "metalic_map.png"}));
    CHECK(materials.substrate.material == std::optional<std::string>("Nan Ya NP-140F"));
    CHECK(materials.substrate.density == std::optional<double>(1.85));
    CHECK(!materials.substrate.stackupColour);

    const auto* copper = std::get_if<qicad::PbrAppearance>(&materials.copper.appearance);
    REQUIRE(copper != nullptr);
    CHECK(copper->albedo == qicad::ColourSource(qicad::TextureMap{directory / "texture_map.jpg"}));
    CHECK(copper->roughness == qicad::ValueSource(0.1));
    CHECK(copper->metallic == qicad::ValueSource(1.0));
    CHECK(materials.copper.material == std::optional<std::string>("Copper"));

    const auto* prepreg = std::get_if<qicad::PhongAppearance>(&materials.prepreg.appearance);
    REQUIRE(prepreg != nullptr);
    CHECK(prepreg->ambient == qicad::ColourSource(Color4f(0x11, 0x11, 0x11, 1.0f)));
    CHECK(prepreg->diffuse == qicad::ColourSource(qicad::TextureMap{directory / "texture.jpg"}));
    CHECK(prepreg->normal == qicad::TextureMap{directory / "normal.jpg"});
    CHECK(prepreg->specularPower == 1.3);
    CHECK(!materials.prepreg.stackupColour);

    CHECK(materials.maskFront.thickness == std::optional<double>(0.03));
    CHECK(materials.maskFront.textureSize == std::optional<double>(2.5));
    CHECK(materials.substrate.textureSize == std::optional<double>(8.0));
    CHECK(materials.maskFront.stackupColour);
    CHECK(!materials.maskBack.thickness);
    CHECK(materials.silkscreen.stackupColour);

    // Written and read back, the same.
    auto text = read->serialize();
    REQUIRE_OK(text);
    CHECK(text->find("\"3d\"") != std::string::npos);
    auto again = Stylesheet::parse(*text);
    REQUIRE_OK(again);
    CHECK(again->materials == materials);
    std::filesystem::remove_all(directory);
}

TEST_CASE("stylesheet: how the solder paste melts") {
    auto read = Stylesheet::parse(R"json({
      "version": 2,
      "3d": { "reflow": { "metal_fraction": 0.5, "transfer": 0.8, "surface_tension": 0.5, "liquid_density": 7.2, "contact_angle": 25 } }
    })json");
    REQUIRE_OK(read);
    const qicad::SolderReflow& reflow = read->materials.reflow;
    CHECK(reflow.metalFraction == 0.5);
    CHECK(reflow.transfer == 0.8);
    CHECK(reflow.surfaceTension == 0.5);
    CHECK(reflow.liquidDensity == 7.2);
    CHECK(reflow.contactAngle == 25.0);
    // Each member on its own, the rest the defaults.
    auto some = Stylesheet::parse(R"json({ "3d": { "reflow": { "transfer": 0.9 } } })json");
    REQUIRE_OK(some);
    CHECK(some->materials.reflow.transfer == 0.9);
    CHECK(some->materials.reflow.metalFraction == qicad::SolderReflow{}.metalFraction);
    // Written and read back, the same; only what differs is written.
    auto text = read->serialize();
    REQUIRE_OK(text);
    CHECK(text->find("\"reflow\"") != std::string::npos);
    auto again = Stylesheet::parse(*text);
    REQUIRE_OK(again);
    CHECK(again->materials.reflow == reflow);
    text = some->serialize();
    REQUIRE_OK(text);
    CHECK(text->find("\"metal_fraction\"") == std::string::npos);
    // Out of range: no metal, more than all of it, a negative density, a
    // non-wetting angle, a member it does not know.
    CHECK(!Stylesheet::parse(R"json({ "3d": { "reflow": { "metal_fraction": 0 } } })json").has_value());
    CHECK(!Stylesheet::parse(R"json({ "3d": { "reflow": { "transfer": 1.5 } } })json").has_value());
    CHECK(!Stylesheet::parse(R"json({ "3d": { "reflow": { "liquid_density": -1 } } })json").has_value());
    CHECK(!Stylesheet::parse(R"json({ "3d": { "reflow": { "contact_angle": 120 } } })json").has_value());
    CHECK(!Stylesheet::parse(R"json({ "3d": { "reflow": { "viscosity": 1 } } })json").has_value());
}

TEST_CASE("stylesheet: the stencil, 0.12 thick, printing the paste's openings as they are") {
    const qicad::BoardMaterials defaults;
    CHECK(defaults.solder.thickness == std::optional<double>(0.12));
    CHECK(defaults.pasteMargin == 0.0);
    // Read, written only where it differs, and read back.
    auto read = Stylesheet::parse(R"json({ "version": 2, "3d": { "paste_margin": -0.05 } })json");
    REQUIRE_OK(read);
    CHECK(read->materials.pasteMargin == -0.05);
    auto text = read->serialize();
    REQUIRE_OK(text);
    CHECK(text->find("\"paste_margin\"") != std::string::npos);
    auto again = Stylesheet::parse(*text);
    REQUIRE_OK(again);
    CHECK(again->materials.pasteMargin == -0.05);
    text = Stylesheet{}.serialize();
    REQUIRE_OK(text);
    CHECK(text->find("\"paste_margin\"") == std::string::npos);
    // At most a millimetre either way, and a number.
    CHECK(!Stylesheet::parse(R"json({ "3d": { "paste_margin": 1.5 } })json").has_value());
    CHECK(!Stylesheet::parse(R"json({ "3d": { "paste_margin": "wide" } })json").has_value());
}

TEST_CASE("stylesheet: surfaces' fine detail, by default and as a file sets it") {
    using Pattern = qicad::SurfaceTexture::Pattern;
    const qicad::BoardMaterials defaults;
    // Every board material has one, each repeating at its own size: the
    // dielectrics their glass cloth's weave, copper a fine grain.
    for (const qicad::Material3d* material : {&defaults.substrate, &defaults.prepreg, &defaults.copper, &defaults.viaFill, &defaults.maskFront, &defaults.maskBack,
                                              &defaults.copperSurface, &defaults.solder, &defaults.silkscreen}) {
        CHECK(material->surface.has_value());
        CHECK(material->textureSize.has_value());
    }
    REQUIRE(defaults.substrate.surface.has_value());
    CHECK(defaults.substrate.surface->pattern == Pattern::Weave);
    CHECK(defaults.substrate.surface->featureSize == 0.5);
    REQUIRE(defaults.copper.surface.has_value());
    CHECK(defaults.copper.surface->pattern == Pattern::Noise);
    CHECK(defaults.copper.surface->featureSize == 0.03);
    CHECK(defaults.copper.textureSize == std::optional<double>(0.96));

    // Each member on top of the material's own; null for none.
    auto read = Stylesheet::parse(R"json({ "version": 2, "3d": {
        "copper": { "surface": { "bump_height": 0.002 } },
        "mask_front": { "surface": { "pattern": "weave", "feature_size": 0.4, "roughness_variation": 0.1 } },
        "solder": { "surface": null } } })json");
    REQUIRE_OK(read);
    const qicad::BoardMaterials& materials = read->materials;
    REQUIRE(materials.copper.surface.has_value());
    CHECK(materials.copper.surface->bumpHeight == 0.002);
    CHECK(materials.copper.surface->featureSize == 0.03);
    CHECK(materials.copper.surface->roughnessVariation == defaults.copper.surface->roughnessVariation);
    REQUIRE(materials.maskFront.surface.has_value());
    CHECK(materials.maskFront.surface->pattern == Pattern::Weave);
    CHECK(materials.maskFront.surface->featureSize == 0.4);
    CHECK(materials.maskFront.surface->roughnessVariation == 0.1);
    CHECK(!materials.solder.surface.has_value());
    CHECK(materials.silkscreen.surface == defaults.silkscreen.surface);

    // Written where it differs from the default, and read back the same.
    auto text = read->serialize();
    REQUIRE_OK(text);
    auto again = Stylesheet::parse(*text);
    REQUIRE_OK(again);
    CHECK(again->materials.copper.surface == materials.copper.surface);
    CHECK(again->materials.maskFront.surface == materials.maskFront.surface);
    CHECK(!again->materials.solder.surface.has_value());
    CHECK(again->materials.silkscreen.surface == defaults.silkscreen.surface);
    text = Stylesheet{}.serialize();
    REQUIRE_OK(text);
    CHECK(text->find("\"surface\"") == std::string::npos);

    // What a surface cannot be.
    CHECK(!Stylesheet::parse(R"json({ "3d": { "copper": { "surface": { "pattern": "knurl" } } } })json").has_value());
    CHECK(!Stylesheet::parse(R"json({ "3d": { "copper": { "surface": { "feature_size": 0 } } } })json").has_value());
    CHECK(!Stylesheet::parse(R"json({ "3d": { "copper": { "surface": { "bump_height": -0.001 } } } })json").has_value());
    CHECK(!Stylesheet::parse(R"json({ "3d": { "copper": { "surface": { "roughness_variation": 1.5 } } } })json").has_value());
    CHECK(!Stylesheet::parse(R"json({ "3d": { "copper": { "surface": { "grain": 1 } } } })json").has_value());
    CHECK(!Stylesheet::parse(R"json({ "3d": { "copper": { "surface": "rough" } } })json").has_value());
}

TEST_CASE("stylesheet: 3d materials refuse what they cannot be") {
    // Both kinds at once.
    CHECK(!Stylesheet::parse(R"json({ "3d": { "copper": { "albedo": "#ffffff", "diffuse": "#ffffff" } } })json").has_value());
    // A thickness the stackup gives.
    CHECK(!Stylesheet::parse(R"json({ "3d": { "substrate": { "thickness": 1.6 } } })json").has_value());
    CHECK(!Stylesheet::parse(R"json({ "3d": { "copper": { "thickness": 0.035 } } })json").has_value());
    CHECK(!Stylesheet::parse(R"json({ "3d": { "mask_front": { "thickness": -1 } } })json").has_value());
    // An image of no size.
    CHECK(!Stylesheet::parse(R"json({ "3d": { "copper": { "texture_size": 0 } } })json").has_value());
    CHECK(!Stylesheet::parse(R"json({ "3d": { "copper": { "texture_size": -2 } } })json").has_value());
    CHECK(!Stylesheet::parse(R"json({ "3d": { "core": {} } })json").has_value());
    CHECK(!Stylesheet::parse(R"json({ "3d": { "copper": { "shininess": 3 } } })json").has_value());
    // Leniently, the rest is read.
    qicad::ReadOptions lenient;
    lenient.validation = qicad::Validation::Lenient;
    auto read = Stylesheet::parse(R"json({ "3d": { "substrate": { "thickness": 1.6, "density": 2.0 } } })json", lenient);
    REQUIRE_OK(read);
    CHECK(read->value.materials.substrate.density == std::optional<double>(2.0));
    CHECK(!read->diagnostics.empty());
    // The defaults write nothing.
    auto text = Stylesheet{}.serialize();
    REQUIRE_OK(text);
    CHECK(text->find("\"3d\"") == std::string::npos);
}
