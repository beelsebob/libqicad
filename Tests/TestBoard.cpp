/// @file
/// Reading, writing and validating .kicad_pcb boards.
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <numbers>
#include <string>
#include <string_view>
#include <variant>

#include "Detail/Shapes.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/BarcodeItem.hpp"
#include "QiCad/Board/ConstraintItem.hpp"
#include "QiCad/Board/DimensionItem.hpp"
#include "QiCad/Board/DrillItems.hpp"
#include "QiCad/Board/Footprint.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Board/FootprintText.hpp"
#include "QiCad/Board/GeneratedItem.hpp"
#include "QiCad/Board/GridItem.hpp"
#include "QiCad/Board/ImageItem.hpp"
#include "QiCad/Board/Item.hpp"
#include "QiCad/Board/Layers.hpp"
#include "QiCad/Board/Model3D.hpp"
#include "QiCad/Board/PadItem.hpp"
#include "QiCad/Board/ReferencePointItem.hpp"
#include "QiCad/Board/Setup.hpp"
#include "QiCad/Board/ShapeItem.hpp"
#include "QiCad/Board/StackupTableItem.hpp"
#include "QiCad/Board/TableItem.hpp"
#include "QiCad/Board/TargetItem.hpp"
#include "QiCad/Board/TextItem.hpp"
#include "QiCad/Board/TrackItems.hpp"
#include "QiCad/Board/ZoneItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/EmbeddedFiles.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/Circle.hpp"
#include "QiCad/Geometry/RigidTransform.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Nets.hpp"
#include "QiCad/Project.hpp"
#include "QiCad/Project/NetSettings.hpp"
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

    /// A minimal board around `body`, at `version`.
    bool near(double a, double b) {
        return std::abs(a - b) < 1e-9;
    }

    std::string board(const std::string& body, const std::string& version = "20260206") {
        return "(kicad_pcb (version " + version + ") (net 1 \"GND\")\n" + body + "\n)";
    }

    void expectError(const std::string& text, qicad::ErrorCode code, const std::string& fragment) {
        const auto result = qicad::Board::parse(text);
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

}  // namespace

namespace {
    // The identifier of the item with this UUID, which the board must have.
    qicad::ItemId idOfUuid(const qicad::Board& board, const qicad::Uuid& uuid) {
        const qicad::board::Item* item = board.find(uuid).value();
        return board.itemIds()[static_cast<std::size_t>(item - board.items().data())];
    }
}  // namespace

TEST_CASE("board: full fixture parses with typed values") {
    const auto parsed = qicad::Board::parse(fixture("full.kicad_pcb"));
    REQUIRE_OK(parsed);
    const qicad::Board& b = *parsed;

    CHECK_EQ(b.version(), 20260206);
    CHECK_EQ(b.generator()->name, std::string("pcbnew"));
    CHECK_EQ(*b.generalSettings()->thickness, 1.6);
    CHECK_EQ(qicad::get<std::string>(b.pageSetup()->size), std::string("A4"));
    CHECK_EQ(*b.titleBlock()->title, std::string("Test \"board\""));
    CHECK_EQ(*b.titleBlock()->company, std::string("Example\tCo"));
    CHECK_EQ(b.titleBlock()->comments.at(9), std::string("line\nbreak AB"));
    REQUIRE(!b.layers().empty() && b.layers().size() == 5U);
    CHECK_EQ(*(b.layers())[1].displayName, std::string("Bottom"));
    CHECK((b.layers())[2].type == qicad::board::LayerType::User);
    CHECK((b.layers())[4].hidden);
    const auto bottom = b.layer((b.layers())[1].name);
    REQUIRE_OK(bottom);
    CHECK_EQ(*bottom->displayName, std::string("Bottom"));
    const auto missing = b.layer("No.Such.Layer");
    REQUIRE(!missing);
    CHECK(missing.error().code == qicad::ErrorCode::InvalidArgument);
    REQUIRE(b.setup());
    CHECK_EQ(*b.setup()->padToMaskClearance, 0.0);
    REQUIRE(b.setup()->stackup && b.setup()->stackup->layers.size() == 1U);
    CHECK_EQ(b.setup()->stackup->layers[0].name, std::string("F.Cu"));
    CHECK_EQ(*b.setup()->stackup->layers[0].type, std::string("copper"));
    CHECK_EQ(*b.setup()->stackup->layers[0].properties.thickness, 0.035);
    CHECK_EQ(*b.setup()->stackup->copperFinish, std::string("ENIG"));
    REQUIRE(b.setup()->extra.size() == 1U);  // the plot settings are kept as they are
    CHECK_EQ(qicad::get<qicad::Unrecognized>(b.setup()->extra[0]).name(), std::string("pcbplotparams"));
    CHECK_EQ(b.properties().at(0).value, std::string("B"));
    CHECK_EQ(b.leadingComments().size(), 1U);
    CHECK_EQ(b.trailingComments().size(), 1U);

    const auto footprints = all_of<qicad::board::FootprintInstanceItem>(b.items());
    REQUIRE(footprints.size() == 1U);
    const auto& footprint = footprints[0];
    CHECK_EQ(footprint.footprint.libraryId, std::string("Resistor_SMD:R_0603"));
    CHECK_EQ(footprint.transform().angle, qicad::Angled::degrees(90.0));
    CHECK((footprint.footprint.attributes == qicad::StringList{"smd", "future_attr"}));
    const auto props = all_of<qicad::board::FootprintProperty>(footprint.footprint.items);
    REQUIRE(props.size() == 2U);
    CHECK_EQ(props[1].attributes.text.text, std::string("10k"));
    CHECK_EQ(*props[1].attributes.text.hidden, true);
    CHECK(*props[1].attributes.text.font.bold);
    CHECK(props[1].attributes.text.justification->horizontal == qicad::HorizontalJustification::Left);
    CHECK(props[1].attributes.text.justification->vertical == qicad::VerticalJustification::Bottom);
    const auto texts = all_of<qicad::board::FootprintText>(footprint.footprint.items);
    REQUIRE(texts.size() == 1U);
    CHECK(texts[0].role == qicad::board::TextRole::User);
    CHECK_EQ(*texts[0].attributes.text.font.face, std::string("KiCad Font"));
    CHECK_EQ(*texts[0].attributes.text.font.height, 0.4);
    const auto graphics = all_of<qicad::board::ShapeItem>(footprint.footprint.items);
    REQUIRE(graphics.size() == 2U);
    CHECK(graphics[1].stroke->type == qicad::StrokeType::DashDot);
    CHECK(graphics[1].fill->type == qicad::board::FillType::None);
    const auto pads = all_of<qicad::board::PadItem>(footprint.footprint.items);
    REQUIRE(pads.size() == 2U);
    CHECK(pads[0].shape == qicad::board::PadShape::RoundRectangle);
    CHECK_EQ(pads[0].net->name, std::string("GND"));
    CHECK(pads[0].extra.empty());
    CHECK_EQ(*pads[0].zoneConnect, std::int64_t{2});
    CHECK(pads[1].drill->oval);
    CHECK_EQ(*pads[1].drill->height, 0.8);
    CHECK_EQ(pads[1].drill->offset->x(), 0.1);
    CHECK(pads[1].chamfer->topLeft && pads[1].chamfer->bottomRight && !pads[1].chamfer->topRight);
    // Its stored 90° is absolute: upright in the footprint turned 90°.
    CHECK_EQ(pads[1].position().angle, qicad::Angled::degrees(0.0));
    const auto models = all_of<qicad::board::Model3D>(footprint.footprint.items);
    REQUIRE(models.size() == 1U);
    CHECK_EQ(models[0].path, std::string("${KICAD_3DMODEL_DIR}/R_0603.wrl"));
    CHECK((*models[0].scale == qicad::Vector3d{1, 1, 1}));
    // The comment inside the footprint is kept in place, before fp_text.
    bool commentBeforeText = false;
    for (std::size_t i = 0; i + 1 < footprint.footprint.items.size(); ++i) {
        if (qicad::holdsAlternative<qicad::Comment>(footprint.footprint.items[i])) {
            commentBeforeText = qicad::holdsAlternative<qicad::board::FootprintText>(footprint.footprint.items[i + 1]);
        }
    }
    CHECK(commentBeforeText);

    const auto boardGraphics = all_of<qicad::board::ShapeItem>(b.items());
    REQUIRE(boardGraphics.size() == 5U);
    CHECK_EQ(boardGraphics[1].stroke->color->r(), 255);
    CHECK(qicad::holdsAlternative<qicad::geo::Arc2d>(boardGraphics[2].shape));
    CHECK_EQ(qicad::get<qicad::geo::BRep2d>(boardGraphics[3].shape).loops.at(0).edges.size(), 2U);
    const auto text = all_of<qicad::board::TextItem>(b.items()).at(0);
    CHECK_EQ(text.text.text, std::string("Hello"));
    CHECK((text.position() == qicad::geo::RigidTransform{{10, 10}}));
    CHECK_EQ(text.layer(), std::string("F.SilkS"));
    CHECK_EQ(*text.text.font.height, 1.0);
    const auto target = all_of<qicad::board::TargetItem>(b.items()).at(0);
    CHECK(target.shape == qicad::board::TargetShape::Plus);
    CHECK_EQ(*target.size, 5.0);
    CHECK_EQ(target.layer(), std::string("Edge.Cuts"));

    const auto vias = all_of<qicad::board::ViaItem>(b.items());
    REQUIRE(vias.size() == 2U);
    CHECK(vias[0].type == qicad::board::ViaType::Through);
    CHECK(vias[1].type == qicad::board::ViaType::Blind);
    CHECK_EQ(*vias[1].free, true);
    CHECK_EQ(vias[1].layers->end, std::string("In1.Cu"));
    CHECK_EQ(all_of<qicad::board::TrackArcItem>(b.items()).at(0).position().position.y(), 15.0);

    const auto zones = all_of<qicad::board::ZoneItem>(b.items());
    REQUIRE(zones.size() == 2U);
    CHECK_EQ(zones[0].layers.size(), 2U);
    CHECK(zones[0].hatch->style == qicad::board::HatchStyle::Edge);
    CHECK(b.zoneFilled(*b.zones()));
    CHECK(zones[0].fill->mode == qicad::board::ZoneFillMode::Hatch);
    CHECK_EQ(*zones[0].fill->thermalGap, 0.5);
    CHECK_EQ(*zones[0].fill->thermalBridgeWidth, 0.5);
    CHECK(zones[0].fill->extra.empty());
    CHECK_EQ(b.filledPolygons(*b.zones()).at(0).shape.loops.at(0).edges.size(), 2U);
    CHECK(zones[1].keepout->tracks == qicad::board::KeepoutRule::NotAllowed);
    CHECK(zones[1].keepout->pads == qicad::board::KeepoutRule::Allowed);
    CHECK(zones[1].connectPads->mode == qicad::board::PadConnection::ThroughHoleOnly);

    const auto groups = all_of<qicad::GroupItem>(b.items());
    REQUIRE(groups.size() == 1U);
    CHECK_EQ(groups[0].members.size(), 2U);
    CHECK_EQ(*groups[0].locked, true);
}

TEST_CASE("board: items of several types keep document order") {
    const auto parsed = qicad::Board::parse(fixture("full.kicad_pcb"));
    REQUIRE_OK(parsed);
    const qicad::Board& b = *parsed;
    const std::vector<const qicad::board::Item*> found = b.items({qicad::board::ItemType::Segment, qicad::board::ItemType::Via}).pointers();
    std::vector<const qicad::board::Item*> expected;
    for (const auto& item : b.items()) {
        if (qicad::holdsAlternative<qicad::board::ItemOfType<qicad::board::ItemType::Segment>>(item) ||
            qicad::holdsAlternative<qicad::board::ItemOfType<qicad::board::ItemType::Via>>(item)) {
            expected.push_back(&item);
        }
    }
    REQUIRE(!found.empty());
    CHECK(found == expected);
    CHECK(b.items(std::vector<qicad::board::ItemType>{}).empty());
    CHECK(b.itemsIf([&](const qicad::board::Item& item) { return std::ranges::find(found, &item) != found.end(); }).pointers() == found);
    CHECK(b.itemsIf([](const qicad::board::Item&) { return false; }).empty());
}

TEST_CASE("board: items of one type are strongly typed") {
    const auto parsed = qicad::Board::parse(fixture("full.kicad_pcb"));
    REQUIRE_OK(parsed);
    const qicad::Board& b = *parsed;
    const auto segments = b.items<qicad::board::ItemType::Segment>();
    const auto expected = all_of<qicad::board::SegmentItem>(b.items());
    REQUIRE(!segments.empty());
    REQUIRE(segments.size() == expected.size());
    std::size_t i = 0;
    for (const qicad::board::SegmentItem& item : segments) {
        CHECK(item == expected.at(i++));
    }
    static_assert(std::is_same_v<qicad::board::ItemOfType<qicad::board::ItemType::Via>, qicad::board::ViaItem>);
    static_assert(std::is_same_v<qicad::board::ItemOfType<qicad::board::ItemType::Unrecognized>, qicad::Unrecognized>);
    CHECK_EQ(b.items<qicad::board::ItemType::FootprintInstance>().size(), all_of<qicad::board::FootprintInstanceItem>(b.items()).size());
}

TEST_CASE("board: setup and stackup") {
    const std::string body =
        "(setup\n"
        "  (stackup\n"
        "    (layer \"F.Mask\" (type \"Top Solder Mask\") (color \"Green\") (thickness 0.01) (material \"Liquid Ink\") (epsilon_r 3.3) "
        "(loss_tangent 0))\n"
        "    (layer \"F.Cu\" (type \"copper\") (thickness 0.035))\n"
        "    (layer \"dielectric 1\" (type \"prepreg\") (thickness 0.1 locked) (material \"FR4\") (epsilon_r 4.5) (loss_tangent 0.02)\n"
        "      addsublayer (thickness 0.2) (material \"FR4\") (epsilon_r 4.6) (loss_tangent 0.02) (future 1))\n"
        "    (copper_finish \"ENIG\") (dielectric_constraints no) (edge_connector bevelled) (castellated_pads yes) (edge_plating yes))\n"
        "  (pad_to_mask_clearance 0.05) (solder_mask_min_width 0.1) (pad_to_paste_clearance -0.01) (pad_to_paste_clearance_ratio -0.1)\n"
        "  (allow_soldermask_bridges_in_footprints yes)\n"
        "  (tenting front) (covering (front no) (back yes)) (capping no) (filling yes)\n"
        "  (zone_defaults (property (layer \"F.Cu\") (hatch_position (xy 0.5 0.25))) (property (layer \"F.Cu\") (hatch_position (xy 9 9))))\n"
        "  (aux_axis_origin 10 20) (grid_origin 1 2)\n"
        "  (pcbplotparams (outputdirectory \"gerbers/\")))";
    const auto b = qicad::Board::parse(board(body));
    REQUIRE_OK(b);
    REQUIRE(b->setup() && b->setup()->stackup);
    const auto& setup = *b->setup();
    const auto& stackup = *setup.stackup;
    REQUIRE(stackup.layers.size() == 3U);
    CHECK_EQ(*stackup.layers[0].properties.color, std::string("Green"));
    CHECK_EQ(*stackup.layers[0].properties.epsilonR, 3.3);
    const auto& dielectric = stackup.layers[2];
    CHECK_EQ(dielectric.name, std::string("dielectric 1"));
    CHECK(dielectric.properties.thicknessLocked);
    REQUIRE(dielectric.sublayers.size() == 1U);
    CHECK_EQ(*dielectric.sublayers[0].thickness, 0.2);
    CHECK(!dielectric.sublayers[0].thicknessLocked);
    CHECK_EQ(*dielectric.sublayers[0].epsilonR, 4.6);
    CHECK_EQ(dielectric.sublayers[0].extra.size(), 1U);  // kept in its own section
    CHECK(stackup.edgeConnector == qicad::board::EdgeConnector::Bevelled);
    CHECK(*stackup.castellatedPads);
    CHECK_EQ(*setup.padToPasteClearanceRatio, -0.1);
    CHECK(*setup.allowSoldermaskBridgesInFootprints);
    // The older flat form names the protected sides.
    CHECK((setup.tenting == qicad::board::ViaProtection{true, false, {}}));
    CHECK((setup.covering == qicad::board::ViaProtection{false, true, {}}));
    CHECK(!*setup.capping);
    CHECK(*setup.filling);
    CHECK((*setup.auxiliaryAxisOrigin == qicad::Point2d{10, 20}));
    // The first hatch phase for a layer applies; a later one is kept.
    REQUIRE(setup.zoneDefaults && setup.zoneDefaults->layerProperties.size() == 1U);
    CHECK((setup.zoneDefaults->layerProperties[0].hatchPosition == qicad::Point2d{0.5, 0.25}));
    CHECK_EQ(setup.zoneDefaults->extra.size(), 1U);
    CHECK_EQ(setup.extra.size(), 1U);

    const auto out = b->serialize();
    REQUIRE_OK(out);
    const std::string flat = test::flat(*out);
    CHECK(flat.find("(thickness 0.1 locked) (material \"FR4\") (epsilon_r 4.5) (loss_tangent 0.02) addsublayer (thickness 0.2)") != std::string::npos);
    CHECK(flat.find("(tenting (front yes) (back no))") != std::string::npos);
    CHECK(flat.find("(edge_connector bevelled)") != std::string::npos);
    CHECK(flat.find("(filling yes) (zone_defaults (property (layer \"F.Cu\") (hatch_position (xy 0.5 0.25)))") != std::string::npos);
    const auto again = qicad::Board::parse(*out);
    REQUIRE_OK(again);
    CHECK((again->setup() == b->setup()));

    // A stackup section member has a closed set of values.
    expectError(board("(setup (stackup (layer \"dielectric 1\" (dielectric_model wavy))))", "20261018"), qicad::ErrorCode::InvalidValue, "wavy");
    expectError(board("(setup (tenting sideways))"), qicad::ErrorCode::InvalidValue, "sideways");
}

