#include <cmath>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>

#include <variant>

#include "KiCad/Geometry/Bezier.hpp"
#include "KiCad/Stylesheet.hpp"
#include "KiCad/Worksheet/Items.hpp"
#include "TestFramework.hpp"

using kicad::Color4f;
using kicad::ItemStyle;
using kicad::Stylesheet;
using kicad::board::FillType;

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
        CHECK(sheet.layers.contains(name));
    }
    for (int i = 1; i <= 30; ++i) {
        CHECK(sheet.layers.contains(std::format("In{}.Cu", i)));
    }
    for (int i = 1; i <= 45; ++i) {
        CHECK(sheet.layers.contains(std::format("User.{}", i)));
    }
    CHECK(sheet.layers.size() == 20 + 30 + 45);
}

TEST_CASE("stylesheet: default styles are in range") {
    const Stylesheet sheet;
    for (const auto& [name, style] : sheet.layers) {
        CHECK(valid(style));
    }
    for (const ItemStyle* style : {&sheet.otherLayer, &sheet.background, &sheet.boardArea, &sheet.courtyardOverlap, &sheet.drcError,
                                   &sheet.drcWarning, &sheet.drcExclusion, &sheet.worksheetLines, &sheet.pageBorder, &sheet.grid,
                                   &sheet.gridAxes, &sheet.lockedShadow, &sheet.nonPlatedHole, &sheet.via, &sheet.padName,
                                   &sheet.trackNetName, &sheet.viaNetName, &sheet.dnp}) {
        CHECK(valid(*style));
    }
}

TEST_CASE("stylesheet: default fills and strokes") {
    const Stylesheet sheet;
    for (const ItemStyle* style : {&sheet.background, &sheet.boardArea, &sheet.courtyardOverlap, &sheet.lockedShadow,
                                   &sheet.nonPlatedHole, &sheet.via}) {
        CHECK(style->fill == FillType::Solid);
    }
    for (const ItemStyle* style : {&sheet.drcError, &sheet.drcWarning, &sheet.drcExclusion, &sheet.worksheetLines, &sheet.pageBorder,
                                   &sheet.grid, &sheet.gridAxes, &sheet.padName, &sheet.trackNetName, &sheet.viaNetName, &sheet.dnp}) {
        CHECK(style->fill == FillType::None);
        CHECK(style->strokeWidth > 0.0);
    }
}

TEST_CASE("stylesheet: neighbouring inner copper layers differ") {
    const Stylesheet sheet;
    for (int i = 1; i < 30; ++i) {
        CHECK(sheet.layerStyle(std::format("In{}.Cu", i)).color != sheet.layerStyle(std::format("In{}.Cu", i + 1)).color);
    }
    CHECK(sheet.layerStyle("F.Cu").color != sheet.layerStyle("B.Cu").color);
}

TEST_CASE("stylesheet: layerStyle falls back to otherLayer") {
    Stylesheet sheet;
    CHECK(sheet.layerStyle("No.Such.Layer") == sheet.otherLayer);
    const ItemStyle custom{Color4f(1, 2, 3, 0.5f), 0.25, FillType::Hatch};
    sheet.layers["F.Cu"] = custom;
    CHECK(sheet.layerStyle("F.Cu") == custom);
    sheet.layers.erase("F.Cu");
    CHECK(sheet.layerStyle("F.Cu") == sheet.otherLayer);
}

TEST_CASE("stylesheet: styles take part in equality") {
    const Stylesheet a;
    Stylesheet b;
    CHECK(a == b);
    b.via.fill = FillType::CrossHatch;
    CHECK(!(a == b));
}

TEST_CASE("stylesheet: default DNP marker spans the footprint's box") {
    const Stylesheet sheet;
    CHECK(sheet.dnpMarker.size() == 2);
    for (const auto& shape : sheet.dnpMarker) {
        const auto box = shape.boundingBox();
        CHECK((box.min() == kicad::Point2d(-0.5, -0.5)));
        CHECK((box.max() == kicad::Point2d(0.5, 0.5)));
    }
}

TEST_CASE("stylesheet: default worksheet is valid and drawn in the page") {
    const Stylesheet sheet;
    CHECK(!sheet.worksheet.items.empty());
    const kicad::Worksheet document{sheet.worksheet};
    CHECK(document.validate().empty());
    const kicad::Vector2d a4(297, 210);
    for (const auto& item : sheet.worksheet.items) {
        if (const auto* geometry = std::get_if<kicad::worksheet::GeometryItemPtr>(&item)) {
            const auto box = (*geometry)->boundingBox(sheet.worksheet.setup, a4);
            CHECK(box.has_value());
            CHECK(box->min().x() >= 0.0);
            CHECK(box->min().y() >= 0.0);
            CHECK(box->max().x() <= a4.x());
            CHECK(box->max().y() <= a4.y());
        }
    }
    const auto again = kicad::Worksheet::parse(*document.serialize());
    CHECK(again.has_value());
    CHECK((again->items() == document.items()));
}