TEST_CASE("board: drill tolerances and drill chart columns") {
    const auto b =
        qicad::Board::parse(board("(setup (drill_symbol_profile (name \"default\") (group_by diameter)\n"
                                  "  (tolerance (plated 0.08 0.04) (non_plated 0.05 0.05) (drill plated 0.8 -0.03 -0.03))))\n"
                                  "(drill_chart (uuid \"c1\") (layer \"Dwgs.User\") (column (id diameter) (justify right) (width 2))\n"
                                  "  (column (id tolerance) (hide yes)) (column_count 1) (cells (table_cell \"D\" (start 0 0) (end 5 2))))"));
    REQUIRE_OK(b);
    REQUIRE(b->setup() && b->setup()->drillTolerances);
    const auto& tolerances = *b->setup()->drillTolerances;
    CHECK_EQ(tolerances.entries.size(), 3U);
    // The input signs are ignored, and the last entry for a key is the one that resolves.
    const auto* overridden = tolerances.resolve(true, 0.8);
    REQUIRE(overridden);
    CHECK_EQ(overridden->plus, 0.03);
    CHECK_EQ(overridden->minus, 0.03);
    const auto* byClass = tolerances.resolve(true, 1.0);
    REQUIRE(byClass);
    CHECK_EQ(byClass->plus, 0.08);
    CHECK_EQ(byClass->minus, 0.04);
    const auto* unplated = tolerances.resolve(false, 1.0);
    REQUIRE(unplated);
    CHECK_EQ(unplated->plus, 0.05);
    // A class the profile says nothing about is unspecified.
    const auto only = qicad::Board::parse(board("(setup (drill_symbol_profile (tolerance (plated 0 0))))"));
    REQUIRE_OK(only);
    REQUIRE(only->setup()->drillTolerances);
    CHECK(!only->setup()->drillTolerances->resolve(false, 1.0));
    CHECK(only->setup()->drillTolerances->resolve(true, 1.0));
    // The chart's columns are typed, in display order.
    const auto chart = all_of<qicad::board::DrillChartItem>(b->items()).at(0);
    CHECK_EQ(chart.columns.size(), 2U);
    CHECK_EQ(chart.columns[0].id, std::string("diameter"));
    CHECK(chart.columns[0].justification == qicad::HorizontalJustification::Right);
    CHECK_EQ(chart.columns[0].width, 2.0);
    CHECK(!chart.columns[0].hidden);
    CHECK_EQ(chart.columns[1].id, std::string("tolerance"));
    CHECK(chart.columns[1].hidden);
    // The written format has no place for the tolerance list, so writing it is
    // refused, as the later-form refusals refuse the kept one.
    CHECK(!b->serialize());
}

TEST_CASE("board: custom pad primitives and padstacks") {
    const std::string body =
        "(footprint \"L:F\" (layer \"F.Cu\")\n"
        "  (pad \"1\" smd custom (at 0 0) (size 1 1) (layers \"F.Cu\")\n"
        "    (primitives\n"
        "      (gr_poly (pts (xy 0 0) (xy 1 0) (xy 1 1)) (width 0.1) (fill yes))\n"
        "      (gr_circle (end 0.5 0) (center 0 0) (stroke (width 0.2) (type solid)))\n"
        "      (gr_bbox (start 0 0) (end 1 1))\n"
        "      (gr_vector locked (start 0 0) (end 2 0) (width 0.3) (width 0.4) (layer \"F.Cu\") (uuid \"00000000-0000-0000-0000-000000000001\")))\n"
        "    (padstack (mode front_inner_back)\n"
        "      (layer \"Inner\" (shape roundrect) (size 0.8 0.8) (offset 0.1 0) (roundrect_rratio 0.25) (chamfer top_left) (zone_connect 2)\n"
        "        (thermal_bridge_width 0.3) (future 1))\n"
        "      (layer \"B.Cu\" (shape custom) (size 1 1) (primitives (gr_line (start 0 0) (end 1 0) (width 0.1)))))))";
    const auto b = qicad::Board::parse(board(body));
    REQUIRE_OK(b);
    const auto footprint = all_of<qicad::board::FootprintInstanceItem>(b->items()).at(0);
    const auto pad = all_of<qicad::board::PadItem>(footprint.footprint.items).at(0);
    REQUIRE(!pad.primitives.empty() && pad.primitives.size() == 4U);
    const auto& polygon = qicad::get<qicad::board::ShapeItem>((pad.primitives)[0]);
    CHECK(qicad::holdsAlternative<qicad::geo::BRep2d>(polygon.shape));
    CHECK_EQ(*polygon.stroke->width, 0.1);  // the direct width
    CHECK(!polygon.stroke->type);
    CHECK(qicad::get<qicad::board::ShapeItem>((pad.primitives)[1]).stroke->type == qicad::StrokeType::Solid);
    CHECK_EQ(qicad::get<qicad::Unrecognized>((pad.primitives)[2]).name(), std::string("gr_bbox"));
    const auto& vector = qicad::get<qicad::board::PadThermalVector>((pad.primitives)[3]);
    CHECK((vector.start == qicad::Point2d{0, 0} && vector.end == qicad::Point2d{2, 0}));
    CHECK(vector.extra.empty());  // its decoration changes nothing, so is dropped
    REQUIRE(pad.padstack && pad.padstack->layers.size() == 2U);
    CHECK(pad.padstack->mode == qicad::board::PadstackMode::FrontInnerBack);
    const auto& inner = pad.padstack->layers[0];
    CHECK_EQ(inner.name, std::string("Inner"));
    CHECK(inner.shape == qicad::board::PadShape::RoundRectangle);
    CHECK((*inner.size == qicad::Vector2d{0.8, 0.8}));
    CHECK((*inner.offset == qicad::Point2d{0.1, 0}));
    CHECK(inner.chamfer->topLeft);
    CHECK_EQ(*inner.zoneConnect, 2);
    CHECK_EQ(*inner.thermalBridgeWidth, 0.3);
    CHECK_EQ(inner.extra.size(), 1U);
    REQUIRE(!pad.padstack->layers[1].primitives.empty() && pad.padstack->layers[1].primitives.size() == 1U);

    const auto out = b->serialize();
    REQUIRE_OK(out);
    const std::string flat = test::flat(*out);
    CHECK(flat.find("(gr_poly (pts (xy 0 0) (xy 1 0) (xy 1 1)) (width 0.1) (fill yes))") != std::string::npos);
    CHECK(flat.find("(gr_circle (center 0 0) (end 0.5 0) (stroke (width 0.2) (type solid)))") != std::string::npos);
    CHECK(flat.find("(gr_vector (start 0 0) (end 2 0))") != std::string::npos);
    CHECK(flat.find("(padstack (mode front_inner_back) (layer \"Inner\" (shape roundrect) (size 0.8 0.8) (offset 0.1 0)") != std::string::npos);
    const auto again = qicad::Board::parse(*out);
    REQUIRE_OK(again);
    CHECK((all_of<qicad::board::PadItem>(all_of<qicad::board::FootprintInstanceItem>(again->items()).at(0).footprint.items).at(0) == pad));

    // A thermal vector is refused before the format that brought it.
    CHECK(!qicad::Board::parse(board("(footprint \"L:F\" (pad \"1\" smd custom (size 1 1) (primitives (gr_vector (start 0 0) (end 1 0)))))", "20230912")));

    // The simulation type is typed (and refused by the written format).
    const auto sim = qicad::Board::parse(board("(footprint \"L:F\" (pad \"1\" smd rect (sim_electrical_type sink)))", "20261018"));
    REQUIRE_OK(sim);
    CHECK(all_of<qicad::board::PadItem>(all_of<qicad::board::FootprintInstanceItem>(sim->items()).at(0).footprint.items).at(0).simulationElectricalType ==
          qicad::board::PadSimulationType::Sink);
    expectError(board("(footprint \"L:F\" (pad \"1\" smd rect (padstack (mode sideways))))"), qicad::ErrorCode::InvalidValue, "sideways");
}

TEST_CASE("board: via padstacks hold one diameter per layer") {
    const std::string via = "(via (at 0 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\")"
                            " (padstack (mode front_inner_back) (layer \"Inner\" (size 0.4)) (layer \"B.Cu\" (size 0.8))))";
    const auto b = qicad::Board::parse(board(via));
    REQUIRE_OK(b);
    const auto v = all_of<qicad::board::ViaItem>(b->items()).at(0);
    REQUIRE(v.padstack);
    CHECK(v.padstack->mode == qicad::board::PadstackMode::FrontInnerBack);
    CHECK((v.padstack->layers == std::vector<qicad::board::ViaPadstackLayer>{{"Inner", 0.4}, {"B.Cu", 0.8}}));
    CHECK(v.extra.empty());
    CHECK_EQ(*v.diameter("F.Cu"), 0.6);
    CHECK_EQ(*v.diameter("In3.Cu"), 0.4);
    CHECK_EQ(*v.diameter("B.Cu"), 0.8);

    const auto out = b->serialize();
    REQUIRE_OK(out);
    CHECK(test::flat(*out).find("(padstack (mode front_inner_back) (layer \"Inner\" (size 0.4)) (layer \"B.Cu\" (size 0.8)))") != std::string::npos);
    const auto again = qicad::Board::parse(*out);
    REQUIRE_OK(again);
    CHECK((all_of<qicad::board::ViaItem>(again->items()).at(0) == v));

    // Only circular diameters: no normal mode, pad members or size pairs.
    const auto padstack = [](const std::string& inside) {
        return "(via (at 0 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (padstack " + inside + "))";
    };
    expectError(board(padstack("(mode normal)")), qicad::ErrorCode::InvalidValue, "normal");
    expectError(board(padstack("(mode custom) (layer \"B.Cu\" (size 0.8) (shape rect))")), qicad::ErrorCode::InvalidValue, "via padstack");
    expectError(board(padstack("(mode custom) (layer \"B.Cu\" (size 0.8 0.8))")), qicad::ErrorCode::InvalidDimensions, "");
}

TEST_CASE("board: text, tables, images, dimensions and other board items") {
    const std::string body = R"(
        (gr_text "T" (at 1 2 90) (layer "F.SilkS" knockout) (uuid "t") (effects (font (size 1 1))) (render_cache "T" 0))
        (gr_text_box "box" (start 0 0) (end 10 5) (margins 0.5 0.5 0.5 0.5) (layer "F.SilkS") (uuid "b")
          (effects (font (size 1 1))) (border yes) (stroke (width 0.1) (type solid)))
        (table (column_count 2) (layer "F.SilkS")
          (border (external yes) (header yes) (stroke (width 0.12) (type solid)))
          (separators (rows yes) (cols no))
          (column_widths 10 20) (row_heights 5)
          (cells (table_cell "a" (start 0 0) (end 10 5) (margins 1 1 1 1) (span 1 1) (layer "F.SilkS") (uuid "c1") (effects (font (size 1 1))))
                 (table_cell "b" (start 10 0) (end 30 5) (span 1 1) (layer "F.SilkS") (uuid "c2") (effects (font (size 1 1))))))
        (image (at 5 5) (layer "F.Fab") (scale 0.5) (uuid "i") (data "iVBORw0KGgo=" "AAAA"))
        (dimension (type aligned) (layer "Dwgs.User") (uuid "d") (pts (xy 0 0) (xy 10 0)) (height 2)
          (gr_text "10 mm" (at 5 -2) (layer "Dwgs.User") (uuid "dt") (effects (font (size 1 1))))
          (format (prefix "") (suffix "") (units 3) (units_format 1) (precision 4) (suppress_zeroes yes))
          (style (thickness 0.1) (arrow_length 1.27) (text_position_mode 0) (arrow_direction outward) (extension_height 0.58642)
            (extension_offset 0.5) (keep_text_aligned yes)))
        (dimension 12.7 (width 0.15) (layer "Dwgs.User"))
        (target x (at 1 1) (size 3) (width 0.1) (layer "Edge.Cuts") (uuid "tg"))
        (generated (uuid "g") (type tuning_pattern) (name "Tuning") (layer "F.Cu") (corner_radius_percent 80) (members "s1" "s2"))
        (embedded_fonts no)
        (embedded_files (file (name "f.ttf") (type font) (data |AAAA|) (checksum "ABCD"))))";
    const auto b = qicad::Board::parse(board(body));
    REQUIRE_OK(b);
    const auto text = all_of<qicad::board::TextItem>(b->items()).at(0);
    CHECK(text.knockout);
    CHECK_EQ(text.position().angle, qicad::Angled::degrees(90.0));
    CHECK_EQ(text.extra.size(), 1U);  // the render cache is kept
    const auto box = all_of<qicad::board::TextBoxItem>(b->items()).at(0);
    CHECK((*box.end == qicad::Point2d{10, 5}));
    CHECK((*box.margins == qicad::Margins{0.5, 0.5, 0.5, 0.5}));
    CHECK(*box.border);
    const auto table = all_of<qicad::board::TableItem>(b->items()).at(0);
    CHECK_EQ(*table.columnCount, 2);
    CHECK(*table.border->external);
    CHECK(!*table.separators->cols);
    CHECK((table.columnWidths == std::vector<double>{10, 20}));
    REQUIRE(table.cells.size() == 2U);
    CHECK_EQ(table.cells[1].text.text, std::string("b"));
    CHECK((*table.cells[0].span == qicad::CellSpan{1, 1}));
    const auto image = all_of<qicad::board::ImageItem>(b->items()).at(0);
    CHECK_EQ(*image.scale, 0.5);
    CHECK(!image.dataDelimited);
    CHECK((image.data == qicad::StringList{"iVBORw0KGgo=", "AAAA"}));
    const auto dims = all_of<qicad::board::DimensionItem>(b->items());
    REQUIRE(dims.size() == 1U);
    CHECK(dims[0].type == qicad::board::DimensionType::Aligned);
    CHECK_EQ(*dims[0].height, 2.0);
    CHECK_EQ(dims[0].text->text.text, std::string("10 mm"));
    CHECK_EQ(*dims[0].format->precision, 4);
    CHECK(dims[0].style->arrowDirection == qicad::board::ArrowDirection::Outward);
    CHECK_EQ(rawLists(b->items(), "dimension").size(), 1U);  // the pre-typed form is kept
    CHECK(all_of<qicad::board::TargetItem>(b->items()).at(0).shape == qicad::board::TargetShape::X);
    const auto generated = all_of<qicad::board::GeneratedItem>(b->items()).at(0);
    CHECK_EQ(generated.type, std::string("tuning_pattern"));
    CHECK_EQ(generated.members.size(), 2U);
    CHECK_EQ(generated.extra.size(), 1U);  // the generator's settings
    CHECK(!*b->embeddedFonts());
    REQUIRE(!b->embeddedFiles().empty() && b->embeddedFiles().size() == 1U);
    CHECK(qicad::get<qicad::EmbeddedFile>(b->embeddedFiles().at(0)).type == qicad::EmbeddedFileType::Font);

    const auto out = b->serialize();
    REQUIRE_OK(out);
    const std::string flat = test::flat(*out);
    CHECK(flat.find("(layer \"F.SilkS\" knockout)") != std::string::npos);
    CHECK(flat.find("(generated (uuid \"g\") (type tuning_pattern) (name \"Tuning\") (layer \"F.Cu\") (corner_radius_percent 80) (members \"s1\" \"s2\"))") !=
          std::string::npos);
    CHECK(flat.find("(embedded_files (file (name \"f.ttf\") (type font) (data | AAAA |) (checksum \"ABCD\")))") != std::string::npos);
    const auto again = qicad::Board::parse(*out);
    REQUIRE_OK(again);
    CHECK((again->items() == b->items()));
    CHECK((again->embeddedFiles() == b->embeddedFiles()));

    expectError(board("(target circle (at 0 0))"), qicad::ErrorCode::InvalidValue, "circle");
    expectError(board("(dimension (type spiral) (layer \"F.Fab\"))"), qicad::ErrorCode::InvalidValue, "spiral");
    expectError(board("(table (column_count 1))"), qicad::ErrorCode::MissingRequiredField, "cells");
}

TEST_CASE("board: round trip is lossless") {
    const auto first = qicad::Board::parse(fixture("full.kicad_pcb"));
    REQUIRE_OK(first);
    const auto text = first->serialize();
    REQUIRE_OK(text);
    const auto second = qicad::Board::parse(*text);
    REQUIRE_OK(second);
    CHECK(*first == *second);
    // Serializing again is stable.
    const auto again = second->serialize();
    REQUIRE_OK(again);
    CHECK_EQ(*again, *text);
    CHECK(text->starts_with("# Hand-written test board"));
    CHECK(text->find("(version 20260206)") != std::string::npos);
}

TEST_CASE("board: outer copper showing through the mask keeps both its layers") {
    const std::string header =
        "(kicad_pcb (version 20260206) (generator \"test\")\n"
        "  (layers (0 \"F.Cu\" signal) (4 \"In1.Cu\" signal) (2 \"B.Cu\" signal) (1 \"F.Mask\" user) (3 \"B.Mask\" user))\n"
        "  (net 0 \"\") (net 1 \"GND\")\n";
    const auto board = qicad::Board::parse(
        header +
        "  (segment (start 1 1) (end 5 1) (width 0.2) (layers \"F.Cu\" \"F.Mask\") (solder_mask_margin 0.05) (net \"GND\") (uuid \"00000000-0000-4000-8000-000000000001\"))\n"
        "  (arc (start 1 2) (mid 3 3) (end 5 2) (width 0.2) (layers \"B.Cu\" \"B.Mask\") (net \"GND\") (uuid \"00000000-0000-4000-8000-000000000002\"))\n"
        "  (gr_line (start 1 4) (end 5 4) (stroke (width 0.2) (type solid)) (layers \"F.Cu\" \"F.Mask\") (uuid \"00000000-0000-4000-8000-000000000003\"))\n"
        "  (gr_line (start 1 5) (end 5 5) (stroke (width 0.2) (type solid)) (layer \"F.Cu\") (uuid \"00000000-0000-4000-8000-000000000004\")))");
    REQUIRE_OK(board);
    const auto segments = all_of<qicad::board::SegmentItem>(board->items());
    REQUIRE(segments.size() == 1);
    CHECK_EQ(segments[0].layer(), std::string("F.Cu"));
    CHECK(segments[0].maskLayer == std::optional<std::string>("F.Mask"));
    CHECK(segments[0].solderMaskMargin == std::optional<double>(0.05));
    CHECK(segments[0].extra.empty());
    const auto arcs = all_of<qicad::board::TrackArcItem>(board->items());
    REQUIRE(arcs.size() == 1);
    CHECK_EQ(arcs[0].layer(), std::string("B.Cu"));
    CHECK(arcs[0].maskLayer == std::optional<std::string>("B.Mask"));
    const auto graphics = all_of<qicad::board::ShapeItem>(board->items());
    REQUIRE(graphics.size() == 2);
    CHECK(graphics[0].maskLayer == std::optional<std::string>("F.Mask"));
    // The usual one layer opens nothing.
    CHECK(!graphics[1].maskLayer.has_value());
    const auto text = board->serialize();
    REQUIRE_OK(text);
    CHECK(text->find("(layers \"F.Cu\" \"F.Mask\")\n    (solder_mask_margin 0.05)") != std::string::npos);
    CHECK(text->find("(layers \"B.Cu\" \"B.Mask\")") != std::string::npos);
    CHECK(text->find("(layer \"F.Cu\")") != std::string::npos);
    const auto again = qicad::Board::parse(*text);
    REQUIRE_OK(again);
    CHECK(*again == *board);
    // Inner copper names no mask, and one side's copper shows through no other side's.
    for (const std::string layers : {"\"In1.Cu\" \"F.Mask\"", "\"F.Cu\" \"B.Mask\"", "\"F.Cu\" \"F.Mask\" \"F.Paste\""}) {
        const auto refused = qicad::Board::parse(header + "  (segment (start 1 1) (end 5 1) (width 0.2) (layers " + layers + ") (net \"GND\")))");
        CHECK(!refused.has_value());
    }
}

TEST_CASE("board: a 2022 board is converted to the current format") {
    const auto parsed = qicad::Board::parse(fixture("legacy.kicad_pcb"));
    REQUIRE_OK(parsed);
    const qicad::Board& b = *parsed;
    CHECK_EQ(b.version(), 20221018);  // the source version
    CHECK_EQ(qicad::get<std::string>(b.pageSetup()->size), std::string("A4"));
    CHECK(b.pageSetup()->portrait);
    CHECK_EQ(b.properties().at(0).value, std::string("a|b"));  // '|' allowed before 20240706

    const auto footprint = all_of<qicad::board::FootprintInstanceItem>(b.items()).at(0);
    CHECK_EQ(footprint.footprint.libraryId, std::string("Lib:Old"));
    CHECK_EQ(*footprint.uuid(), qicad::Uuid("5A1B2C3D"));  // from tstamp
    CHECK_EQ(footprint.locked(), true);                   // bare keyword
    // (at 10 20 180) becomes a unit-scale transform.
    CHECK((footprint.transform().position == qicad::Point2d{10, 20}));
    CHECK_EQ(footprint.transform().angle, qicad::Angled::degrees(180.0));
    CHECK((footprint.transform().scale == qicad::Point2d{1, 1}));
    // Text keeps its local position; its absolute legacy angle becomes
    // relative to the footprint rotation.
    const auto texts = all_of<qicad::board::FootprintText>(footprint.footprint.items);
    REQUIRE(texts.size() == 2U);
    CHECK((texts[0].position == qicad::geo::RigidTransform{{1, 0}, qicad::Angled::degrees(-180.0)}));
    CHECK((texts[1].position == qicad::geo::RigidTransform{{0, 2}, qicad::Angled::degrees(-90.0)}));
    CHECK_EQ(*texts[0].attributes.text.hidden, true);
    CHECK_EQ(*texts[0].attributes.text.font.bold, true);
    // Other children keep their local coordinates.
    CHECK((qicad::get<qicad::geo::Line2d>(all_of<qicad::board::ShapeItem>(footprint.footprint.items).at(0).shape).start == qicad::Point2d{-1, 0}));
    // A footprint zone is mapped from board coordinates into the footprint frame.
    const auto footprintZone = all_of<qicad::board::ZoneItem>(footprint.footprint.items).at(0);
    const auto& outline = footprintZone.polygons.at(0).shape.loops.at(0).edges;
    REQUIRE(outline.size() == 2U);
    CHECK((qicad::get<qicad::geo::Line2d>(outline[0]) == qicad::geo::Line2d{{0, 0}, {-2, 0}}));
    CHECK((qicad::get<qicad::geo::Line2d>(outline[1]) == qicad::geo::Line2d{{-2, 0}, {-2, -1}}));
    CHECK_EQ(footprintZone.net->name, std::string("GND"));  // (net 1) resolved

    const auto pad = all_of<qicad::board::PadItem>(footprint.footprint.items).at(0);
    CHECK_EQ(pad.net->name, std::string("GND"));  // (net 1 GND) validated
    CHECK_EQ(pad.locked(), true);                  // (locked)
    CHECK_EQ(all_of<qicad::board::SegmentItem>(b.items()).at(0).net->name, std::string("GND"));
    const auto via = all_of<qicad::board::ViaItem>(b.items()).at(0);
    CHECK_EQ(via.net->name, std::string("GND"));
    CHECK_EQ(*via.free, true);
    CHECK_EQ(via.locked(), true);                                                           // (locked true)
    CHECK_EQ(all_of<qicad::board::ZoneItem>(b.items()).at(0).net->name, std::string(""));  // net 0
    CHECK_EQ(*all_of<qicad::GroupItem>(b.items()).at(0).uuid, qicad::Uuid("5A1B2C42"));    // from id

    const auto out = b.serialize();
    REQUIRE_OK(out);
    CHECK(out->find("(version 20260206)") != std::string::npos);  // upgraded on save
    CHECK(out->find("(version 20221018)") == std::string::npos);
    // The written format places footprints with `at`, in its own frame.
    CHECK(out->find("(at 10 20 180)") != std::string::npos);
    CHECK(out->find("(transform") == std::string::npos);
    CHECK(out->find("tstamp") == std::string::npos);
    CHECK(out->find("(uuid \"5A1B2C3D\")") != std::string::npos);
    CHECK(out->find("(net \"GND\")") != std::string::npos);
    CHECK(out->find("(net 1)") == std::string::npos);
    CHECK(out->find("(net 1 \"GND\")") != std::string::npos);  // the board definition
    CHECK(out->find("(locked yes)") != std::string::npos);
    CHECK(out->find("(id ") == std::string::npos);
    const auto reread = qicad::Board::parse(*out);
    REQUIRE_OK(reread);
    // Converting again is the identity.
    qicad::Board expected{b};
    REQUIRE_OK(expected.transaction("Edit", [](auto& m) { m.setVersion(qicad::board::versions::current); }));
    CHECK(*reread == expected);
}

TEST_CASE("board: a 2020 board converts page, module, legacy arcs and widths") {
    const auto parsed = qicad::Board::parse(fixture("legacy_2020.kicad_pcb"));
    REQUIRE_OK(parsed);
    CHECK_EQ(qicad::get<std::string>(parsed->pageSetup()->size), std::string("A4"));            // from page
    const auto footprint = all_of<qicad::board::FootprintInstanceItem>(parsed->items()).at(0);  // from module
    CHECK_EQ(footprint.footprint.libraryId, std::string("Lib:Arc"));
    // Legacy (start C) (end S) (angle A): S is kept as the start, and the
    // mid and end points are S rotated about C by A/2 and A (positive is
    // clockwise on screen, since Y grows downward).
    const auto arc = all_of<qicad::board::ShapeItem>(parsed->items()).at(0);
    REQUIRE(qicad::holdsAlternative<qicad::geo::Arc2d>(arc.shape));
    const auto boardArc = qicad::detail::arcPoints(qicad::get<qicad::geo::Arc2d>(arc.shape));
    CHECK((boardArc.start == qicad::Point2d{1, 0}));
    CHECK(near(boardArc.mid.x(), 0.707107) && near(boardArc.mid.y(), 0.707107));
    CHECK((boardArc.end == qicad::Point2d{0, 1}));
    const auto footprintArc = all_of<qicad::board::ShapeItem>(footprint.footprint.items).at(0);
    const auto footprintPoints = qicad::detail::arcPoints(qicad::get<qicad::geo::Arc2d>(footprintArc.shape));
    CHECK((footprintPoints.start == qicad::Point2d{2, 0}));
    CHECK(near(footprintPoints.mid.x(), 1.414214) && near(footprintPoints.mid.y(), -1.414214));  // negative sweep kept signed
    CHECK((footprintPoints.end == qicad::Point2d{0, -2}));
    // Legacy (width W) becomes a solid stroke of that width.
    REQUIRE(arc.stroke.has_value());
    CHECK_EQ(*arc.stroke->width, 0.1);
    CHECK(arc.stroke->type == qicad::StrokeType::Solid);
    CHECK(arc.extra.empty());
    CHECK_EQ(*footprintArc.stroke->width, 0.12);
    CHECK(footprintArc.stroke->type == qicad::StrokeType::Solid);
    // Tracks keep their own width member.
    CHECK_EQ(*all_of<qicad::board::SegmentItem>(parsed->items()).at(0).width, 0.25);
    const auto out = parsed->serialize();
    REQUIRE_OK(out);
    CHECK(out->find("(paper \"A4\")") != std::string::npos);
    CHECK(out->find("(angle") == std::string::npos);
    CHECK(out->find("(mid 0.707107 0.707107)") != std::string::npos);
    CHECK(test::flat(*out).find("(stroke (width 0.1) (type solid))") != std::string::npos);
    // The width rule ends before 20211229, and a legacy graphic cannot have both.
    const auto before = qicad::Board::parse(board("(gr_line (start 0 0) (end 1 0) (width 0.2))", "20211228"));
    REQUIRE_OK(before);
    CHECK(all_of<qicad::board::ShapeItem>(before->items()).at(0).stroke->type == qicad::StrokeType::Solid);
    const auto after = qicad::Board::parse(board("(gr_line (start 0 0) (end 1 0) (width 0.2))", "20211229"));
    REQUIRE_OK(after);
    CHECK(!all_of<qicad::board::ShapeItem>(after->items()).at(0).stroke.has_value());
    expectError(board("(gr_line (start 0 0) (end 1 0) (width 0.2) (stroke (width 0.2)))", "20211228"), qicad::ErrorCode::DuplicateEntry,
                "cannot also have (stroke");
    // The arc boundary is inclusive: 20210925 is still legacy, 20210926 is not.
    CHECK(qicad::Board::parse(board("(gr_arc (start 0 0) (end 1 0) (angle 90))", "20210925")).has_value());
    expectError(board("(gr_arc (start 0 0) (end 1 0) (angle 90))", "20210926"), qicad::ErrorCode::MissingRequiredField, "(mid ...)");
    expectError(board("(gr_arc (start 0 0) (mid 1 1) (end 1 0))", "20210925"), qicad::ErrorCode::InvalidValue, "legacy centre/start/angle");
}

TEST_CASE("board: legacy forms are selected by the declared version") {
    using qicad::ErrorCode;
    expectError(board("(page A4)"), ErrorCode::InvalidValue, "spelling before format 20200512");
    expectError(board("(paper \"A4\")", "20200101"), ErrorCode::InvalidValue, "begins at format 20200512");
    // Either footprint spelling is accepted at any version, also unversioned.
    CHECK(qicad::Board::parse(board("(module \"L:F\")")).has_value());
    CHECK(qicad::Board::parse(board("(footprint \"L:F\")", "20201101")).has_value());
    CHECK(qicad::Board::parse("(kicad_pcb (module \"L:F\"))").has_value());
    // Net references.
    expectError(board("(segment (start 0 0) (end 1 1) (net 1 \"GND\"))"), ErrorCode::InvalidDimensions, "segment[0]/net");
    expectError(board("(segment (start 0 0) (end 1 1) (net \"GND\"))", "20250101"), ErrorCode::TypeMismatch, "expected an integer");
    expectError(board("(segment (start 0 0) (end 1 1) (net 7))", "20250101"), ErrorCode::InvalidValue, "net code 7 is not defined");
    expectError(board("(footprint \"L:F\" (pad \"1\" smd rect (net 1)))", "20250101"), ErrorCode::InvalidDimensions, "(net CODE NAME)");
    expectError(board("(footprint \"L:F\" (pad \"1\" smd rect (net 1 \"VCC\")))", "20250101"), ErrorCode::InvalidValue, "is \"GND\" on the board");
    // A current board names nets; digits are a name, not a code.
    const auto named = qicad::Board::parse(board("(segment (start 0 0) (end 1 1) (net 1))"));
    REQUIRE_OK(named);
    CHECK_EQ(all_of<qicad::board::SegmentItem>(named->items()).at(0).net->name, std::string("1"));
    // Footprint placement: either form is accepted for recovery, and the
    // version chooses how the children are read.
    const auto currentAt = qicad::Board::parse(board("(footprint \"L:F\" (at 1 2 90) (fp_text user \"t\" (at 0 0 90) (layer \"F.Fab\")))", "20260616"));
    REQUIRE_OK(currentAt);
    const auto currentFootprint = all_of<qicad::board::FootprintInstanceItem>(currentAt->items()).at(0);
    CHECK((currentFootprint.transform().position == qicad::Point2d{1, 2}));
    CHECK_EQ(all_of<qicad::board::FootprintText>(currentFootprint.footprint.items).at(0).position.angle,
             qicad::Angled::degrees(90.0));  // unchanged
    const auto legacyTransform =
        qicad::Board::parse(board("(footprint \"L:F\" (transform (translate 1 2) (rotate 90) (scale 1 1)) (fp_text user \"t\" (at 0 0 90) "
                                  "(layer \"F.Fab\")))",
                                  "20250101"));
    REQUIRE_OK(legacyTransform);
    const auto legacyFootprint = all_of<qicad::board::FootprintInstanceItem>(legacyTransform->items()).at(0);
    CHECK_EQ(legacyFootprint.transform().angle, qicad::Angled::degrees(90.0));
    CHECK_EQ(all_of<qicad::board::FootprintText>(legacyFootprint.footprint.items).at(0).position.angle,
             qicad::Angled::degrees(0.0));  // made relative
    // A legacy footprint's transform is kept exactly, scale included...
    const auto scaled = qicad::Board::parse(board("(footprint \"L:F\" (transform (translate 0 0) (rotate 0) (scale 2 2)))", "20250101"));
    REQUIRE_OK(scaled);
    CHECK((all_of<qicad::board::FootprintInstanceItem>(scaled->items()).at(0).transform().scale == qicad::Point2d{2, 2}));
    // ...but `at` placement cannot express the scale, so it is not written.
    const auto unscaled = scaled.value().serialize();
    REQUIRE(!unscaled);
    CHECK(unscaled.error().code == ErrorCode::ConversionRefused);
    expectError(board("(footprint \"L:F\" (at 0 0) (transform (translate 0 0) (rotate 0) (scale 1 1)))"), ErrorCode::DuplicateEntry, "not both");
}

TEST_CASE("board: footprints are written with at placement in its frame") {
    using qicad::ErrorCode;
    // Read in the transform frame (20260616): children are footprint-relative.
    const auto b = qicad::Board::parse(board(R"((footprint "L:F" (version 20260616)
        (transform (translate 10 20) (rotate 90) (scale 1 1))
        (fp_text user "t" (at 1 0 30) (layer "F.Fab"))
        (property "Value" "v" (at 0 0 0) (layer "F.Fab"))
        (zone (layer "F.Cu") (polygon (pts (xy 1 0) (xy 1 1) (xy 0 1))))))"));
    REQUIRE_OK(b);
    const auto text = b->serialize(qicad::WriteOptions{.allowVersionDowngrade = true});
    REQUIRE_OK(text);
    CHECK(text->find("(at 10 20 90)") != std::string::npos);
    CHECK(text->find("(at 1 0 120)") != std::string::npos);  // text angles become absolute
    CHECK(text->find("(at 0 0 90)") != std::string::npos);
    CHECK(test::flat(*text).find("(xy 10 19) (xy 11 19) (xy 11 20)") != std::string::npos);  // zone in board coordinates
    CHECK(text->find("(version 20260616)") == std::string::npos);                          // the board version governs
    // Reading it back gives the same footprint (its own version aside).
    const auto reread = qicad::Board::parse(*text);
    REQUIRE_OK(reread);
    auto footprint = all_of<qicad::board::FootprintInstanceItem>(b->items()).at(0);
    footprint.footprint.version.reset();
    CHECK(all_of<qicad::board::FootprintInstanceItem>(reread->items()).at(0) == footprint);

    // A footprint newer than the written format is a downgrade.
    const auto refused = b->serialize();
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::UnsupportedVersion);

    // Content whose frame under `at` is unspecified cannot be mapped.
    const auto boxed = qicad::Board::parse(board(R"((footprint "L:F" (version 20260616)
        (transform (translate 10 20) (rotate 90) (scale 1 1)) (fp_text_box "x" (start 0 0) (end 1 1))))"));
    REQUIRE_OK(boxed);
    const auto unmapped = boxed->serialize(qicad::WriteOptions{.allowVersionDowngrade = true});
    REQUIRE(!unmapped);
    CHECK(unmapped.error().code == ErrorCode::ConversionRefused);
    CHECK(unmapped.error().message.find("fp_text_box") != std::string::npos);
}

TEST_CASE("board: a pad's angle is absolute at every version") {
    for (const std::string placement : {"(at 10 20 90)", "(version 20260616) (transform (translate 10 20) (rotate 90) (scale 1 1))"}) {
        const auto b = qicad::Board::parse(board("(footprint \"L:F\" " + placement + R"(
            (pad "1" smd rect (at 1 0 90) (size 2 1) (layers "F.Cu"))
            (pad "2" smd rect (at 2 0) (size 2 1) (layers "F.Cu"))))"));
        REQUIRE_OK(b);
        const auto pads = all_of<qicad::board::PadItem>(all_of<qicad::board::FootprintInstanceItem>(b->items()).at(0).footprint.items);
        REQUIRE(pads.size() == 2U);
        // Positions stay footprint-relative; angles become relative to the footprint.
        CHECK((pads[0].position().position == qicad::Point2d{1, 0}));
        CHECK_EQ(pads[0].position().angle, qicad::Angled::degrees(0.0));
        // An omitted angle is absolute zero, not the footprint's.
        CHECK_EQ(pads[1].position().angle, qicad::Angled::degrees(-90.0));

        // Written back absolute, and read back the same.
        const auto text = b->serialize(qicad::WriteOptions{.allowVersionDowngrade = true});
        REQUIRE_OK(text);
        CHECK(text->find("(at 1 0 90)") != std::string::npos);
        const auto reread = qicad::Board::parse(*text);
        REQUIRE_OK(reread);
        const auto again = all_of<qicad::board::PadItem>(all_of<qicad::board::FootprintInstanceItem>(reread->items()).at(0).footprint.items);
        CHECK(again == pads);
    }
}