TEST_CASE("stylesheet: default drawing settings") {
    Stylesheet sheet;
    CHECK(!sheet.drawing.refillZones);
    CHECK(!sheet.drawing.trimSilkscreenToSolderMask);
    CHECK(!sheet.drawing.netColours);
    CHECK(sheet.drawing.layers.empty());
    CHECK(!sheet.drawing.variant);
    CHECK((sheet.drawing.transform == kicad::geo::Matrix3x3d::identity()));

    const Stylesheet before;
    sheet.drawing.layers.push_back({{std::size_t{0}, std::string("F.Mask")}, 1});
    CHECK(!(sheet == before));
}

TEST_CASE("stylesheet: silkscreen reference and value overrides") {
    Stylesheet sheet;
    CHECK(!sheet.frontSilkscreenReference);
    CHECK(!sheet.backSilkscreenReference);
    CHECK(!sheet.frontSilkscreenValue);
    CHECK(!sheet.backSilkscreenValue);

    const Stylesheet before;
    sheet.frontSilkscreenValue = ItemStyle{Color4f(1, 2, 3, 1.0f), 0.1, FillType::None};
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
    CHECK((parsed("// nothing changed\n{ \"version\": 1 }") == Stylesheet{}));
    CHECK((*Stylesheet{}.serialize() == "{\n  \"version\": 1\n}\n"));
}

TEST_CASE("stylesheet file: styles change only what they give") {
    const Stylesheet sheet = parsed(R"json({
        "layers": {
            "F.Cu": "#ff0000",              // a colour alone
            "B.Cu": { "stroke_width": 0.5 }, // one member
            "User.9": null,                  // removed
            "My.Layer": "rgba(1, 2, 3, 0.25)"
        },
        "styles": { "via": { "fill": "cross_hatch", "color": "#01020304" } },
        "silkscreen": { "front_value": "#00ff00" }
    })json");
    const Stylesheet defaults;
    CHECK((sheet.layers.at("F.Cu").color == Color4f(255, 0, 0, 1.0f)));
    CHECK(sheet.layers.at("F.Cu").fill == defaults.layers.at("F.Cu").fill);
    CHECK(sheet.layers.at("B.Cu").strokeWidth == 0.5);
    CHECK((sheet.layers.at("B.Cu").color == defaults.layers.at("B.Cu").color));
    CHECK(!sheet.layers.contains("User.9"));
    CHECK((sheet.layers.at("My.Layer").color == Color4f(1, 2, 3, 0.25f)));
    CHECK(sheet.via.fill == FillType::CrossHatch);
    CHECK((sheet.via.color == Color4f(1, 2, 3, 4.0f / 255.0f)));
    CHECK(sheet.via.strokeWidth == defaults.via.strokeWidth);
    REQUIRE(sheet.frontSilkscreenValue.has_value());
    CHECK((sheet.frontSilkscreenValue->color == Color4f(0, 255, 0, 1.0f)));
    CHECK(sheet.frontSilkscreenValue->fill == sheet.layerStyle("F.SilkS").fill);
    CHECK(!sheet.backSilkscreenValue);
}

TEST_CASE("stylesheet file: everything round-trips") {
    Stylesheet sheet;
    sheet.layers["F.Cu"] = ItemStyle{Color4f(10, 20, 30, 0.5f), 0.125, FillType::Hatch};
    sheet.layers["Odd.Layer"] = ItemStyle{Color4f(1.5f, 2, 3, 1.0f), 0.0, FillType::None};
    sheet.layers.erase("User.3");
    sheet.otherLayer.color = Color4f(1, 1, 1, 1.0f);
    sheet.drcWarning = ItemStyle{Color4f(9, 8, 7, 0.85f), 0.3, FillType::Solid};
    sheet.backSilkscreenReference = ItemStyle{Color4f(4, 5, 6, 1.0f), 0.2, FillType::None};
    sheet.drawing.refillZones = true;
    sheet.drawing.layers.push_back({{std::string("F.Cu"), std::size_t{31}, std::string("F.Mask")}, 2});
    sheet.drawing.layers.push_back({{std::size_t{0}}, 0});
    sheet.drawing.transform = kicad::geo::Matrix3x3d{{-1, 0, 0}, {0, 1, 0}, {250.5, 0, 1}};
    sheet.drawing.variant = "Lite";
    sheet.drawing.trimSilkscreenToSolderMask = true;
    sheet.drawing.netColours = true;
    sheet.dnpMarker = {kicad::geo::BRep2d{{{{kicad::geo::Line2d{kicad::Point2d(-0.5, 0), kicad::Point2d(0.5, 0)}}}}}};
    sheet.worksheet.items.clear();
    CHECK((roundTripped(sheet) == sheet));
}