TEST_CASE("board: later milestones are read but not written") {
    using qicad::ErrorCode;
    const auto expectRefused = [](const std::string& body, const std::string& what) {
        const auto b = qicad::Board::parse(board(body, "20261018"));
        if (!b) {
            test::fail(__FILE__, __LINE__, "could not read: " + b.error().message);
            return;
        }
        const auto r = b->serialize(qicad::WriteOptions{.validation = qicad::Validation::Lenient, .allowVersionDowngrade = true});
        if (r || r.error().code != ErrorCode::ConversionRefused || r.error().message.find(what) == std::string::npos) {
            test::fail(__FILE__, __LINE__, "expected a refusal mentioning " + what + " for: " + body);
        }
    };
    expectRefused("(gr_ellipse (center 0 0) (major_radius 5) (minor_radius 3) (rotation_angle 30))", "20260508");
    expectRefused("(net_chains (net_chain (name \"c\")))", "20260512");
    expectRefused("(zone (fill yes (mode thieving)) (polygon (pts (xy 0 0))))", "20260513");
    expectRefused("(constraint (type coincident))", "20260624");
    expectRefused("(grid_item xy (at 0 0))", "20260728");
    expectRefused("(drill_chart (layer \"Dwgs.User\") (cells))", "20260901");
    expectRefused("(drill_map (layer \"Dwgs.User\") (span all))", "20260901");
    expectRefused("(footprint \"L:F\" (height 1.75))", "20261017");
    expectRefused("(image (at 0 0) (layer \"F.Fab\") (rotate 90) (data \"AAAA\"))", "20261025");
    expectRefused("(image (at 0 0) (layer \"F.Fab\") (opacity 0.5) (data \"AAAA\"))", "20261025");
    expectRefused("(stackup_table (layer \"F.Fab\") (cells))", "20261030");
    expectRefused("(setup (drill_symbol_profile (freeze_assignments yes) (tolerance (plated 0.08 0.04) (drill plated 0.8 0.03 0.03))))", "20261217");
    expectRefused(
        "(footprint \"L:F\" (fp_ellipse (center 0 0) (major_radius 5) (minor_radius 3) "
        "(rotation_angle 0)))",
        "20260508");
    // Without the later forms, a 20261018 board converts once downgrading is allowed.
    const auto plain = qicad::Board::parse(board("(gr_line (start 0 0) (end 1 0))", "20261018"));
    REQUIRE_OK(plain);
    CHECK(!plain->serialize());
    CHECK(plain->serialize(qicad::WriteOptions{.allowVersionDowngrade = true}).has_value());
}

TEST_CASE("board: barcodes, constraints, grid items, and drill charts and maps") {
    const auto b = qicad::Board::parse(board(R"((gr_line (start 0 0) (end 10 0) (uuid "l1"))
        (barcode (locked yes) (at 5 6 90) (layer "F.SilkS") (size 4 4) (text "ABC") (text_height 1) (type qr) (ecc_level M)
          (hide no) (knockout yes) (margins 0.5 0.5) (uuid "b1"))
        (constraint (type fixed_length) (uuid "k1") (members (member "l1" whole) (member "gone" vertex 2)) (value 10) (driving no))
        (grid_item polar (at 1 2) (extent 20 360) (spacing 1 15) (angle 30) (priority 1) (tick_interval 5)
          (affects (cursor yes) (routing no) (placement yes)) (locked no) (uuid "g1"))
        (drill_chart (uuid "c1") (layer "Dwgs.User") (units mm) (column_count 1) (cells (table_cell "D" (start 0 0) (end 5 2))))
        (drill_map (uuid "m1") (layer "Dwgs.User") (offset 3 4) (size 2) (span "F.Cu" "B.Cu" backdrill npth) (outline_slots yes) (guide_cross no))
        (footprint "L:F" (at 0 0) (barcode (at 1 1 0) (layer "F.SilkS") (text "X") (type code128) (uuid "fb"))
          (fp_line (start 0 0) (end 1 0) (layer "F.SilkS") (uuid "fl"))
          (constraint (type horizontal) (uuid "fk") (members (member "fl" start)))))",
                                             "20261018"));
    REQUIRE_OK(b);
    const auto barcode = all_of<qicad::board::BarcodeItem>(b->items()).at(0);
    CHECK(barcode.type == qicad::board::BarcodeType::Qr);
    CHECK(barcode.eccLevel == qicad::board::BarcodeEccLevel::M);
    CHECK((barcode.size == qicad::Vector2d{4, 4}));
    CHECK(barcode.text == "ABC");
    CHECK(barcode.knockout == true);
    const auto constraint = all_of<qicad::board::ConstraintItem>(b->items()).at(0);
    CHECK(constraint.type == qicad::board::ConstraintType::FixedLength);
    REQUIRE(constraint.members.size() == 2);
    CHECK(constraint.members[1].item == qicad::Uuid("gone"));  // dangling, kept
    CHECK(constraint.members[1].anchor == qicad::board::ConstraintAnchor::Vertex);
    CHECK(constraint.members[1].vertexIndex == 2);
    CHECK(constraint.value == 10.0);
    CHECK(constraint.driving == false);
    const auto grid = all_of<qicad::board::GridItem>(b->items()).at(0);
    CHECK(grid.kind == qicad::board::GridKind::Polar);
    CHECK((grid.extent == qicad::Vector2d{20, 360}));
    CHECK(grid.tickInterval == 5);
    CHECK(grid.affects->routing == false);
    const auto chart = all_of<qicad::board::DrillChartItem>(b->items()).at(0);
    CHECK(chart.cells.size() == 1);
    CHECK(chart.extra.size() == 1);  // the generator's units
    CHECK(all_of<qicad::board::TableItem>(b->items()).empty());
    const auto map = all_of<qicad::board::DrillMapItem>(b->items()).at(0);
    CHECK(map.span.startLayer == "F.Cu");
    CHECK(map.span.backdrill);
    CHECK(map.span.npth);
    CHECK((map.position().position == qicad::Point2d{3, 4}));
    const auto footprint = all_of<qicad::board::FootprintInstanceItem>(b->items()).at(0).footprint;
    CHECK(all_of<qicad::board::BarcodeItem>(footprint.items).at(0).type == qicad::board::BarcodeType::Code128);
    CHECK(all_of<qicad::board::ConstraintItem>(footprint.items).at(0).members.at(0).anchor == qicad::board::ConstraintAnchor::Start);

    // Malformed members are refused.
    expectError(board("(constraint (type coincident) (members (member \"a\" start 1)))", "20261018"), qicad::ErrorCode::InvalidValue, "vertex");
    expectError(board("(barcode (type ean))", "20261018"), qicad::ErrorCode::InvalidValue, "ean");

    // One that isn't turned is written with its angle all the same: KiCad can't read it without.
    const auto level = qicad::Board::parse(board(R"((barcode (at 5 6) (layer "F.SilkS") (size 4 3) (text "ABC") (text_height 1) (type qr) (uuid "b1")))"));
    REQUIRE_OK(level);
    const auto levelText = level->serialize();
    REQUIRE(levelText.has_value());
    CHECK(levelText->find("(at 5 6 0)") != std::string::npos);

    // Barcodes are in the written format and are written back as read.
    const auto current = qicad::Board::parse(board(R"((barcode (at 5 6 90) (layer "F.SilkS") (size 4 3) (text "ABC") (text_height 1) (type datamatrix)
        (hide no) (knockout no) (margins 0.5 0.25) (uuid "b1")))"));
    REQUIRE_OK(current);
    const auto text = current->serialize();
    REQUIRE_OK(text);
    CHECK(test::flat(*text).find("(barcode (at 5 6 90) (layer \"F.SilkS\") (size 4 3) (text \"ABC\") (text_height 1) (type datamatrix) (hide no) "
                                 "(knockout no) (margins 0.5 0.25) (uuid \"b1\"))") != std::string::npos);
    const auto reread = qicad::Board::parse(*text);
    REQUIRE_OK(reread);
    CHECK(all_of<qicad::board::BarcodeItem>(reread->items()) == all_of<qicad::board::BarcodeItem>(current->items()));
}

TEST_CASE("board: images turn and fade") {
    // Six pixels by three, at the 300 per inch of one that says nothing.
    const std::string png = "iVBORw0KGgoAAAANSUhEUgAAAAYAAAADCAAAAACVaiEnAAAAC0lEQVR4nGNgwAIAABUAAapll8QAAAAASUVORK5CYII=";
    const auto read = [&](const std::string& members) {
        return qicad::Board::parse(board("(image (at 10 20) (layer \"F.Fab\") " + members + " (data \"" + png + "\"))", "20261025"));
    };
    const auto b = read("(rotate 90) (scale 2) (opacity 1.5)");
    REQUIRE_OK(b);
    const auto image = all_of<qicad::board::ImageItem>(b->items()).at(0);
    CHECK_EQ(image.position().angle, qicad::Angled::degrees(90.0));
    CHECK((image.position().position == qicad::Point2d{10, 20}));
    CHECK(image.opacity == 1.0);  // clamped
    const auto box = image.boundingBox(qicad::Environment{});
    REQUIRE_OK(box);
    const double pixel = 2 * 25.4 / 300;
    CHECK(near(box->max().x() - box->min().x(), 3 * pixel));
    CHECK(near(box->max().y() - box->min().y(), 6 * pixel));
    // What says nothing new can be written.
    const auto plain = read("(rotate 0) (opacity 1)");
    REQUIRE_OK(plain);
    const auto text = plain->serialize(qicad::WriteOptions{.allowVersionDowngrade = true});
    REQUIRE_OK(text);
    CHECK(!text->contains("rotate") && !text->contains("opacity"));
}

TEST_CASE("board: stackup tables") {
    const auto table = [](const std::string& members, const std::string& layer = "F.Fab") {
        return board("(stackup_table (uuid \"s1\") (layer \"" + layer + "\") " + members + " (cells (table_cell \"Layer\" (start 0 0) (end 5 2))))", "20261030");
    };
    const auto b = qicad::Board::parse(table("(units mils) (precision 9) (column (id layer) (name \"Copper\") (justify center) (width 5000)) (column (id gizmo))"
                                             " (column (id color) (hide yes)) (column (id layer)) (row_keys (key 0 \"H\") (key 1 \"L:F.Cu\") (key 1 \"D:F.Cu:0\")) (column_count 1)"));
    REQUIRE_OK(b);
    const auto read = all_of<qicad::board::StackupTableItem>(b->items()).at(0);
    CHECK(read.units == qicad::board::StackupTableUnits::Mils);
    CHECK_EQ(read.precision, 6);
    REQUIRE(read.columns.size() == 2);
    CHECK_EQ(read.columns[0].id, std::string("layer"));
    CHECK(read.columns[0].name == "Copper");
    CHECK(read.columns[0].justification == qicad::HorizontalJustification::Center);
    CHECK_EQ(read.columns[0].width, 1000.0);
    CHECK(!read.columns[0].hidden && read.columns[1].hidden);
    CHECK_EQ(read.extra.size(), 2u);  // the unknown column, and the repeated one
    CHECK_EQ(read.rowKeys.at(1), std::string("D:F.Cu:0"));
    CHECK_EQ(read.cells.size(), 1u);
    CHECK(all_of<qicad::board::TableItem>(b->items()).empty());

    const auto plain = qicad::Board::parse(table(""));
    REQUIRE_OK(plain);
    CHECK(all_of<qicad::board::StackupTableItem>(plain->items()).at(0).columns.empty());
    CHECK_EQ(all_of<qicad::board::StackupTableItem>(plain->items()).at(0).precision, 3);

    expectError(table("", "F.Cu"), qicad::ErrorCode::InvalidValue, "documentation layer");
    expectError(table("(column (id gizmo))"), qicad::ErrorCode::InvalidValue, "none of its columns");
    expectError(table("(column (id layer) (hide yes))"), qicad::ErrorCode::InvalidValue, "none of its columns");
    expectError(table("(column_count 0)"), qicad::ErrorCode::InvalidValue, "column_count");
    expectError(table("(units furlongs)"), qicad::ErrorCode::InvalidValue, "furlongs");
}

TEST_CASE("board: drill charts and maps belong on documentation layers") {
    const std::string misplaced = board("(drill_map (uuid \"m\") (layer \"F.Cu\") (span all))", "20261018");
    const auto strict = qicad::Board::parse(misplaced);
    REQUIRE(!strict);
    CHECK(strict.error().message.find("documentation layer") != std::string::npos);
    const auto lenient = qicad::Board::parse(misplaced, qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(lenient);
    CHECK(all_of<qicad::board::DrillMapItem>(lenient->value.items()).at(0).layer() == "F.Cu");  // kept as it is
    CHECK(lenient->diagnostics.size() == 1);
    for (const std::string layer : {"F.Fab", "Cmts.User", "Eco2.User", "User.1", "User.45"}) {
        REQUIRE_OK(qicad::Board::parse(board("(drill_chart (layer \"" + layer + "\") (cells))", "20261018")));
    }
    for (const std::string layer : {"F.SilkS", "Edge.Cuts", "User.46", "User.01"}) {
        CHECK(!qicad::Board::parse(board("(drill_chart (layer \"" + layer + "\") (cells))", "20261018")));
    }
}

TEST_CASE("board: drill-map geometry comes from the board") {
    const auto read = [](const std::string& setup, const std::string& maps) {
        return qicad::Board::parse(board(setup + R"((gr_rect (start 0 0) (end 10 10) (layer "Edge.Cuts"))
            (via (at -1 5) (size 0.6) (drill 0.3) (layers "F.Cu" "B.Cu"))
            (via buried (at 3 3) (size 0.6) (drill 0.3) (layers "In1.Cu" "In2.Cu"))
            (via (at 8 2) (size 0.6) (drill 0.3) (backdrill (size 0.5) (layers "F.Cu" "In1.Cu")) (layers "F.Cu" "B.Cu"))
            (footprint "L:F" (transform (translate 5 5) (rotate 0) (scale 1 1))
              (pad "1" thru_hole circle (at 1 0) (size 2 2) (drill 1) (layers "*.Cu"))
              (pad "2" np_thru_hole circle (at -1 0) (size 2 2) (drill 1) (layers "*.Cu"))
              (pad "3" thru_hole oval (at 0 3 90) (size 2 4) (drill oval 1 3) (layers "*.Cu")))
            )" + maps,
                                         "20261018"));
    };
    const qicad::Environment environment;

    // The normal span: through vias and pad holes, plated or not.
    const auto b = read("", R"((drill_map (uuid "m") (layer "Dwgs.User") (offset 20 0) (size 1) (span "F.Cu" "B.Cu")))");
    REQUIRE_OK(b);
    const qicad::ItemId map = idOfUuid(*b, qicad::Uuid("m"));
    const auto box = b->drillMapBoundingBox(map, environment);
    REQUIRE_OK(box);
    CHECK(near(box->min().x(), 18.425));                           // half the mark and half the default 0.15 mm stroke
    CHECK(near(box->max().x(), 30.075));                           // the outline, stroked at the profile width
    CHECK(b->drillMapHitTest(map, environment, {19, 5}).value());  // the through via
    // Marks are assigned board-wide, plated first, then by diameter, then by
    // key: the through vias an X, the buried via a circle, the round pad a
    // plus, the slot a square, then the non-plated backdrill a diamond and
    // the non-plated pad an X in a circle.
    CHECK(b->drillMapHitTest(map, environment, {26, 5.5}).value());  // the plated pad's plus
    CHECK(!b->drillMapHitTest(map, environment, {26.3, 5.3}).value());
    CHECK(b->drillMapHitTest(map, environment, {24, 5}).value());  // the non-plated pad's X
    CHECK(!b->drillMapHitTest(map, environment, {24.2, 5}).value());
    CHECK(!b->drillMapHitTest(map, environment, {23, 3}).value());      // the buried via
    CHECK(b->drillMapHitTest(map, environment, {20, 7}).value());       // the outline
    CHECK(!b->drillMapHitTest(map, environment, {22, 8}).value());      // inside, off the outline
    CHECK(!b->drillMapBoundingBox(b->itemIds().front(), environment));  // not a drill map

    // `all` adds the buried via; a specific span matches its flags exactly.
    const auto spans = read("", R"((drill_map (uuid "a") (layer "Dwgs.User") (offset 0 0) (size 1) (span all))
        (drill_map (uuid "b") (layer "Dwgs.User") (offset 0 0) (size 1) (span "In1.Cu" "In2.Cu"))
        (drill_map (uuid "n") (layer "Dwgs.User") (offset 0 0) (size 1) (span "F.Cu" "B.Cu" npth))
        (drill_map (uuid "k") (layer "Dwgs.User") (offset 0 0) (size 1) (span "F.Cu" "In1.Cu" backdrill)))");
    REQUIRE_OK(spans);
    const auto hits = [&](const char* uuid, qicad::Point2d point) {
        return spans->drillMapHitTest(idOfUuid(*spans, qicad::Uuid(uuid)), environment, point).value();
    };
    CHECK(hits("a", {3.5, 3}));  // the buried via's circle
    CHECK(!hits("a", {3, 3}));
    CHECK(hits("a", {8, 2}));    // the via backdrill
    CHECK(hits("k", {8, 2.5}));  // only the backdrill's diamond
    CHECK(!hits("k", {8, 2}));
    CHECK(!hits("k", {-1, 5}));
    CHECK(hits("a", {-1, 5}));
    CHECK(hits("b", {3.5, 3}));
    CHECK(!hits("b", {-1, 5}));
    CHECK(!hits("n", {4, 5}));  // primary entries never carry npth

    // A frozen assignment is kept for its group; a letter is drawn as its box.
    const auto frozen = read(R"((setup (drill_symbol_profile (assignment (key "v1|d1000000|s-|p1|L0-31|k0|m1:0:0:0/1:0:0:0") (mark letter "Q")))))",
                             R"((drill_map (uuid "f") (layer "Dwgs.User") (offset 0 0) (size 1) (span all)))");
    REQUIRE_OK(frozen);
    CHECK(frozen->drillMapHitTest(idOfUuid(*frozen, qicad::Uuid("f")), environment, {6, 5}).value());

    // Via keys carry the board's effective protection.
    const auto protectedVias = read(R"((setup (tenting (front yes) (back no))
        (drill_symbol_profile (group_by span protection) (assignment (key "v1|L1-2|r00000010") (mark letter "P")))))",
                                    R"((drill_map (uuid "p") (layer "Dwgs.User") (offset 0 0) (size 1) (span all)))");
    REQUIRE_OK(protectedVias);
    CHECK(protectedVias->drillMapHitTest(idOfUuid(*protectedVias, qicad::Uuid("p")), environment, {3, 3}).value());

    // A via's key carries its post-machining, its angle in tenths of a degree either way.
    const auto machinedVias = read(R"((setup (drill_symbol_profile (group_by post_machining) (assignment (key "v1|m3:1000000:0:900/1:0:0:0") (mark letter "M")))))",
                                   R"((via (at 20 20) (size 1.2) (drill 0.4) (front_post_machining countersink (size 1) (angle 90)) (layers "F.Cu" "B.Cu"))
                                      (drill_map (uuid "m") (layer "Dwgs.User") (offset 0 0) (size 1) (span all)))");
    REQUIRE_OK(machinedVias);
    CHECK(machinedVias->drillMapHitTest(idOfUuid(*machinedVias, qicad::Uuid("m")), environment, {20, 20}).value());

    // A via's own setting overrides the default; one it lacks inherits it.
    const auto overridden = read(R"((setup (tenting (front yes) (back no))
        (drill_symbol_profile (group_by span protection) (assignment (key "v1|L1-2|r01000000") (mark letter "P")))))",
                                 R"((drill_map (uuid "p") (layer "Dwgs.User") (offset 0 0) (size 1) (span all)))");
    REQUIRE_OK(overridden);
    CHECK(!overridden->drillMapHitTest(idOfUuid(*overridden, qicad::Uuid("p")), environment, {3, 3}).value());  // still inherits tenting
    const auto own = qicad::Board::parse(board(R"((setup (tenting (front yes) (back no)) (capping yes)
        (drill_symbol_profile (group_by span protection) (assignment (key "v1|L1-2|r01000001") (mark letter "P"))))
        (via buried (at 3 3) (size 0.6) (drill 0.3) (layers "In1.Cu" "In2.Cu") (tenting (front no) (back yes)))
        (drill_map (uuid "p") (layer "Dwgs.User") (offset 0 0) (size 1) (span all)))",
                                               "20261018"));
    REQUIRE_OK(own);
    CHECK(own->drillMapHitTest(idOfUuid(*own, qicad::Uuid("p")), environment, {3, 3}).value());

    // Via backdrills are written back as read.
    const auto written = spans->serialize(qicad::WriteOptions{.validation = qicad::Validation::Lenient, .allowVersionDowngrade = true});
    CHECK(!written);  // drill maps are later than the written format
    const auto via =
        qicad::Board::parse(board(R"((via (at 8 2) (size 0.6) (drill 0.3) (backdrill (size 0.5) (layers "F.Cu" "In1.Cu")) (layers "F.Cu" "B.Cu")))"));
    REQUIRE_OK(via);
    const auto viaText = via->serialize();
    REQUIRE_OK(viaText);
    CHECK(test::flat(*viaText).find("(drill 0.3) (backdrill (size 0.5) (layers \"F.Cu\" \"In1.Cu\")) (layers") != std::string::npos);
    const auto protectedVia = qicad::Board::parse(board(R"((via (at 0 0) (size 0.6) (drill 0.3) (layers "F.Cu" "B.Cu") (tenting (front yes)) (filling no)))"));
    REQUIRE_OK(protectedVia);
    const auto parsedVia = all_of<qicad::board::ViaItem>(protectedVia->items()).at(0);
    CHECK(parsedVia.tenting->front == true);
    CHECK(!parsedVia.tenting->back);
    CHECK(parsedVia.filling == false);
    const auto protectedText = protectedVia->serialize();
    REQUIRE_OK(protectedText);
    CHECK(test::flat(*protectedText).find("(tenting (front yes)) (filling no)") != std::string::npos);

    // Guide crosses, slot outlines and the profile's stroke width.
    const auto drawn = read("(setup (drill_symbol_profile (width 0.2)))",
                            R"((drill_map (uuid "g") (layer "Dwgs.User") (offset 0 0) (size 1) (span all) (guide_cross yes) (outline_slots yes)))");
    REQUIRE_OK(drawn);
    const qicad::ItemId g = idOfUuid(*drawn, qicad::Uuid("g"));
    const auto drawnBox = drawn->drillMapBoundingBox(g, environment);
    REQUIRE_OK(drawnBox);
    CHECK(near(drawnBox->min().x(), -2.1));  // the via's cross: size, plus half the stroke
    CHECK(drawn->drillMapHitTest(g, environment, {-1.9, 5}).value());
    CHECK(!drawn->drillMapHitTest(g, environment, {-1.9, 5.3}).value());
    // The slot (1 x 3, turned a quarter) lies along x at (5, 8): its oval's
    // side is 0.5 from the centre line, its round end 1.5 from the centre.
    CHECK(drawn->drillMapHitTest(g, environment, {6.5, 8}).value());
    CHECK(drawn->drillMapHitTest(g, environment, {5.8, 8.5}).value());
    CHECK(!drawn->drillMapHitTest(g, environment, {5.8, 8.2}).value());
}

TEST_CASE("board: forms before their milestone") {
    using qicad::ErrorCode;
    // A structurally valid group before 20200811 is accepted, its `id` as identity.
    const auto early = qicad::Board::parse(board(R"((group "g" (id "1234") (members)))", "20200801"));
    REQUIRE_OK(early);
    CHECK_EQ(*all_of<qicad::GroupItem>(early->items()).at(0).uuid, qicad::Uuid("1234"));
    // So are an ellipse and a footprint height (whose output is still refused).
    CHECK(qicad::Board::parse(board("(gr_ellipse (center 0 0) (major_radius 2) (minor_radius 1) (rotation_angle 0))", "20250101")));
    CHECK(qicad::Board::parse(board("(footprint \"L:F\" (height 1))", "20250101")));
    // Thieving fill is explicitly date-gated.
    const std::string thieving = "(zone (fill yes (mode thieving)) (polygon (pts (xy 0 0))))";
    expectError(board(thieving, "20260512"), ErrorCode::InvalidValue, "thieving fill begins at format 20260513");
    CHECK(qicad::Board::parse(board(thieving, "20260513")).has_value());
}

TEST_CASE("board: field-specific presence booleans") {
    using qicad::ErrorCode;
    expectError(board("(footprint \"L:F\" (fp_text user \"t\" (locked)))"), ErrorCode::InvalidDimensions, "found 0");
    expectError(board("(footprint \"L:F\" (fp_text user \"t\" (unlocked)))"), ErrorCode::InvalidDimensions, "found 0");
    expectError(board("(zone (locked) (polygon (pts (xy 0 0))))"), ErrorCode::InvalidDimensions, "found 0");
    expectError(board("(group \"g\" (locked) (members))"), ErrorCode::InvalidDimensions, "found 0");
    // The bare legacy flag is positional: elsewhere it makes the group
    // malformed, kept whole leniently and never read as a lock.
    expectError(board("(group \"g\" (members) locked)"), ErrorCode::InvalidValue, "immediately after the group name");
    const auto late = qicad::Board::parse(board("(group \"g\" (members) locked)"), qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(late);
    CHECK(all_of<qicad::GroupItem>(late->value.items()).empty());
    CHECK_EQ(rawLists(late->value.items(), "group").size(), 1U);
    // Still presence-compatible: footprint, pad and graphic lock, bare group lock.
    const auto ok = qicad::Board::parse(board(R"((footprint "L:F" (locked) (pad "1" smd rect (locked))
        (fp_line (start 0 0) (end 1 0) (layer "F.SilkS") (locked)))
        (group "g" locked (members)))"));
    REQUIRE_OK(ok);
    CHECK_EQ(*all_of<qicad::GroupItem>(ok->items()).at(0).locked, true);
}

TEST_CASE("board: a footprint's own version raises its effective version") {
    using qicad::ErrorCode;
    // A current footprint in an older board: transform placement, current
    // arcs and name-only nets.
    const auto newer = qicad::Board::parse(board(R"((footprint "L:F" (version 20260206)
        (transform (translate 1 1) (rotate 0) (scale 1 1))
        (fp_arc (start 0 0) (mid 1 1) (end 2 0) (stroke (width 0.1) (type solid)) (layer "F.SilkS"))
        (pad "1" smd rect (net "GND")))
        (segment (start 0 0) (end 1 0) (net 1)))",
                                                 "20201201"));
    REQUIRE_OK(newer);
    const auto footprint = all_of<qicad::board::FootprintInstanceItem>(newer->items()).at(0);
    CHECK((footprint.transform().position == qicad::Point2d{1, 1}));
    CHECK((qicad::get<qicad::geo::Arc2d>(all_of<qicad::board::ShapeItem>(footprint.footprint.items).at(0).shape).midPoint() == qicad::Point2d{1, 1}));
    CHECK_EQ(all_of<qicad::board::PadItem>(footprint.footprint.items).at(0).net->name, std::string("GND"));
    // '|' splits atoms inside the newer footprint only.
    expectError(board("(footprint \"L:F\" (version 20260206) (descr a|b))", "20201201"), ErrorCode::InvalidDimensions, "found 3");
    CHECK(qicad::Board::parse(board("(footprint \"L:F\" (descr a|b))", "20201201")).has_value());
    CHECK_EQ(all_of<qicad::board::SegmentItem>(newer->items()).at(0).net->name, std::string("GND"));  // board rules outside
    // An older footprint version never lowers the board's.
    expectError(board("(footprint \"L:F\" (version 20200101) (fp_arc (start 0 0) (end 1 0) (angle 90) "
                      "(layer \"F.SilkS\")))"),
                ErrorCode::MissingRequiredField, "mid");
    expectError(board("(footprint \"L:F\" (version 20990101))"), ErrorCode::UnsupportedVersion, "20990101");
}

TEST_CASE("board: legacy text boxes stay in their frame") {
    using qicad::ErrorCode;
    const std::string text = board(R"((footprint "L:F" (version 20250101) (at 5 5 90)
        (fp_text user "t" (at 0 0 90) (layer "F.Fab"))
        (fp_text_box "x" (start 0 0) (end 1 1))
        (point (at 6 5) (size 1) (layer "F.Fab") (uuid "p"))))",
                                   "20250101");
    const auto b = qicad::Board::parse(text);
    REQUIRE_OK(b);
    const auto footprint = all_of<qicad::board::FootprintInstanceItem>(b->items()).at(0);  // typed, not verbatim
    REQUIRE(footprint.unresolvedFrame.has_value());
    CHECK(*footprint.unresolvedFrame == footprint.transform());
    CHECK_EQ(all_of<qicad::board::FootprintText>(footprint.footprint.items).at(0).position.angle, qicad::Angled::degrees(0.0));
    CHECK((all_of<qicad::board::ReferencePointItem>(footprint.footprint.items).at(0).position().position == qicad::Point2d{0, 1}));  // full inverse transform
    // Written with the same placement, the text box is unchanged and the
    // other children are mapped back.
    const auto out = b->serialize();
    REQUIRE_OK(out);
    CHECK(out->find("(at 5 5 90)") != std::string::npos);
    CHECK(test::flat(*out).find("(fp_text_box \"x\" (start 0 0) (end 1 1))") != std::string::npos);
    CHECK(test::flat(*out).find("(point (at 6 5)") != std::string::npos);
    CHECK(out->find("(version 20250101)") == std::string::npos);
    const auto reread = qicad::Board::parse(*out);
    REQUIRE_OK(reread);
    auto expected = footprint;
    expected.footprint.version.reset();
    CHECK(all_of<qicad::board::FootprintInstanceItem>(reread->items()).at(0) == expected);
    // Moved, it cannot be written.
    qicad::Board moved{*b};
    auto translated = qicad::get<qicad::board::FootprintInstanceItem>(moved.items().at(0));
    translated.setPosition(qicad::geo::RigidTransform{{7, 7}, translated.position().angle});
    REQUIRE_OK(moved.transaction("Edit", [&](auto& m) { return m.replaceItem(moved.itemIds().at(0), translated); }));
    const auto refused = moved.serialize();
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::ConversionRefused);
}

TEST_CASE("board: legacy zone outlines with arcs, and unknown outline records") {
    using qicad::ErrorCode;
    const std::string text = board(R"((footprint "L:F" (at 5 5 90)
        (zone (layer "F.Cu") (polygon (pts (xy 6 5) (arc (start 6 5) (mid 7 6) (end 5 7)))))
        (zone (layer "F.Cu") (polygon (pts (xy 6 5) (bezier (xy 1 1)))))))",
                                   "20250101");
    const auto b = qicad::Board::parse(text);
    REQUIRE_OK(b);
    const auto footprint = all_of<qicad::board::FootprintInstanceItem>(b->items()).at(0);  // typed, not verbatim
    const auto zones = all_of<qicad::board::ZoneItem>(footprint.footprint.items);
    REQUIRE(zones.size() == 2U);
    // Every point of an arc record gets the full inverse transform...
    const auto& arc = qicad::get<qicad::geo::Arc2d>(zones[0].polygons[0].shape.loops.at(0).edges.at(0));
    CHECK(((arc.startPoint() - qicad::Point2d{0, 1}).magnitude() < 1e-9));
    CHECK(((arc.endPoint() - qicad::Point2d{-2, 0}).magnitude() < 1e-9));
    // ...and an unknown record is dropped, so it holds nothing in the legacy frame.
    CHECK(zones[1].polygons[0].shape.loops.at(0).edges.empty());
    CHECK(!footprint.unresolvedFrame.has_value());
    // Written with that placement, the arc comes back to its ends as read.
    const auto out = b->serialize();
    REQUIRE_OK(out);
    CHECK(test::flat(*out).find("(arc (start 6 5) (mid") != std::string::npos);
    CHECK(test::flat(*out).find("(end 5 7))") != std::string::npos);
    CHECK(test::flat(*out).find("bezier") == std::string::npos);
}

TEST_CASE("board: zone fill settings") {
    using qicad::board::ZoneFillMode;
    const std::string hatched = R"((zone (net "GND") (layers "F.Cu" "B.Cu") (uuid "z1") (hatch full 0.5)
        (connect_pads yes (clearance 0.3)) (min_thickness 0.2)
        (fill yes (mode hatch) (thermal_gap 0.4) (thermal_bridge_width 0.6) (smoothing fillet) (radius 1.5)
          (island_removal_mode 2) (island_area_min 10) (hatch_thickness 1) (hatch_gap 1.5) (hatch_orientation 45)
          (hatch_smoothing_level 2) (hatch_smoothing_value 0.1) (hatch_border_algorithm min_thickness) (hatch_min_hole_area 0.3)
          (future_setting 7))
        (property (layer "F.Cu") (hatch_position (xy 1 2)))
        (property (layer "B.Cu") (hatch_position (xy 3 4)))
        (polygon (pts (xy 0 0) (xy 10 0) (xy 10 10)))))";
    const auto b = qicad::Board::parse(board(hatched));
    REQUIRE_OK(b);
    const auto zone = all_of<qicad::board::ZoneItem>(b->items()).at(0);
    CHECK(zone.connectPads->mode == qicad::board::PadConnection::Yes);
    CHECK_EQ(*zone.connectPads->clearance, 0.3);
    CHECK_EQ(*zone.minThickness, 0.2);
    const auto& fill = *zone.fill;
    CHECK(b->zoneFilled(*b->zones()));
    CHECK(fill.mode == ZoneFillMode::Hatch);
    CHECK_EQ(*fill.thermalGap, 0.4);
    CHECK_EQ(*fill.thermalBridgeWidth, 0.6);
    CHECK(fill.smoothing == qicad::board::ZoneSmoothing::Fillet);
    CHECK_EQ(*fill.radius, 1.5);
    CHECK(fill.islandRemoval == qicad::board::IslandRemoval::BelowArea);
    CHECK_EQ(*fill.islandAreaMin, 10.0);
    CHECK_EQ(*fill.hatchThickness, 1.0);
    CHECK_EQ(*fill.hatchGap, 1.5);
    CHECK_EQ(*fill.hatchOrientation, qicad::Angled::degrees(45.0));
    CHECK_EQ(*fill.hatchSmoothingLevel, 2);
    CHECK_EQ(*fill.hatchSmoothingValue, 0.1);
    CHECK(fill.hatchBorderAlgorithm == qicad::board::HatchBorderAlgorithm::MinThickness);
    CHECK_EQ(*fill.hatchMinHoleArea, 0.3);
    CHECK(!fill.thieving);
    CHECK_EQ(fill.extra.size(), 1U);  // an unknown setting is kept
    REQUIRE(zone.layerProperties.size() == 2U);
    CHECK_EQ(zone.layerProperties[1].layer, std::string("B.Cu"));
    CHECK((zone.layerProperties[1].hatchPosition == qicad::Point2d{3, 4}));
    // Written back in the documented order, and read back the same.
    const auto out = b->serialize();
    REQUIRE_OK(out);
    CHECK(test::flat(*out).find("(fill yes (mode hatch) (thermal_gap 0.4) (thermal_bridge_width 0.6) (smoothing fillet) (radius 1.5) "
                                "(island_removal_mode 2) (island_area_min 10) (hatch_thickness 1) (hatch_gap 1.5) (hatch_orientation 45) "
                                "(hatch_smoothing_level 2) (hatch_smoothing_value 0.1) (hatch_border_algorithm min_thickness) "
                                "(hatch_min_hole_area 0.3) (future_setting 7)) (property (layer \"F.Cu\") (hatch_position (xy 1 2)))") !=
          std::string::npos);
    const auto again = qicad::Board::parse(*out);
    REQUIRE_OK(again);
    CHECK(*again == *b);

    // Absent settings stay absent: they inherit the project's defaults.
    const auto bare = qicad::Board::parse(board("(zone (connect_pads) (fill) (polygon (pts (xy 0 0))))"));
    REQUIRE_OK(bare);
    const auto plain = all_of<qicad::board::ZoneItem>(bare->items()).at(0);
    CHECK(!plain.connectPads->clearance);
    CHECK((*plain.fill == qicad::board::ZoneFill{}));
}

TEST_CASE("board: thieving zone fill") {
    using qicad::ErrorCode;
    const std::string thieving = R"((zone (layer "F.Cu") (fill yes (mode thieving) (island_removal_mode 0)
        (thieving (type squares) (size 1) (gap 0.5) (width 0.2) (stagger yes) (orientation 30)))
        (polygon (pts (xy 0 0) (xy 10 0) (xy 10 10)))))";
    const auto b = qicad::Board::parse(board(thieving, "20260513"));
    REQUIRE_OK(b);
    const auto fill = *all_of<qicad::board::ZoneItem>(b->items()).at(0).fill;
    CHECK(fill.mode == qicad::board::ZoneFillMode::Thieving);
    CHECK(fill.islandRemoval == qicad::board::IslandRemoval::Always);
    REQUIRE(fill.thieving.has_value());
    CHECK(fill.thieving->pattern == qicad::board::ThievingPattern::Squares);
    CHECK_EQ(fill.thieving->size, 1.0);
    CHECK_EQ(fill.thieving->gap, 0.5);
    CHECK_EQ(fill.thieving->width, 0.2);
    CHECK(fill.thieving->stagger);
    CHECK_EQ(fill.thieving->orientation, qicad::Angled::degrees(30.0));
    // A thieving pattern belongs to 20260513, with or without its mode.
    const qicad::WriteOptions downgrade{.allowVersionDowngrade = true};
    CHECK(!b->serialize(downgrade));
    const auto patternOnly = qicad::Board::parse(
        board("(zone (fill (thieving (type dots) (size 1) (gap 1) (width 1) (stagger no) (orientation 0))))", "20260513"));
    REQUIRE_OK(patternOnly);
    const auto refused = patternOnly->serialize(downgrade);
    REQUIRE(!refused);
    CHECK(refused.error().message.find("copper thieving pattern") != std::string::npos);
    expectError(board("(zone (fill (thieving (type dots) (size 1) (gap 1) (width 1) (stagger no) (orientation 0))))", "20260512"),
                ErrorCode::InvalidValue, "thieving fill begins at format 20260513");
    // Every member is required, and the lengths are positive.
    expectError(board("(zone (fill (thieving (type dots) (size 1) (gap 1) (width 1) (orientation 0))))", "20260513"),
                ErrorCode::MissingRequiredField, "(stagger ...)");
    expectError(board("(zone (fill (thieving (type dots) (size 0) (gap 1) (width 1) (stagger no) (orientation 0))))", "20260513"),
                ErrorCode::InvalidValue, "must be positive");
    expectError(board("(zone (fill (thieving (type stars) (size 1) (gap 1) (width 1) (stagger no) (orientation 0))))", "20260513"),
                ErrorCode::InvalidValue, "stars");
}