TEST_CASE("stylesheet file: prototype paths with arcs") {
    const Stylesheet sheet = parsed(R"json({
        "prototypes": {
            "no_connect": [ { "paths": [ [[0, 0], {"arc": [[1, 1], [2, 0]]}, [0, 0]] ], "stroke_width": 0.2, "fill": "color" } ],
            "sheet_pins": { "input": [ { "paths": [ [[0, 0], [1, 0]] ] } ] },
            "dnp_marker": [ { "paths": [ [[-0.5, -0.5], [0.5, 0.5]], [[-0.5, 0.5], [0.5, -0.5]] ] } ]
        }
    })json");
    REQUIRE(sheet.noConnect.size() == 1);
    const auto& shape = std::get<kicad::geo::BRep2d>(sheet.noConnect[0].shape);
    REQUIRE(shape.loops.size() == 1);
    REQUIRE(shape.loops[0].edges.size() == 2);
    CHECK(std::holds_alternative<kicad::geo::Arc2d>(shape.loops[0].edges[0]));
    CHECK(sheet.noConnect[0].fill->type == kicad::schematic::FillType::Color);
    CHECK(sheet.sheetPins.at(kicad::schematic::LabelShape::Input).size() == 1);
    CHECK(sheet.sheetPins.size() == Stylesheet{}.sheetPins.size());
    REQUIRE(sheet.dnpMarker.size() == 1);
    CHECK(sheet.dnpMarker[0].loops.size() == 2);

    // Written and read again, the arc comes back through its midpoint.
    const Stylesheet again = roundTripped(sheet);
    const auto& arc = std::get<kicad::geo::Arc2d>(std::get<kicad::geo::BRep2d>(again.noConnect[0].shape).loops[0].edges[0]);
    CHECK(std::abs(arc.radius - 1.0) < 1e-9);
    CHECK(again.dnpMarker == sheet.dnpMarker);
}

TEST_CASE("stylesheet file: mistakes are reported") {
    // Strict reading refuses them.
    CHECK(!Stylesheet::parse(R"json({ "stlyes": {} })json").has_value());
    CHECK(!Stylesheet::parse(R"json({ "styles": { "via": "red" } })json").has_value());
    CHECK(!Stylesheet::parse(R"json({ "styles": { "via": { "fill": "solidly" } } })json").has_value());
    CHECK(!Stylesheet::parse(R"json({ "drawing": { "layer_groups": [ { "layers": ["F.Cu"], "primary": "B.Cu" } ] } })json").has_value());
    CHECK(!Stylesheet::parse(R"json({ "drawing": { "transform": [[1, 0], [0, 1]] } })json").has_value());
    const auto newer = Stylesheet::parse(R"json({ "version": 2 })json");
    REQUIRE(!newer.has_value());
    CHECK(newer.error().code == kicad::ErrorCode::UnsupportedVersion);

    // Lenient reading skips them, keeping the rest.
    const auto lenient = Stylesheet::parse(R"json({ "stlyes": {}, "styles": { "via": "red", "grid": "#010203" } })json",
                                           kicad::ReadOptions{.validation = kicad::Validation::Lenient});
    REQUIRE(lenient.has_value());
    CHECK(lenient->diagnostics.size() == 2);
    CHECK((lenient->value.grid.color == Color4f(1, 2, 3, 1.0f)));
    CHECK((lenient->value.via == Stylesheet{}.via));
}

TEST_CASE("stylesheet file: worksheets inline and from a file beside it") {
    const auto directory = std::filesystem::temp_directory_path() / "kicad_rw_stylesheet_test";
    std::filesystem::create_directories(directory);
    Stylesheet sheet;
    sheet.worksheet.items.resize(1);
    const auto worksheetPath = directory / "frame.kicad_wks";
    REQUIRE(kicad::Worksheet(sheet.worksheet).write(worksheetPath).has_value());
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
    sheet.dnpMarker = {kicad::geo::BRep2d{{{{kicad::geo::Bezier2d{}}}}}};
    const auto text = sheet.serialize();
    REQUIRE(!text.has_value());
    CHECK(text.error().code == kicad::ErrorCode::InvalidArgument);
}