TEST_CASE("board: legacy zone fill forms") {
    const auto b = qicad::Board::parse(board(R"((zone (layer "F.Cu") (filled_areas_thickness no)
        (fill yes (mode segment) (arc_segments 32) (smoothing none) (thermal_gap 0.5))
        (polygon (pts (xy 0 0) (xy 10 0) (xy 10 10)))))",
                                             "20200101"));
    REQUIRE_OK(b);
    const auto zone = all_of<qicad::board::ZoneItem>(b->items()).at(0);
    CHECK(zone.fill->mode == qicad::board::ZoneFillMode::Polygon);
    CHECK(!zone.fill->smoothing);
    CHECK(zone.fill->extra.empty());
    CHECK(zone.extra.empty());
    const auto out = b->serialize(qicad::WriteOptions{.allowVersionDowngrade = true});
    REQUIRE_OK(out);
    CHECK(test::flat(*out).find("(fill yes (thermal_gap 0.5))") != std::string::npos);
    CHECK(out->find("filled_areas_thickness") == std::string::npos);
    CHECK(out->find("arc_segments") == std::string::npos);
}

TEST_CASE("board: zone fill validation") {
    using qicad::ErrorCode;
    expectError(board("(zone (fill (thermal_gap -0.1)))"), ErrorCode::InvalidValue, "must be non-negative");
    expectError(board("(zone (fill (radius -1)))"), ErrorCode::InvalidValue, "must be non-negative");
    expectError(board("(zone (fill (hatch_gap -1)))"), ErrorCode::InvalidValue, "must be non-negative");
    expectError(board("(zone (min_thickness -1))"), ErrorCode::InvalidValue, "must be non-negative");
    expectError(board("(zone (connect_pads (clearance -1)))"), ErrorCode::InvalidValue, "must be non-negative");
    expectError(board("(zone (hatch edge -1))"), ErrorCode::InvalidValue, "pitch must be non-negative");
    expectError(board("(zone (fill (island_removal_mode 3)))"), ErrorCode::InvalidValue, "0, 1 or 2");
    expectError(board("(zone (fill (hatch_smoothing_level -1)))"), ErrorCode::InvalidValue, "must not be negative");
    expectError(board("(zone (fill (smoothing round)))"), ErrorCode::InvalidValue, "round");
    expectError(board("(zone (fill (smoothing \"fillet\")))"), ErrorCode::InvalidValue, "is quoted");
    expectError(board("(zone (hatch \"edge\" 0.5))"), ErrorCode::InvalidValue, "is quoted");
    expectError(board("(zone (fill (hatch_border_algorithm edge)))"), ErrorCode::InvalidValue, "edge");
    expectError(board("(zone (property (layer \"F.Cu\")))"), ErrorCode::MissingRequiredField, "(hatch_position ...)");
    expectError(board("(zone (attr (teardrop (type fin))))"), ErrorCode::InvalidValue, "fin");
    expectError(board("(zone (attr (teardrop)))"), ErrorCode::MissingRequiredField, "(type ...)");
    // A zero pitch is tolerated, and suppresses the displayed hatch.
    CHECK(qicad::Board::parse(board("(zone (hatch none 0))")).has_value());
    CHECK(qicad::Board::parse(board("(zone (hatch edge 0))")).has_value());
    // A negative island threshold is historical: it removes every island, and is kept.
    const auto negative = qicad::Board::parse(board("(zone (fill (island_area_min -1)))"));
    REQUIRE_OK(negative);
    CHECK_EQ(*all_of<qicad::board::ZoneItem>(negative->items()).at(0).fill->islandAreaMin, -1.0);
}

TEST_CASE("board: zone layer properties, teardrop areas and old fill caches") {
    const auto b = qicad::Board::parse(board(R"((zone (layers "F.Cu" "B.Cu") (name "td") (attr (teardrop (type track_end))) (priority 2)
        (connect_pads (clearance 0.2)) (filled_areas_thickness no) (fill yes (island_removal_mode 1))
        (property (layer "F.Cu") (hatch_position (xy 1 2)))
        (property (layer "F.Cu") (hatch_position (xy 3 4)))
        (property (layer "In9.Cu") (hatch_position (xy 5 6)))
        (polygon (pts (xy 0 0) (xy 10 0) (xy 10 10)))
        (fill_segments (pts (xy 0 0) (xy 1 1)))))"));
    REQUIRE_OK(b);
    const auto zone = all_of<qicad::board::ZoneItem>(b->items()).at(0);
    REQUIRE(zone.attributes.has_value());
    CHECK(zone.attributes->teardrop->type == qicad::board::TeardropType::TrackEnd);
    // The first record for a layer applies; a later one is kept as it is, and
    // a layer outside the zone's is accepted.
    REQUIRE(zone.layerProperties.size() == 2U);
    CHECK((zone.layerProperties[0].hatchPosition == qicad::Point2d{1, 2}));
    CHECK_EQ(zone.layerProperties[1].layer, std::string("In9.Cu"));
    REQUIRE(zone.extra.size() == 1U);  // fill_segments and filled_areas_thickness are dropped
    const auto out = b->serialize();
    REQUIRE_OK(out);
    const std::string flat = test::flat(*out);
    CHECK(flat.find("(name \"td\") (priority 2) (attr (teardrop (type track_end))) (connect_pads (clearance 0.2))") != std::string::npos);
    CHECK(flat.find("(hatch_position (xy 3 4))") != std::string::npos);
    CHECK(flat.find("fill_segments") == std::string::npos);
    CHECK(flat.find("filled_areas_thickness") == std::string::npos);
    const auto again = qicad::Board::parse(*out);
    REQUIRE_OK(again);
    CHECK(*again == *b);

    // A model with two hatch positions for one layer cannot be written.
    auto edited = qicad::Board::parse(board(""));
    REQUIRE_OK(edited);
    REQUIRE_OK(edited->transaction("Duplicate", [&](auto& m) {
        auto z = zone;
        z.layerProperties.push_back({"F.Cu", qicad::Point2d{7, 8}, {}});
        m.addItem(z);
    }));
    const auto refused = edited->serialize();
    REQUIRE(!refused);
    CHECK(refused.error().message.find("more than one hatch position for layer \"F.Cu\"") != std::string::npos);
}

TEST_CASE("board: zone member order, placement rule areas and custom properties") {
    using qicad::ErrorCode;
    // Members out of order are written in canonical order.
    const std::string text = R"((zone (custom_property "owner" "power") (polygon (pts (xy 0 0) (xy 10 0) (xy 10 10)))
        (placement (enabled yes) (group "G1") (link "l1" (placement yes) (routing no) (connected_routing yes)
          (other_items no) (group_items yes) (locked_items no) (anchor "a1")))
        (keepout (tracks allowed) (vias allowed) (pads allowed) (copperpour allowed) (footprints allowed))
        (fill (island_removal_mode 1)) (min_thickness 0.2) (connect_pads (clearance 0.1)) (attr (teardrop (type padvia)))
        (priority 1) (hatch edge 0.5) (name "r") (uuid "z") (layer "F.Cu") (locked no) (net "GND")))";
    const auto b = qicad::Board::parse(board(text, "20261018"));
    REQUIRE_OK(b);
    const auto zone = all_of<qicad::board::ZoneItem>(b->items()).at(0);
    REQUIRE(zone.placement.has_value());
    CHECK(zone.placement->enabled);
    CHECK(zone.placement->source->type == qicad::board::PlacementSourceType::Group);
    CHECK_EQ(zone.placement->source->name, std::string("G1"));
    REQUIRE(zone.placement->link.has_value());
    CHECK_EQ(zone.placement->link->uuid.str(), std::string("l1"));
    CHECK(zone.placement->link->connectedRouting);
    CHECK(!zone.placement->link->lockedItems);
    CHECK_EQ(zone.placement->link->anchor->str(), std::string("a1"));
    REQUIRE(zone.customProperties.size() == 1U);
    CHECK_EQ(zone.customProperties[0].name, std::string("owner"));
    CHECK(zone.extra.empty());
    const auto out = b->serialize(qicad::WriteOptions{.allowVersionDowngrade = true});
    REQUIRE(!out);  // the placement link and custom property belong to later formats
    CHECK(out.error().message.find("20261018") != std::string::npos);

    // Without them, the order is the documented one.
    const auto current = qicad::Board::parse(board(R"((zone (polygon (pts (xy 0 0) (xy 10 0) (xy 10 10)))
        (placement (enabled no) (sheetname "/power/")) (fill (island_removal_mode 1)) (connect_pads (clearance 0.1))
        (priority 1) (name "r") (uuid "z") (layer "F.Cu") (locked yes) (net "GND")))"));
    REQUIRE_OK(current);
    const auto written = current->serialize();
    REQUIRE_OK(written);
    CHECK(test::flat(*written).find("(zone (net \"GND\") (locked yes) (layer \"F.Cu\") (uuid \"z\") (name \"r\") (priority 1) "
                                    "(connect_pads (clearance 0.1)) (placement (enabled no) (sheetname \"/power/\")) "
                                    "(fill (island_removal_mode 1)) (polygon") != std::string::npos);

    // A missing enabled reads as no, and is written; missing link flags take their defaults.
    const auto defaults = qicad::Board::parse(board("(zone (placement (sheetname \"/a/\")) (polygon (pts (xy 0 0))))"));
    REQUIRE_OK(defaults);
    const auto bare = all_of<qicad::board::ZoneItem>(defaults->items()).at(0);
    CHECK(!bare.placement->enabled);
    const auto bareOut = defaults->serialize();
    REQUIRE_OK(bareOut);
    CHECK(test::flat(*bareOut).find("(placement (enabled no) (sheetname \"/a/\"))") != std::string::npos);
    const auto linked = qicad::Board::parse(board("(zone (placement (enabled yes) (link \"l\")))", "20261018"));
    REQUIRE_OK(linked);
    const auto link = *all_of<qicad::board::ZoneItem>(linked->items()).at(0).placement->link;
    CHECK((link == qicad::board::ZonePlacementLink{.uuid = qicad::Uuid("l")}));
    CHECK(link.placement);
    CHECK(link.routing);
    CHECK(!link.connectedRouting);
    CHECK(link.otherItems);
    CHECK(!link.groupItems);
    CHECK(link.lockedItems);

    // Custom property names are unique ignoring ASCII case: the first spelling
    // and the last value win.  Only ASCII letters fold.
    const auto repeated = qicad::Board::parse(board(
        "(zone (custom_property \"Owner\" \"a\") (custom_property \"x\" \"1\") (custom_property \"OWNER\" \"b\") "
        "(custom_property \"Été\" \"1\") (custom_property \"été\" \"2\"))", "20260831"));
    REQUIRE_OK(repeated);
    const auto properties = all_of<qicad::board::ZoneItem>(repeated->items()).at(0).customProperties;
    REQUIRE(properties.size() == 4U);
    CHECK_EQ(properties[0].name, std::string("Owner"));
    CHECK_EQ(properties[0].value, std::string("b"));
    CHECK_EQ(properties[1].name, std::string("x"));
    CHECK_EQ(properties[2].name, std::string("Été"));  // not folded into "été"
    CHECK_EQ(properties[3].name, std::string("été"));
    // A model holding a repeated name cannot be written.
    auto built = qicad::Board::parse(board("", "20260831"));
    REQUIRE_OK(built);
    REQUIRE_OK(built->transaction("Add", [](auto& m) {
        qicad::board::ZoneItem z;
        z.customProperties = {{"k", "1"}, {"K", "2"}};
        m.addItem(z);
    }));
    const auto duplicate = built->serialize(qicad::WriteOptions{.allowVersionDowngrade = true});
    REQUIRE(!duplicate);
    CHECK(duplicate.error().message.find("more than one custom property named \"K\"") != std::string::npos);

    expectError(board("(zone (placement (sheetname \"/a/\") (group \"g\")))"), ErrorCode::InvalidValue, "not several");
    expectError(board("(zone (placement (link)))"), ErrorCode::MissingRequiredField, "link UUID");
    expectError(board("(zone (placement (enabled maybe)))"), ErrorCode::InvalidValue, "not a boolean");
}

TEST_CASE("board: legacy footprint zone hatch positions") {
    const auto b = qicad::Board::parse(board(R"((footprint "L:F" (at 5 5 90)
        (zone (layers "F.Cu" "B.Cu") (fill yes (mode hatch)) (property (layer "F.Cu") (hatch_position (xy 6 5)))
          (polygon (pts (xy 6 5) (xy 7 6) (xy 5 7))))))",
                                             "20250302"));
    REQUIRE_OK(b);
    const auto footprint = all_of<qicad::board::FootprintInstanceItem>(b->items()).at(0);
    const auto zone = all_of<qicad::board::ZoneItem>(footprint.footprint.items).at(0);
    // Board coordinates: unlike the outline, not mapped into the footprint's frame...
    CHECK((zone.layerProperties.at(0).hatchPosition == qicad::Point2d{6, 5}));
    CHECK(((qicad::get<qicad::geo::Line2d>(zone.polygons.at(0).shape.loops.at(0).edges.at(0)).start - qicad::Point2d{0, 1}).magnitude() < 1e-9));
    // ...nor out of it when written with that placement.
    const auto out = b->serialize();
    REQUIRE_OK(out);
    CHECK(test::flat(*out).find("(hatch_position (xy 6 5))") != std::string::npos);
}

TEST_CASE("board: image scales from 20260623") {
    // 37.8 px/cm: corrected PPI 96, legacy PPI 94.
    const std::string png = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAACXBIWXMAAA7EAAAOxAGVKw4bAAAADElEQVR4nGP4z8AAAAMBAQDJ/pLvAAAAAElFTkSuQmCC";
    const std::string bmp = "Qk06AAAAAAAAADYAAAAoAAAAAQAAAAEAAAABABgAAAAAAAQAAADEDgAAxA4AAAAAAAAAAAAAAAD/AA==";
    const auto scaleOf = [](const qicad::Board& b) {
        const auto image = all_of<qicad::board::ImageItem>(b.items()).at(0);
        return image.scale.value_or(-1.0);
    };
    const auto newer = qicad::Board::parse(board("(image (at 0 0) (layer \"F.Fab\") (scale 2) (data |" + png + "|))", "20260623"));
    REQUIRE_OK(newer);
    CHECK_EQ(scaleOf(*newer), 2.0 * 94 / 96);  // held with the written (legacy) meaning
    const auto missing = qicad::Board::parse(board("(image (at 0 0) (data |" + bmp + "|))", "20261018"));
    REQUIRE_OK(missing);
    CHECK_EQ(scaleOf(*missing), 94.0 / 96);  // a missing scale is 1; BMP resolution from its header
    const auto older = qicad::Board::parse(board("(image (at 0 0) (scale 2) (data |" + png + "|))", "20260206"));
    REQUIRE_OK(older);
    CHECK_EQ(scaleOf(*older), 2.0);  // already the written meaning
    REQUIRE_OK(newer->serialize(qicad::WriteOptions{.allowVersionDowngrade = true}));
}

TEST_CASE("board: later-milestone forms are read and refused on output") {
    using qicad::ErrorCode;
    const auto refused = [](const std::string& body, const std::string& what) {
        const auto b = qicad::Board::parse(board(body, "20261018"));
        if (!b) {
            test::fail(__FILE__, __LINE__, "could not read: " + b.error().message);
            return;
        }
        const auto r = b->serialize(qicad::WriteOptions{.validation = qicad::Validation::Lenient, .allowVersionDowngrade = true});
        if (r || r.error().code != ErrorCode::ConversionRefused || r.error().message.find(what) == std::string::npos) {
            test::fail(__FILE__, __LINE__, "expected a refusal mentioning " + what + " for: " + body);
        }
    };
    refused("(footprint \"L:F\" (model (type extruded) (overall_height 1)))", "20260410");
    refused("(footprint \"L:F\" (model (type future_body) (size 1)))", "20260410");  // unknown type: kept, refused
    refused("(setup (stackup (layer \"dielectric 1\" (dielectric_model djordjevic_sarkar))))", "20260511");
    refused("(footprint \"L:F\" (pad \"1\" smd rect (sim_electrical_type source)))", "20260521");
    refused("(table (cells (table_cell \"x\" (knockout yes))))", "20260603");
    refused("(generated (uuid \"g\") (type via_stitch) (name \"s\"))", "20260816");
    refused("(gr_line (start 0 0) (end 1 0) (end_shape arrow))", "20260818");
    refused("(footprint \"L:F\" (attr smd exclude_from_sim))", "20260828");
    refused("(footprint \"L:F\" (variant (name \"v\") (exclude_from_sim yes)))", "20260828");
    refused("(generated (uuid \"g\") (type via_stack))", "20260830");
    refused("(footprint \"L:F\" (custom_property \"k\" \"v\"))", "20260831");
    refused(
        "(zone (keepout (footprints not_allowed)) (placement (link \"u\" (placement yes))) "
        "(polygon (pts (xy 0 0))))",
        "20261018");
}

TEST_CASE("board: bold stroke-font thickness from 20260826") {
    const std::string text = R"((footprint "L:F" (fp_text user "a" (layer "F.SilkS")
        (effects (font (size 1 1) (thickness 0.15) (bold yes))))
        (fp_text user "b" (layer "F.SilkS") (effects (font (size 1 1) (thickness 0.15)))))
        (gr_text "c" (at 0 0) (layer "F.SilkS") (effects (font (face "Arial") (size 1 1) (thickness 0.15) bold))))";
    const auto b = qicad::Board::parse(board(text, "20260826"));
    REQUIRE_OK(b);
    const auto texts = all_of<qicad::board::FootprintText>(all_of<qicad::board::FootprintInstanceItem>(b->items()).at(0).footprint.items);
    CHECK_EQ(*texts.at(0).attributes.text.font.thickness, 0.24);  // rendered width: 0.15 x 1.6
    // The KiCad stroke font named explicitly converts too.
    const auto named = qicad::Board::parse(
        board(R"((gr_text "d" (at 0 0) (layer "F.SilkS") (effects (font (face "KiCad Font") (size 1 1) (thickness 0.1) (bold yes)))))", "20260826"));
    REQUIRE_OK(named);
    CHECK(named->serialize(qicad::WriteOptions{.allowVersionDowngrade = true}).value_or("").find("(thickness 0.16)") != std::string::npos);
    CHECK_EQ(*texts.at(1).attributes.text.font.thickness, 0.15);  // not bold
    const auto out = b->serialize(qicad::WriteOptions{.allowVersionDowngrade = true});
    REQUIRE_OK(out);
    CHECK(out->find("(thickness 0.24)") != std::string::npos);
    // Not a stroke font.
    CHECK(test::flat(*out).find("(face \"Arial\") (size 1 1) (thickness 0.15)") != std::string::npos);
    // Before the milestone the thickness is already the rendered width.
    const auto old = qicad::Board::parse(board(text, "20260206"));
    REQUIRE_OK(old);
    CHECK_EQ(*all_of<qicad::board::FootprintText>(all_of<qicad::board::FootprintInstanceItem>(old->items()).at(0).footprint.items)
                  .at(0)
                  .attributes.text.font.thickness,
             0.15);
}

TEST_CASE("board: unquoted atoms with a vertical bar from older content") {
    // In an unknown form quoting would change the atom's kind: refused.
    const auto unknown = qicad::Board::parse(board("(future a|b)", "20240101"));
    REQUIRE_OK(unknown);
    const auto refused = unknown->serialize();
    REQUIRE(!refused);
    CHECK(refused.error().code == qicad::ErrorCode::ConversionRefused);
    // A known string field is written quoted.
    const auto known = qicad::Board::parse(board("(property \"k\" a|b)", "20240101"));
    REQUIRE_OK(known);
    CHECK(known->serialize().value_or("").find("(property \"k\" \"a|b\")") != std::string::npos);
}

TEST_CASE("board: uuid and tstamp - the last one wins") {
    const auto b = qicad::Board::parse(board("(segment (start 0 0) (end 1 1) (uuid \"first\") (tstamp \"second\"))"));
    REQUIRE_OK(b);
    CHECK_EQ(*all_of<qicad::board::SegmentItem>(b->items()).at(0).uuid(), qicad::Uuid("second"));
    const auto text = b->serialize();
    REQUIRE_OK(text);
    CHECK(text->find("(uuid \"second\")") != std::string::npos);
    CHECK(text->find("first") == std::string::npos);
}

TEST_CASE("board: format versions") {
    expectError("(kicad_pcb (version 20261218))", qicad::ErrorCode::UnsupportedVersion, "newer");
    // A board without a version is the legacy 20201115 fallback.
    const auto unversioned = qicad::Board::parse(
        "(kicad_pcb (generator \"x\") (net 1 \"GND\") (segment (start 0 0) "
        "(end 1 0) (net 1)))");
    REQUIRE_OK(unversioned);
    CHECK_EQ(unversioned->version(), std::int64_t{20201115});
    CHECK_EQ(all_of<qicad::board::SegmentItem>(unversioned->items()).at(0).net->name, std::string("GND"));  // code resolved
    CHECK(qicad::Board::parse("(kicad_pcb (version 20261217))").has_value());
    expectError("(kicad_pcb (version 2026.1))", qicad::ErrorCode::TypeMismatch, "integer");
    expectError("(not_a_board (version 1))", qicad::ErrorCode::InvalidValue, "kicad_pcb");

    // Lenient mode preserves a newer board with a warning, but it is not
    // written back unless the downgrade is explicit.
    const auto lenient = qicad::Board::parse("(kicad_pcb (version 20300101) (future (x 1)))", qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(lenient);
    CHECK_EQ(lenient->diagnostics.size(), 1U);
    CHECK(lenient->diagnostics[0].code == qicad::ErrorCode::UnsupportedVersion);
    const auto refused = lenient->value.serialize();
    REQUIRE(!refused);
    CHECK(refused.error().code == qicad::ErrorCode::UnsupportedVersion);
    const auto downgraded = lenient->value.serialize(qicad::WriteOptions{.allowVersionDowngrade = true});
    REQUIRE_OK(downgraded);
    CHECK(downgraded->find("(version 20260206)") != std::string::npos);
    CHECK(test::flat(*downgraded).find("(future (x 1))") != std::string::npos);
}

TEST_CASE("board: vertical bar rule from 20240706") {
    // From 20240706 `|` is a token of its own: a|b is three tokens.
    expectError(board("(property \"k\" a|b)"), qicad::ErrorCode::InvalidDimensions, "found 4");
    CHECK(qicad::Board::parse(board("(property \"k\" \"a|b\")")).has_value());
    CHECK(qicad::Board::parse(board("(property \"k\" a|b)", "20240705")).has_value());
    expectError(board("(a|b 1)"), qicad::ErrorCode::InvalidSyntax, "cannot begin a list");
    const auto data = qicad::Board::parse(board("(embedded_files (file (name \"f\") (data |AAAA|)))"));
    REQUIRE_OK(data);
    const auto text = data->serialize();
    REQUIRE_OK(text);
    CHECK(text->find("(data | AAAA |)") != std::string::npos);
}

TEST_CASE("board: field validation") {
    using qicad::ErrorCode;
    const std::string footprint = "(footprint \"L:F\" (layer \"F.Cu\") ";
    expectError(board(footprint + "(pad \"1\" surface rect (at 0 0)))"), ErrorCode::InvalidValue, "not one of");
    expectError(board(footprint + "(pad \"1\" smd round-rect (at 0 0)))"), ErrorCode::InvalidValue, "round-rect");
    expectError(board(footprint + "(pad \"1\" smd rect (size 1)))"), ErrorCode::InvalidDimensions, "pad[0]/size");
    expectError(board(footprint + "(pad \"1\" smd rect (drill oval 1)))"), ErrorCode::InvalidDimensions, "drill oval");
    expectError(board(footprint + "(pad \"1\" smd rect (chamfer top)))"), ErrorCode::InvalidValue, "chamfer corner");
    expectError(board(footprint + "(fp_line (start 0 0) (end 1 1) (stroke (width 0.1) (type dash-dot))))"), ErrorCode::InvalidValue, "dash-dot");
    expectError(board(footprint + "(property \"Reference\" \"R1\" (effects (font (size 1 1)) (justify left right))))"), ErrorCode::InvalidValue,
                "more than one horizontal");
    expectError(board(footprint + "(property \"Reference\" \"R1\" (effects (justify left))))"), ErrorCode::MissingRequiredField, "(font ...)");
    expectError(board(footprint + "(transform (translate 0 0) (rotate 0)))"), ErrorCode::MissingRequiredField, "(scale ...)");
    expectError(board("(segment (start 0 0) (end 1 1) (width 0.1) (width 0.2))"), ErrorCode::DuplicateEntry, "segment[0]/width");
    expectError(board("(segment (start 0 0) (end 1 x))"), ErrorCode::TypeMismatch, "expected a number");
    expectError(board("(segment (start 0 0) (end 1 1e999))"), ErrorCode::OutOfRange, "finite");
    expectError(board("(segment (start 0 0))"), ErrorCode::MissingRequiredField, "(end ...)");
    expectError(board("(via (at 0 0) (size 1) (layers \"F.Cu\" \"B.Cu\"))"), ErrorCode::MissingRequiredField, "(drill ...)");
    expectError(board("(via (at 0 0) (size 1) (drill 0.5) (layers \"F.Cu\"))"), ErrorCode::InvalidDimensions, "via[0]/layers");
    expectError(board("(via blind micro (at 0 0) (size 1) (drill 0.5) (layers \"F.Cu\" \"B.Cu\"))"), ErrorCode::InvalidValue, "at most one type");
    expectError(board("(via (at 0 0) (size 1) (drill 0.5) (layers \"F.Cu\" \"B.Cu\") (locked maybe))"), ErrorCode::InvalidValue, "not a boolean");
    // `true` is legacy tolerance only for the listed compatibility fields.
    expectError(board("(zone (layer \"F.Cu\") (filled_polygon (island true) (pts (xy 0 0))))"), ErrorCode::InvalidValue, "not a boolean");
    expectError(board("(gr_curve (pts (xy 0 0) (xy 1 1) (xy 2 2)) (layer \"F.SilkS\"))"), ErrorCode::InvalidDimensions, "exactly four");
    expectError(board("(gr_poly (pts (xy 0 0) 5) (layer \"F.SilkS\"))"), ErrorCode::InvalidValue, "point records");
    expectError(board("(zone (hatch dotted 0.5))"), ErrorCode::InvalidValue, "dotted");
    expectError(board("(zone (keepout (tracks forbidden)))"), ErrorCode::InvalidValue, "forbidden");
    expectError(board("(zone (fill yes (mode spiral)))"), ErrorCode::InvalidValue, "spiral");
    expectError(board("(net 1 \"VCC\")"), ErrorCode::DuplicateEntry, "net code 1");
    expectError(board("(title_block (comment 10 \"x\"))"), ErrorCode::OutOfRange, "1..9");
    expectError(board("(layers (0 \"F.Cu\" copper))"), ErrorCode::InvalidValue, "copper");
    expectError(board("(layers (0 \"F.Cu\" signal) (1 \"F.Cu\" signal))"), ErrorCode::DuplicateEntry, "F.Cu");
    expectError(board("(paper \"User\" 100)"), ErrorCode::InvalidDimensions, "width and a height");
    expectError(board("(general (thickness 1.6)) (general (thickness 1.6))"), ErrorCode::DuplicateEntry, "general");
}

TEST_CASE("board: unknown forms and members are preserved") {
    const std::string text = board(
        "(gr_line (start 0 0) (end 1 1) (layer \"F.SilkS\") (future_member 1 2) (uuid \"u\"))\n"
        "(segment (start 0 0) (end 1 1) (shiny yes))\n"
        "(zone (layer \"F.Cu\") (future_zone_member (pts (xy 0 0))) (polygon (pts (xy 0 0) (arc (start 0 0) (mid 1 1) (end 2 0)) (spline (xy 1 "
        "1)))))\n"
        "(dimension (type aligned) (layer \"F.Fab\") (uuid \"d\"))\n"
        "(future_top_level (anything \"here\"))");
    const auto b = qicad::Board::parse(text);
    REQUIRE_OK(b);
    const auto line = all_of<qicad::board::ShapeItem>(b->items()).at(0);
    REQUIRE(line.extra.size() == 1U);
    CHECK_EQ(qicad::get<qicad::Unrecognized>(line.extra[0]).name(), std::string("future_member"));
    const auto zone = all_of<qicad::board::ZoneItem>(b->items()).at(0);
    CHECK_EQ(zone.extra.size(), 1U);  // future_zone_member
    // An arc record is typed; an unknown outline record is dropped.
    REQUIRE(zone.polygons.at(0).shape.loops.at(0).edges.size() == 1U);
    CHECK(qicad::holdsAlternative<qicad::geo::Arc2d>(zone.polygons[0].shape.loops[0].edges[0]));
    CHECK_EQ(all_of<qicad::board::DimensionItem>(b->items()).size(), 1U);

    const auto out = b->serialize();
    REQUIRE_OK(out);
    for (const std::string_view kept : std::initializer_list<std::string_view>{
             "(future_member 1 2)", "(shiny yes)", "(future_zone_member", "(arc (start 0 0) (mid 1 1)", "(dimension (type aligned)",
             "(future_top_level (anything \"here\"))"}) {
        CHECK(test::flat(*out).find(kept) != std::string::npos);
    }
}

TEST_CASE("board: lenient mode keeps invalid data verbatim") {
    const std::string text = board(
        "(segment (start 0 0) (end 1 1) (width wide) (layer \"F.Cu\"))\n"
        "(via (at 0 0))\n"
        "(gr_line (start 0 0) (end 1 1) (stroke (width 0.1) (type wavy)))");
    CHECK(!qicad::Board::parse(text).has_value());
    const auto result = qicad::Board::parse(text, qicad::ReadOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(result);
    CHECK_EQ(result->diagnostics.size(), 5U);  // width, 3 missing via members, stroke type
    const auto seg = all_of<qicad::board::SegmentItem>(result->value.items()).at(0);
    CHECK(!seg.width.has_value());
    CHECK_EQ(qicad::get<qicad::Unrecognized>(seg.extra.at(0)).name(), std::string("width"));  // invalid member kept
    CHECK_EQ(rawLists(result->value.items(), "via").size(), 1U);                              // invalid object kept
    // An invalid member of a nested form is kept inside that form.
    const auto line = all_of<qicad::board::ShapeItem>(result->value.items()).at(0);
    REQUIRE(line.stroke.has_value());
    CHECK(!line.stroke->type.has_value());
    CHECK_EQ(qicad::get<qicad::Unrecognized>(line.stroke->extra.at(0)).name(), std::string("type"));

    // Strict writing refuses the preserved invalid data; lenient writing keeps it.
    CHECK(!result->value.serialize().has_value());
    const auto out = result->value.serialize(qicad::WriteOptions{.validation = qicad::Validation::Lenient});
    REQUIRE_OK(out);
    CHECK(out->find("(width wide)") != std::string::npos);
    CHECK(out->find("(type wavy)") != std::string::npos);
    CHECK(!result->value.validate().empty());
}

TEST_CASE("board: building a board from code") {
    qicad::Board b = qicad::Board();
    qicad::board::ViaItem v(qicad::geo::RigidTransform{{10, 0}});
    v.type = qicad::board::ViaType::Micro;
    v.size = 0.3;
    v.drill = 0.1;
    v.layers = qicad::board::ViaLayers{"F.Cu", "In1.Cu"};
    qicad::board::SegmentItem s(qicad::geo::RigidTransform{{0, 0}}, "F.Cu");
    s.end = {10, 0};
    s.width = 0.25;
    s.net = qicad::NetName{"GND"};
    s.uuid() = qicad::Uuid("seg");
    REQUIRE_OK(b.transaction("Edit", [&](auto& m) {
        m.setLayers({{0, "F.Cu", qicad::board::LayerType::Signal, false, std::nullopt}, {2, "B.Cu", qicad::board::LayerType::Signal, false, std::nullopt}});
        m.addItem(s);
        m.addItem(v);
    }));

    const auto text = b.serialize();
    REQUIRE_OK(text);
    CHECK(text->find("(generator \"qicad\")") != std::string::npos);
    CHECK(text->find("(0 \"F.Cu\" signal)") != std::string::npos);
    CHECK(test::flat(*text).find("(via micro (at 10 0)") != std::string::npos);
    const auto reread = qicad::Board::parse(*text);
    REQUIRE_OK(reread);
    CHECK(*reread == b);
}

TEST_CASE("board: zone fills are held exactly and written flattened") {
    using qicad::geo::BRep2d;
    // A fill in memory with a hole, and a circle for both.
    const BRep2d plate = qicad::geo::Box2d{{0, 0}, {10, 10}}.brep().subtracted(qicad::geo::Circle2d{{5, 5}, 2}.brep());
    const BRep2d disc = qicad::geo::Circle2d{{20, 5}, 3}.brep();
    qicad::board::ZoneItem zone;
    zone.layers = {"F.Cu"};
    zone.net = qicad::NetName{"GND"};
    zone.polygons.push_back({qicad::geo::Box2d{{0, 0}, {30, 10}}.brep(), {}});
    qicad::Board b = qicad::Board();
    REQUIRE_OK(b.transaction("Fill", [&](auto& m) {
        m.setLayers({{0, "F.Cu", qicad::board::LayerType::Signal, false, std::nullopt}, {2, "B.Cu", qicad::board::LayerType::Signal, false, std::nullopt}});
        m.addItem(zone);
    }));
    REQUIRE_OK(b.setZoneFill(*b.zones(), {{"F.Cu", false, plate.united(disc), {}}}));

    // A record for each part, of straight lines only, the hole bridged in.
    const auto points = [&](double maxError) {
        qicad::WriteOptions options;
        options.maxError = maxError;
        const auto text = b.serialize(options);
        REQUIRE_OK(text);
        const std::string flat = test::flat(*text);
        const auto first = flat.find("(filled_polygon");
        CHECK(flat.find("(arc", first) == std::string::npos);
        const auto reread = qicad::Board::parse(*text);
        REQUIRE_OK(reread);
        const auto& fills = reread->filledPolygons(*reread->zones());
        REQUIRE(fills.size() == 2U);
        std::size_t count = 0;
        double area = 0;
        for (const auto& fill : fills) {
            REQUIRE(fill.shape.loops.size() == 1U);
            count += fill.shape.loops[0].edges.size();
            area += fill.shape.loops[0].signedArea();
        }
        // Chords cut inside each circle by no more than the tolerance (as
        // the writer keeps it).
        const double exact = 100 - 4 * std::numbers::pi + 9 * std::numbers::pi;
        CHECK(std::abs(area - exact) <= 2 * std::numbers::pi * (2 + 3) * std::clamp(maxError, 0.001, 1.0));
        return count;
    };
    CHECK(points(0.001) > points(0.01));
    // Out of range, the tolerance is kept within 0.001 to 1 mm.
    CHECK(points(1e-6) == points(0.001));
    qicad::WriteOptions bad;
    bad.maxError = std::numeric_limits<double>::quiet_NaN();
    CHECK(!b.serialize(bad));
    // In memory the fill is still exact.
    CHECK((b.filledPolygons(*b.zones()).at(0).shape == plate.united(disc)));
}

TEST_CASE("board: writer rejects invalid models") {
    {
        qicad::Board b = qicad::Board();
        qicad::board::SegmentItem s;
        s.end = {std::numeric_limits<double>::infinity(), 0};
        REQUIRE_OK(b.transaction("Edit", [&](auto& m) { m.addItem(s); }));
        // Not writable even leniently.
        const auto r = b.serialize(qicad::WriteOptions{.validation = qicad::Validation::Lenient});
        REQUIRE(!r);
        CHECK(r.error().code == qicad::ErrorCode::OutOfRange);
    }
    {
        qicad::Board b = qicad::Board();
        qicad::board::ViaItem v;
        v.type = static_cast<qicad::board::ViaType>(42);
        REQUIRE_OK(b.transaction("Edit", [&](auto& m) { m.addItem(v); }));
        const auto r = b.serialize(qicad::WriteOptions{.validation = qicad::Validation::Lenient});
        REQUIRE(!r);
        CHECK(r.error().code == qicad::ErrorCode::InvalidValue);
    }
    {
        // Whatever version a board was read from, it is written as current.
        qicad::Board b = qicad::Board();
        qicad::board::FootprintInstanceItem f;
        f.footprint.libraryId = "L:F";
        REQUIRE_OK(b.transaction("Edit", [&](auto& m) {
            m.setVersion(20250101);
            m.addItem(f);
        }));
        const auto r = b.serialize();
        REQUIRE_OK(r);
        CHECK(r->find("(version 20260206)") != std::string::npos);
    }
}

TEST_CASE("board: files") {
    namespace fs = std::filesystem;
    const fs::path directory = fs::temp_directory_path() / "qicad_board_test";
    fs::remove_all(directory);
    fs::create_directories(directory);
    const auto source = qicad::Board::read(fs::path(QICAD_TEST_DATA_DIR) / "full.kicad_pcb");
    REQUIRE_OK(source);
    const fs::path target = directory / "copy.kicad_pcb";
    REQUIRE_OK(source->write(target));
    const auto reread = qicad::Board::read(target);
    REQUIRE_OK(reread);
    CHECK(*reread == *source);

    const auto wrong = qicad::Board::read(directory / "copy.kicad_pro");
    REQUIRE(!wrong);
    CHECK(wrong.error().code == qicad::ErrorCode::InvalidFileName);

    std::ofstream(directory / "newer.kicad_pcb") << "(kicad_pcb (version 20990101))";
    const auto refused = source->write(directory / "newer.kicad_pcb");
    REQUIRE(!refused);
    CHECK(refused.error().code == qicad::ErrorCode::UnsupportedVersion);

    std::ofstream(directory / "broken.kicad_pcb") << "(kicad_pcb (version 20260206)\n  (net 1 \"unterminated)\n)";
    const auto broken = qicad::Board::read(directory / "broken.kicad_pcb");
    REQUIRE(!broken);
    CHECK(broken.error().code == qicad::ErrorCode::InvalidSyntax);
    CHECK(broken.error().message.find("broken.kicad_pcb") != std::string::npos);
    CHECK(broken.error().message.find("line 2") != std::string::npos);
    fs::remove_all(directory);
}

TEST_CASE("board: finding items") {
    using namespace qicad;
    board::SegmentItem power;
    power.net = qicad::NetName{"+5V"};
    power.uuid() = Uuid("00000000-0000-0000-0000-000000000001");
    board::ViaItem signal;
    signal.net = qicad::NetName{"SDA"};
    signal.uuid() = Uuid("00000000-0000-0000-0000-000000000002");
    board::FootprintInstanceItem part;
    part.uuid() = Uuid("00000000-0000-0000-0000-000000000003");
    board::PadItem pad;
    pad.net = qicad::NetName{"+5V"};
    part.footprint.items.push_back(pad);
    board::SegmentItem floating;
    board::Content content;
    content.items = {power, signal, part, floating};
    Board board(std::move(content));

    // The nets the items use, in order of first use; updated as the items change.
    CHECK((board.nets() == std::vector<qicad::NetName>{{"+5V"}, {"SDA"}}));
    REQUIRE_OK(board.transaction("Edit", [&](auto& m) { return m.removeItem(board.itemIds()[0]); }));
    CHECK((board.nets() == std::vector<qicad::NetName>{{"SDA"}, {"+5V"}}));
    REQUIRE(board.undo());
    CHECK((board.nets() == std::vector<qicad::NetName>{{"+5V"}, {"SDA"}}));

    CHECK_EQ(board.items(qicad::NetName{"+5V"}).size(), std::size_t{2});
    const std::vector<qicad::NetName> nets = {{"SDA"}, {"+5V"}};
    CHECK_EQ(board.items(nets).size(), std::size_t{3});

    project::NetSettings settings;
    settings.netclassPatterns.emplace_back("+*V", "Power");
    project::Content projectContent;
    projectContent.netSettings = settings;
    const Project project(std::move(projectContent));
    const auto powerItems = board.items(qicad::NetClass{"Power"}, project).pointers();
    REQUIRE(powerItems.size() == 2);
    CHECK(qicad::holdsAlternative<board::SegmentItem>(*powerItems[0]));
    CHECK(qicad::holdsAlternative<board::FootprintInstanceItem>(*powerItems[1]));
    CHECK_EQ(board.items(qicad::NetClass{"Default"}, project).size(), std::size_t{1});
    CHECK_EQ(project.primaryNetClass(qicad::NetName{"+5V"}), qicad::NetClass{"Power"});
    CHECK_EQ(project.primaryNetClass(qicad::NetName{"SDA"}), qicad::NetClass{"Default"});
    CHECK((board.nets(qicad::NetClass{"Power"}, project) == std::vector<qicad::NetName>{{"+5V"}}));
    CHECK((board.nets(qicad::NetClass{"Default"}, project) == std::vector<qicad::NetName>{{"SDA"}}));

    project::NetSettings assigned;
    assigned.netclassAssignments["SDA"] = {"I2C", "Signal"};
    assigned.netclassAssignments["SCL"] = {"I2C"};
    assigned.netclassPatterns.emplace_back("S*", "Other");
    project::Content assignedContent;
    assignedContent.netSettings = assigned;
    const Project assignedProject(std::move(assignedContent));
    // Each class assigned or matched, none configured, so all at one priority and in name order.
    CHECK((assignedProject.netClasses(qicad::NetName{"SDA"}) == std::vector<qicad::NetClass>{{"I2C"}, {"Other"}, {"Signal"}}));
    CHECK_EQ(assignedProject.effectiveNetClassName(qicad::NetName{"SDA"}), std::string{"I2C,Other,Signal"});
    CHECK_EQ(assignedProject.primaryNetClass(qicad::NetName{"SX"}), qicad::NetClass{"Other"});

    // A net is in a class just when netClasses() says so, even where Default fills
    // in a setting its classes lack.
    project::NetSettings filled;
    filled.classes.push_back(project::NetClass{.name = "Default", .clearance = 0.2});
    filled.classes.push_back(project::NetClass{.name = "Power", .priority = 1});
    filled.netclassPatterns.emplace_back("+*V", "Power");
    project::Content filledContent;
    filledContent.netSettings = filled;
    const Project filledProject(std::move(filledContent));
    CHECK_EQ(filledProject.effectiveNetClassName(qicad::NetName{"+5V"}), std::string{"Power,Default"});
    for (const char* name : {"Default", "Power", "Other"}) {
        const qicad::NetClass netClass{name};
        const auto members = board.nets(netClass, filledProject);
        for (const auto& net : board.nets()) {
            CHECK_EQ(std::ranges::contains(filledProject.netClasses(net), netClass), std::ranges::contains(members, net));
        }
    }
    CHECK((board.nets(qicad::NetClass{"Default"}, filledProject) == std::vector<qicad::NetName>{{"SDA"}}));

    const auto& all = board.itemIds();
    const std::vector<ItemId> ids = {all[3], all[1], ItemId{9999}};
    CHECK_EQ(board.items(ids).size(), std::size_t{2});
    CHECK(board.item(all[1]).has_value());
    CHECK(!board.item(ItemId{9999}).has_value());

    const std::vector<Uuid> uuids = {Uuid("00000000-0000-0000-0000-000000000002")};
    REQUIRE(board.items(uuids).size() == 1);
    auto found = board.item(Uuid("00000000-0000-0000-0000-000000000003"));
    REQUIRE(found.has_value());
    CHECK(qicad::holdsAlternative<board::FootprintInstanceItem>(*found));
    CHECK(!board.item(Uuid("00000000-0000-0000-0000-000000000009")).has_value());
}

TEST_CASE("board: pads and vias on layers") {
    const std::string body =
        "(layers (0 \"F.Cu\" signal) (4 \"In1.Cu\" signal) (6 \"In2.Cu\" signal) (2 \"B.Cu\" signal) (5 \"F.SilkS\" user))\n"
        "(footprint \"L:SMD\" (layer \"F.Cu\") (pad \"1\" smd rect (at 0 0) (size 1 1) (layers \"F.Cu\" \"F.Mask\")))\n"
        "(footprint \"L:THT\" (layer \"F.Cu\") (pad \"1\" thru_hole circle (at 0 0) (size 1 1) (drill 0.5) (layers \"*.Cu\" \"*.Mask\")))\n"
        "(footprint \"L:NPTH\" (layer \"F.Cu\") (pad \"\" np_thru_hole circle (at 0 0) (size 1 1) (drill 1) (layers \"*.Cu\")))\n"
        "(footprint \"L:FB\" (layer \"F.Cu\") (pad \"1\" thru_hole circle (at 0 0) (size 1 1) (drill 0.5) (layers \"F&B.Cu\")))\n"
        "(via blind (at 0 0) (size 0.6) (drill 0.3) (layers \"In1.Cu\" \"F.Cu\"))\n"
        "(via (at 0 0) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\"))\n"
        "(segment (start 0 0) (end 1 0) (width 0.2) (layer \"F.Cu\"))";
    const auto b = qicad::Board::parse(board(body));
    REQUIRE_OK(b);
    const auto& items = b->items();
    REQUIRE(items.size() == 7);
    CHECK(b->copperLayerCount() == 4);
    const std::vector<std::uint16_t> all = {0, 4, 6, 2, 5, 9};
    const auto expect = [&](std::size_t item, std::vector<bool> on) {
        const auto map = b->hasPadOnLayers(items[item], all);
        for (std::size_t i = 0; i < all.size(); ++i) {
            CHECK(map.at(all[i]) == on[i]);
            CHECK(b->hasPadOnLayer(items[item], all[i]) == on[i]);
        }
    };
    expect(0, {true, false, false, false, false, false});
    expect(1, {true, true, true, true, false, false});
    expect(2, {false, false, false, false, false, false});
    expect(3, {true, false, false, true, false, false});
    expect(4, {true, true, false, false, false, false});
    expect(5, {true, true, true, true, false, false});
    expect(6, {false, false, false, false, false, false});
}

TEST_CASE("board: pads() iterates the pads of every footprint") {
    const auto parsed = qicad::Board::parse(fixture("full.kicad_pcb"));
    REQUIRE_OK(parsed);
    std::vector<std::string> numbers;
    for (const auto& pad : parsed->pads()) {
        numbers.push_back(pad.number);
    }
    CHECK(numbers == (std::vector<std::string>{"1", "2"}));
}

TEST_CASE("Board::componentClasses merges stored and assigned classes") {
    auto board = qicad::Board::parse(
        "(kicad_pcb (version 20260206) (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal))\n"
        "  (footprint \"Lib:R\" (layer \"F.Cu\") (at 0 0 90) (sheetname \"/Power/\") (component_classes (class \"Zeta\"))\n"
        "    (property \"Reference\" \"R1\" (at 0 0) (layer \"F.Cu\")) (property \"Kind\" \"chip\" (at 0 0) (layer \"F.Cu\"))\n"
        "    (variant (name \"V\") (field (name \"Kind\") (value \"lead\"))))\n"
        "  (footprint \"Lib:C\" (layer \"B.Cu\") (at 0 0) (sheetname \"/Audio/\")\n"
        "    (property \"Reference\" \"C2\" (at 0 0) (layer \"B.Cu\"))))");
    REQUIRE_OK(board);
    const auto& resistor = *qicad::get<qicad::board::FootprintInstanceItemPtr>(board->items()[0]);
    const auto& capacitor = *qicad::get<qicad::board::FootprintInstanceItemPtr>(board->items()[1]);
    const auto classes = [&](const std::string& assignments, const qicad::board::FootprintInstanceItem& footprint, bool sheets = false,
                             std::optional<std::string> variant = std::nullopt) {
        auto project = qicad::Project::parse(R"({"component_class_settings": {"sheet_component_classes": {"enabled": )" +
                                             std::string(sheets ? "true" : "false") + R"(}, "assignments": [)" + assignments + "]}}");
        REQUIRE_OK(project);
        qicad::Environment environment;
        environment.project = &*project;
        environment.variant = variant;
        return board->componentClasses(footprint, environment);
    };
    const auto assignment = [](const std::string& name, const std::string& op, const std::string& conditions) {
        return R"({"component_class": ")" + name + R"(", "conditions_operator": ")" + op + R"(", "conditions": {)" + conditions + "}}";
    };
    using List = std::optional<qicad::StringList>;

    // Stored classes, with every matching assignment's, deduplicated and sorted.
    CHECK(classes(assignment("Alpha", "ALL", R"("REFERENCE": {"primary": " C9 , R1 "}, "SIDE": {"primary": "Front"})") + "," +
                      assignment("Zeta", "ANY", "") + "," + assignment("Beta", "ALL", R"("SIDE": {"primary": "Back"})"),
                  resistor) == List(qicad::StringList{"Alpha", "Zeta"}));
    // ANY with one true predicate; an Any side and empty rotation add none.
    CHECK(classes(assignment("A", "ANY", R"("FOOTPRINT": {"primary": "Lib:X"}, "ROTATION": {"primary": "90"})") + "," +
                      assignment("B", "ALL", R"("SIDE": {"primary": "Any"}, "ROTATION": {"primary": ""})") + "," +
                      assignment("C", "ALL", R"("ROTATION": {"primary": "0"})"),
                  resistor) == List(qicad::StringList{"A", "B", "Zeta"}));
    // Field values take the variant's overrides.
    const std::string kind = assignment("Lead", "ALL", R"("FOOTPRINT_FIELD": {"primary": "Kind", "secondary": " lead "})");
    CHECK(classes(kind, resistor) == List(qicad::StringList{"Zeta"}));
    CHECK(classes(kind, resistor, false, "V") == List(qicad::StringList{"Lead", "Zeta"}));
    // Sheet paths match by wildcard, a final slash ignored.
    CHECK(classes(assignment("S", "ALL", R"("SHEET_NAME": {"primary": "/Pow*"})"), resistor) == List(qicad::StringList{"S", "Zeta"}));
    CHECK(classes(assignment("S", "ALL", R"("SHEET_NAME": {"primary": "/Pow?"})"), resistor) == List(qicad::StringList{"Zeta"}));
    // Sheet classes name each footprint's own sheet.
    CHECK(classes("", capacitor, true) == List(qicad::StringList{"/Audio/"}));
    // A valid custom expression is not evaluated, so the classes are undecided
    // unless another predicate decides; an invalid one voids its assignment.
    CHECK(!classes(assignment("X", "ALL", R"("CUSTOM": {"primary": "A.Type == 'Footprint'"})"), resistor));
    CHECK(classes(assignment("X", "ALL", R"("CUSTOM": {"primary": "A.Type == 'Footprint'"}, "SIDE": {"primary": "Back"})"), resistor) ==
          List(qicad::StringList{"Zeta"}));
    CHECK(classes(assignment("X", "ALL", R"("CUSTOM": {"primary": "A.Type == ("})"), resistor) == List(qicad::StringList{"Zeta"}));
    // Rotations compare as angles from -180 up to 180 degrees.
    CHECK(classes(assignment("Turned", "ALL", R"("ROTATION": {"primary": "-270"})"), resistor) == List(qicad::StringList{"Turned", "Zeta"}));
}

TEST_CASE("a footprint variant's exclude_from_sim may be a bare flag") {
    auto board = qicad::Board::parse("(kicad_pcb (version 20260828) (footprint \"L:F\" (variant (name \"v\") (exclude_from_sim))))");
    REQUIRE_OK(board);
    const auto& items = qicad::get<qicad::board::FootprintInstanceItemPtr>(board->items().front())->footprint.items;
    CHECK(qicad::get<qicad::board::FootprintVariant>(items.front()).excludeFromSimulation == std::optional<bool>(true));
}

TEST_CASE("board: an arc through three points on a line is a segment") {
    const std::string id = "a0000000-0000-4000-8000-0000000000e1";
    const auto b = qicad::Board::parse(board(
        "(arc (start 1 1) (mid 4 1) (end 9 1) (width 0.25) (layer \"F.Cu\") (net \"GND\") (locked yes) (uuid \"" + id +
        "\"))\n"
        "(gr_arc (start 0 0) (mid 1 1) (end 2 2) (stroke (width 0.1) (type solid)) (layer \"Dwgs.User\") (uuid \"a0000000-0000-4000-8000-0000000000e2\"))"));
    REQUIRE_OK(b);
    const auto segments = all_of<qicad::board::SegmentItem>(b->items());
    REQUIRE(segments.size() == 1U);
    CHECK((segments[0].position().position == qicad::Point2d{1, 1}));
    CHECK((segments[0].end == qicad::Vector2d{8, 0}));
    CHECK_EQ(*segments[0].width, 0.25);
    CHECK_EQ(segments[0].layer(), std::string("F.Cu"));
    CHECK_EQ(segments[0].net->name, std::string("GND"));
    CHECK(segments[0].locked() == std::optional(true));
    CHECK(segments[0].uuid() == qicad::Uuid(id));
    CHECK(all_of<qicad::board::TrackArcItem>(b->items()).empty());
    const auto shapes = all_of<qicad::board::ShapeItem>(b->items());
    REQUIRE(shapes.size() == 1U);
    const auto* line = qicad::getIf<qicad::geo::Line2d>(&shapes[0].shape);
    REQUIRE(line != nullptr);
    CHECK((line->start == qicad::Point2d{0, 0} && line->end == qicad::Point2d{2, 2}));
    CHECK(shapes[0].uuid() == qicad::Uuid("a0000000-0000-4000-8000-0000000000e2"));
}

TEST_CASE("board: backdrills that drill nothing are not written") {
    const auto b = qicad::Board::parse(
        board("(via (at 1 1) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (backdrill (size 0) (layers \"B.Cu\" \"F.Cu\")) (tertiary_drill (size 0.4)))\n"
              "(via (at 2 1) (size 0.6) (drill 0.3) (layers \"F.Cu\" \"B.Cu\") (backdrill (size 0.5) (layers \"B.Cu\" \"F.Cu\")))"));
    REQUIRE_OK(b);
    const auto text = b->serialize();
    REQUIRE_OK(text);
    const auto first = text->find("(backdrill");
    CHECK(first != std::string::npos);
    CHECK(text->find("(backdrill", first + 1) == std::string::npos);
    CHECK(text->find("(tertiary_drill") == std::string::npos);
}
