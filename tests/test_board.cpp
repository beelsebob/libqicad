// Reading, writing and validating .kicad_pcb boards.
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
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

    /// A minimal board around `body`, at `version`.
    std::string board(const std::string& body, const std::string& version = "20260206") {
        return "(kicad_pcb (version " + version + ") (net 1 \"GND\")\n" + body + "\n)";
    }

    void expect_error(const std::string& text, kicad::ErrorCode code, const std::string& fragment) {
        const auto result = kicad::parse_board(text);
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

}  // namespace

TEST_CASE("board: full fixture parses with typed values") {
    const auto parsed = kicad::parse_board(fixture("full.kicad_pcb"));
    REQUIRE_OK(parsed);
    const kicad::Board& b = *parsed;

    CHECK_EQ(b.version(), 20260206);
    CHECK_EQ(*b.generator(), std::string("pcbnew"));
    CHECK_EQ(*b.general()->thickness, 1.6);
    CHECK_EQ(b.paper()->name, std::string("A4"));
    CHECK_EQ(*b.title_block()->title, std::string("Test \"board\""));
    CHECK_EQ(*b.title_block()->company, std::string("Example\tCo"));
    CHECK_EQ(b.title_block()->comments.at(9), std::string("line\nbreak AB"));
    REQUIRE(b.layers() && b.layers()->size() == 5U);
    CHECK_EQ(*(*b.layers())[1].display_name, std::string("Bottom"));
    CHECK((*b.layers())[2].type == kicad::board::LayerType::User);
    CHECK((*b.layers())[4].hidden);
    REQUIRE(b.setup());
    CHECK_EQ(*b.setup()->pad_to_mask_clearance, 0.0);
    REQUIRE(b.setup()->stackup && b.setup()->stackup->layers.size() == 1U);
    CHECK_EQ(b.setup()->stackup->layers[0].name, std::string("F.Cu"));
    CHECK_EQ(*b.setup()->stackup->layers[0].type, std::string("copper"));
    CHECK_EQ(*b.setup()->stackup->layers[0].properties.thickness, 0.035);
    CHECK_EQ(*b.setup()->stackup->copper_finish, std::string("ENIG"));
    REQUIRE(b.setup()->extra.size() == 1U);  // the plot settings are kept as they are
    CHECK_EQ(std::get<kicad::Unrecognized>(b.setup()->extra[0]).name(), std::string("pcbplotparams"));
    CHECK_EQ(b.properties().at(0).value, std::string("B"));
    CHECK_EQ(b.nets().size(), 3U);
    CHECK_EQ(b.nets()[0].name, std::string(""));
    CHECK_EQ(b.leading_comments().size(), 1U);
    CHECK_EQ(b.trailing_comments().size(), 1U);

    const auto footprints = all_of<kicad::board::FootprintInstance>(b.items());
    REQUIRE(footprints.size() == 1U);
    const auto& fp = footprints[0];
    CHECK_EQ(fp.footprint.lib_id(), std::string("Resistor_SMD:R_0603"));
    REQUIRE(fp.transform.has_value());
    CHECK_EQ(fp.transform->rotate, 90.0);
    CHECK((*fp.footprint.attributes() == kicad::StringList{"smd", "future_attr"}));
    const auto props = all_of<kicad::board::FootprintProperty>(fp.footprint.items());
    REQUIRE(props.size() == 2U);
    CHECK_EQ(props[1].value, std::string("10k"));
    CHECK_EQ(*props[1].attributes.hide, true);
    CHECK(*props[1].attributes.effects->font.bold);
    CHECK(props[1].attributes.effects->justify->horizontal == kicad::HorizontalJustify::Left);
    CHECK(props[1].attributes.effects->justify->vertical == kicad::VerticalJustify::Bottom);
    const auto texts = all_of<kicad::board::FootprintText>(fp.footprint.items());
    REQUIRE(texts.size() == 1U);
    CHECK(texts[0].role == kicad::board::TextRole::User);
    CHECK_EQ(*texts[0].attributes.effects->font.face, std::string("KiCad Font"));
    CHECK_EQ(*texts[0].attributes.effects->font.height, 0.4);
    const auto graphics = all_of<kicad::board::Graphic>(fp.footprint.items());
    REQUIRE(graphics.size() == 2U);
    CHECK(graphics[1].stroke->type == kicad::StrokeType::DashDot);
    CHECK(graphics[1].fill->type == kicad::board::FillType::No);
    const auto pads = all_of<kicad::board::Pad>(fp.footprint.items());
    REQUIRE(pads.size() == 2U);
    CHECK(pads[0].shape == kicad::board::PadShape::RoundRect);
    CHECK_EQ(pads[0].net->name, std::string("GND"));
    CHECK(pads[0].extra.empty());
    CHECK_EQ(*pads[0].zone_connect, std::int64_t{2});
    CHECK(pads[1].drill->oval);
    CHECK_EQ(*pads[1].drill->height, 0.8);
    CHECK_EQ(pads[1].drill->offset->x, 0.1);
    CHECK(pads[1].chamfer->top_left && pads[1].chamfer->bottom_right && !pads[1].chamfer->top_right);
    CHECK_EQ(*pads[1].at->angle, 90.0);
    const auto models = all_of<kicad::board::Model3D>(fp.footprint.items());
    REQUIRE(models.size() == 1U);
    CHECK_EQ(models[0].path, std::string("${KICAD_3DMODEL_DIR}/R_0603.wrl"));
    CHECK((*models[0].scale == kicad::board::Vector3{1, 1, 1}));
    // The comment inside the footprint is kept in place, before fp_text.
    bool comment_before_text = false;
    for (std::size_t i = 0; i + 1 < fp.footprint.items().size(); ++i) {
        if (std::holds_alternative<kicad::Comment>(fp.footprint.items()[i])) {
            comment_before_text = std::holds_alternative<kicad::board::FootprintText>(fp.footprint.items()[i + 1]);
        }
    }
    CHECK(comment_before_text);

    const auto board_graphics = all_of<kicad::board::Graphic>(b.items());
    REQUIRE(board_graphics.size() == 5U);
    CHECK_EQ(board_graphics[1].stroke->color->r, 255);
    CHECK(board_graphics[2].shape == kicad::board::GraphicShape::Arc);
    CHECK_EQ(board_graphics[3].pts->size(), 3U);
    const auto text = all_of<kicad::board::Text>(b.items()).at(0);
    CHECK_EQ(text.text, std::string("Hello"));
    CHECK((*text.at == kicad::Placement{10, 10, std::nullopt}));
    CHECK_EQ(*text.layer, std::string("F.SilkS"));
    CHECK_EQ(*text.effects->font.height, 1.0);
    const auto target = all_of<kicad::board::Target>(b.items()).at(0);
    CHECK(target.shape == kicad::board::TargetShape::Plus);
    CHECK_EQ(*target.size, 5.0);
    CHECK_EQ(*target.layer, std::string("Edge.Cuts"));

    const auto vias = all_of<kicad::board::Via>(b.items());
    REQUIRE(vias.size() == 2U);
    CHECK(vias[0].type == kicad::board::ViaType::Through);
    CHECK(vias[1].type == kicad::board::ViaType::Blind);
    CHECK_EQ(*vias[1].free, true);
    CHECK_EQ(vias[1].layers->end, std::string("In1.Cu"));
    CHECK_EQ(all_of<kicad::board::TrackArc>(b.items()).at(0).mid.y, 15.0);

    const auto zones = all_of<kicad::board::Zone>(b.items());
    REQUIRE(zones.size() == 2U);
    CHECK_EQ(zones[0].layers->size(), 2U);
    CHECK(zones[0].hatch->style == kicad::board::HatchStyle::Edge);
    CHECK(*zones[0].fill->filled);
    CHECK(zones[0].fill->mode == kicad::board::ZoneFillMode::Hatch);
    CHECK_EQ(zones[0].fill->extra.size(), 2U);  // tuning members kept
    CHECK_EQ(zones[0].filled_polygons.at(0).pts.size(), 3U);
    CHECK(zones[1].keepout->tracks == kicad::board::KeepoutRule::NotAllowed);
    CHECK(zones[1].keepout->pads == kicad::board::KeepoutRule::Allowed);
    CHECK(zones[1].connect_pads->mode == kicad::board::PadConnection::ThruHoleOnly);

    const auto groups = all_of<kicad::Group>(b.items());
    REQUIRE(groups.size() == 1U);
    CHECK_EQ(groups[0].members.size(), 2U);
    CHECK_EQ(*groups[0].locked, true);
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
        "  (aux_axis_origin 10 20) (grid_origin 1 2)\n"
        "  (pcbplotparams (outputdirectory \"gerbers/\")))";
    const auto b = kicad::parse_board(board(body));
    REQUIRE_OK(b);
    REQUIRE(b->setup() && b->setup()->stackup);
    const auto& setup = *b->setup();
    const auto& stackup = *setup.stackup;
    REQUIRE(stackup.layers.size() == 3U);
    CHECK_EQ(*stackup.layers[0].properties.color, std::string("Green"));
    CHECK_EQ(*stackup.layers[0].properties.epsilon_r, 3.3);
    const auto& dielectric = stackup.layers[2];
    CHECK_EQ(dielectric.name, std::string("dielectric 1"));
    CHECK(dielectric.properties.thickness_locked);
    REQUIRE(dielectric.sublayers.size() == 1U);
    CHECK_EQ(*dielectric.sublayers[0].thickness, 0.2);
    CHECK(!dielectric.sublayers[0].thickness_locked);
    CHECK_EQ(*dielectric.sublayers[0].epsilon_r, 4.6);
    CHECK_EQ(dielectric.sublayers[0].extra.size(), 1U);  // kept in its own section
    CHECK(stackup.edge_connector == kicad::board::EdgeConnector::Bevelled);
    CHECK(*stackup.castellated_pads);
    CHECK_EQ(*setup.pad_to_paste_clearance_ratio, -0.1);
    CHECK(*setup.allow_soldermask_bridges_in_footprints);
    // The older flat form names the protected sides.
    CHECK((setup.tenting == kicad::board::ViaProtection{true, false, {}}));
    CHECK((setup.covering == kicad::board::ViaProtection{false, true, {}}));
    CHECK(!*setup.capping);
    CHECK(*setup.filling);
    CHECK((*setup.aux_axis_origin == kicad::Point{10, 20}));
    CHECK_EQ(setup.extra.size(), 1U);

    const auto out = kicad::serialize_board(*b);
    REQUIRE_OK(out);
    const std::string flat = test::flat(*out);
    CHECK(flat.find("(thickness 0.1 locked) (material \"FR4\") (epsilon_r 4.5) (loss_tangent 0.02) addsublayer (thickness 0.2)") != std::string::npos);
    CHECK(flat.find("(tenting (front yes) (back no))") != std::string::npos);
    CHECK(flat.find("(edge_connector bevelled)") != std::string::npos);
    const auto again = kicad::parse_board(*out);
    REQUIRE_OK(again);
    CHECK((again->setup() == b->setup()));

    // A stackup section member has a closed set of values.
    expect_error(board("(setup (stackup (layer \"dielectric 1\" (dielectric_model wavy))))", "20261018"), kicad::ErrorCode::InvalidValue, "wavy");
    expect_error(board("(setup (tenting sideways))"), kicad::ErrorCode::InvalidValue, "sideways");
}

TEST_CASE("board: custom pad primitives and padstacks") {
    const std::string body =
        "(footprint \"L:F\" (layer \"F.Cu\")\n"
        "  (pad \"1\" smd custom (at 0 0) (size 1 1) (layers \"F.Cu\")\n"
        "    (primitives\n"
        "      (gr_poly (pts (xy 0 0) (xy 1 0) (xy 1 1)) (width 0.1) (fill yes))\n"
        "      (gr_circle (end 0.5 0) (center 0 0) (stroke (width 0.2) (type solid)))\n"
        "      (gr_bbox (start 0 0) (end 1 1)))\n"
        "    (padstack (mode front_inner_back)\n"
        "      (layer \"Inner\" (shape roundrect) (size 0.8 0.8) (offset 0.1 0) (roundrect_rratio 0.25) (chamfer top_left) (zone_connect 2)\n"
        "        (thermal_bridge_width 0.3) (future 1))\n"
        "      (layer \"B.Cu\" (shape custom) (size 1 1) (primitives (gr_line (start 0 0) (end 1 0) (width 0.1)))))))";
    const auto b = kicad::parse_board(board(body));
    REQUIRE_OK(b);
    const auto fp = all_of<kicad::board::FootprintInstance>(b->items()).at(0);
    const auto pad = all_of<kicad::board::Pad>(fp.footprint.items()).at(0);
    REQUIRE(pad.primitives && pad.primitives->size() == 3U);
    const auto& poly = std::get<kicad::board::Graphic>((*pad.primitives)[0]);
    CHECK(poly.shape == kicad::board::GraphicShape::Poly);
    CHECK_EQ(*poly.stroke->width, 0.1);  // the direct width
    CHECK(!poly.stroke->type);
    CHECK(std::get<kicad::board::Graphic>((*pad.primitives)[1]).stroke->type == kicad::StrokeType::Solid);
    CHECK_EQ(std::get<kicad::Unrecognized>((*pad.primitives)[2]).name(), std::string("gr_bbox"));
    REQUIRE(pad.padstack && pad.padstack->layers.size() == 2U);
    CHECK(pad.padstack->mode == kicad::board::PadstackMode::FrontInnerBack);
    const auto& inner = pad.padstack->layers[0];
    CHECK_EQ(inner.name, std::string("Inner"));
    CHECK(inner.shape == kicad::board::PadShape::RoundRect);
    CHECK((*inner.size == kicad::Size{0.8, 0.8}));
    CHECK((*inner.offset == kicad::Point{0.1, 0}));
    CHECK(inner.chamfer->top_left);
    CHECK_EQ(*inner.zone_connect, 2);
    CHECK_EQ(*inner.thermal_bridge_width, 0.3);
    CHECK_EQ(inner.extra.size(), 1U);
    REQUIRE(pad.padstack->layers[1].primitives && pad.padstack->layers[1].primitives->size() == 1U);

    const auto out = kicad::serialize_board(*b);
    REQUIRE_OK(out);
    const std::string flat = test::flat(*out);
    CHECK(flat.find("(gr_poly (pts (xy 0 0) (xy 1 0) (xy 1 1)) (width 0.1) (fill yes))") != std::string::npos);
    CHECK(flat.find("(gr_circle (end 0.5 0) (center 0 0) (stroke (width 0.2) (type solid)))") != std::string::npos);
    CHECK(flat.find("(padstack (mode front_inner_back) (layer \"Inner\" (shape roundrect) (size 0.8 0.8) (offset 0.1 0)") != std::string::npos);
    const auto again = kicad::parse_board(*out);
    REQUIRE_OK(again);
    CHECK((all_of<kicad::board::Pad>(all_of<kicad::board::FootprintInstance>(again->items()).at(0).footprint.items()).at(0) == pad));

    // The simulation type is typed (and refused by the written format).
    const auto sim = kicad::parse_board(board("(footprint \"L:F\" (pad \"1\" smd rect (sim_electrical_type sink)))", "20261018"));
    REQUIRE_OK(sim);
    CHECK(all_of<kicad::board::Pad>(all_of<kicad::board::FootprintInstance>(sim->items()).at(0).footprint.items()).at(0).sim_electrical_type ==
          kicad::board::PadSimulationType::Sink);
    expect_error(board("(footprint \"L:F\" (pad \"1\" smd rect (padstack (mode sideways))))"), kicad::ErrorCode::InvalidValue, "sideways");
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
    const auto b = kicad::parse_board(board(body));
    REQUIRE_OK(b);
    const auto text = all_of<kicad::board::Text>(b->items()).at(0);
    CHECK(text.knockout);
    CHECK_EQ(*text.at->angle, 90.0);
    CHECK_EQ(text.extra.size(), 1U);  // the render cache is kept
    const auto box = all_of<kicad::board::TextBox>(b->items()).at(0);
    CHECK((*box.end == kicad::Point{10, 5}));
    CHECK((*box.margins == kicad::Margins{0.5, 0.5, 0.5, 0.5}));
    CHECK(*box.border);
    const auto table = all_of<kicad::board::Table>(b->items()).at(0);
    CHECK_EQ(*table.column_count, 2);
    CHECK(*table.border->external);
    CHECK(!*table.separators->cols);
    CHECK((*table.column_widths == std::vector<double>{10, 20}));
    REQUIRE(table.cells.size() == 2U);
    CHECK_EQ(table.cells[1].text, std::string("b"));
    CHECK((*table.cells[0].span == kicad::CellSpan{1, 1}));
    const auto image = all_of<kicad::board::Image>(b->items()).at(0);
    CHECK_EQ(*image.scale, 0.5);
    CHECK(!image.data_delimited);
    CHECK((*image.data == kicad::StringList{"iVBORw0KGgo=", "AAAA"}));
    const auto dims = all_of<kicad::board::Dimension>(b->items());
    REQUIRE(dims.size() == 1U);
    CHECK(dims[0].type == kicad::board::DimensionType::Aligned);
    CHECK_EQ(*dims[0].height, 2.0);
    CHECK_EQ(dims[0].text->text, std::string("10 mm"));
    CHECK_EQ(*dims[0].format->precision, 4);
    CHECK(dims[0].style->arrow_direction == kicad::board::ArrowDirection::Outward);
    CHECK_EQ(raw_lists(b->items(), "dimension").size(), 1U);  // the pre-typed form is kept
    CHECK(all_of<kicad::board::Target>(b->items()).at(0).shape == kicad::board::TargetShape::X);
    const auto generated = all_of<kicad::board::Generated>(b->items()).at(0);
    CHECK_EQ(generated.type, std::string("tuning_pattern"));
    CHECK_EQ(generated.members.size(), 2U);
    CHECK_EQ(generated.extra.size(), 1U);  // the generator's settings
    CHECK(!*b->embedded_fonts());
    REQUIRE(b->embedded_files() && b->embedded_files()->size() == 1U);
    CHECK(std::get<kicad::EmbeddedFile>(b->embedded_files()->at(0)).type == kicad::EmbeddedFileType::Font);

    const auto out = kicad::serialize_board(*b);
    REQUIRE_OK(out);
    const std::string flat = test::flat(*out);
    CHECK(flat.find("(layer \"F.SilkS\" knockout)") != std::string::npos);
    CHECK(flat.find("(generated (uuid \"g\") (type tuning_pattern) (name \"Tuning\") (layer \"F.Cu\") (corner_radius_percent 80) (members \"s1\" \"s2\"))") !=
          std::string::npos);
    CHECK(flat.find("(embedded_files (file (name \"f.ttf\") (type font) (data | AAAA |) (checksum \"ABCD\")))") != std::string::npos);
    const auto again = kicad::parse_board(*out);
    REQUIRE_OK(again);
    CHECK((again->items() == b->items()));
    CHECK((again->embedded_files() == b->embedded_files()));

    expect_error(board("(target circle (at 0 0))"), kicad::ErrorCode::InvalidValue, "circle");
    expect_error(board("(dimension (type spiral) (layer \"F.Fab\"))"), kicad::ErrorCode::InvalidValue, "spiral");
    expect_error(board("(table (column_count 1))"), kicad::ErrorCode::MissingRequiredField, "cells");
}

TEST_CASE("board: round trip is lossless") {
    const auto first = kicad::parse_board(fixture("full.kicad_pcb"));
    REQUIRE_OK(first);
    const auto text = kicad::serialize_board(*first);
    REQUIRE_OK(text);
    const auto second = kicad::parse_board(*text);
    REQUIRE_OK(second);
    CHECK(*first == *second);
    // Serializing again is stable.
    const auto again = kicad::serialize_board(*second);
    REQUIRE_OK(again);
    CHECK_EQ(*again, *text);
    CHECK(text->starts_with("# Hand-written test board"));
    CHECK(text->find("(version 20260206)") != std::string::npos);
}

TEST_CASE("board: a 2022 board is converted to the current format") {
    const auto parsed = kicad::parse_board(fixture("legacy.kicad_pcb"));
    REQUIRE_OK(parsed);
    const kicad::Board& b = *parsed;
    CHECK_EQ(b.version(), 20221018);  // the source version
    CHECK_EQ(b.paper()->name, std::string("A4"));
    CHECK(b.paper()->portrait);
    CHECK_EQ(b.properties().at(0).value, std::string("a|b"));  // '|' allowed before 20240706

    const auto fp = all_of<kicad::board::FootprintInstance>(b.items()).at(0);
    CHECK_EQ(fp.footprint.lib_id(), std::string("Lib:Old"));
    CHECK_EQ(*fp.uuid, kicad::Uuid("5A1B2C3D"));  // from tstamp
    CHECK_EQ(*fp.locked, true);                   // bare keyword
    // (at 10 20 180) becomes a unit-scale transform.
    REQUIRE(fp.transform.has_value());
    CHECK((fp.transform->translate == kicad::Point{10, 20}));
    CHECK_EQ(fp.transform->rotate, 180.0);
    CHECK((fp.transform->scale == kicad::Point{1, 1}));
    // Text keeps its local position; its absolute legacy angle becomes
    // relative to the footprint rotation.
    const auto texts = all_of<kicad::board::FootprintText>(fp.footprint.items());
    REQUIRE(texts.size() == 2U);
    CHECK((*texts[0].attributes.at == kicad::Placement{1, 0, -180.0}));
    CHECK((*texts[1].attributes.at == kicad::Placement{0, 2, -90.0}));
    CHECK_EQ(*texts[0].attributes.hide, true);
    CHECK_EQ(*texts[0].attributes.effects->font.bold, true);
    // Other children keep their local coordinates.
    CHECK((*all_of<kicad::board::Graphic>(fp.footprint.items()).at(0).start == kicad::Point{-1, 0}));
    // A footprint zone is mapped from board coordinates into the footprint frame.
    const auto fp_zone = all_of<kicad::board::Zone>(fp.footprint.items()).at(0);
    const auto& outline = fp_zone.polygons.at(0).pts;
    REQUIRE(outline.size() == 3U);
    CHECK((std::get<kicad::Point>(outline[0]) == kicad::Point{0, 0}));
    CHECK((std::get<kicad::Point>(outline[1]) == kicad::Point{-2, 0}));
    CHECK((std::get<kicad::Point>(outline[2]) == kicad::Point{-2, -1}));
    CHECK_EQ(fp_zone.net->name, std::string("GND"));  // (net 1) resolved

    const auto pad = all_of<kicad::board::Pad>(fp.footprint.items()).at(0);
    CHECK_EQ(pad.net->name, std::string("GND"));  // (net 1 GND) validated
    CHECK_EQ(*pad.locked, true);                  // (locked)
    CHECK_EQ(all_of<kicad::board::Segment>(b.items()).at(0).net->name, std::string("GND"));
    const auto via = all_of<kicad::board::Via>(b.items()).at(0);
    CHECK_EQ(via.net->name, std::string("GND"));
    CHECK_EQ(*via.free, true);
    CHECK_EQ(*via.locked, true);                                                       // (locked true)
    CHECK_EQ(all_of<kicad::board::Zone>(b.items()).at(0).net->name, std::string(""));  // net 0
    CHECK_EQ(*all_of<kicad::Group>(b.items()).at(0).uuid, kicad::Uuid("5A1B2C42"));    // from id

    const auto out = kicad::serialize_board(b);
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
    const auto reread = kicad::parse_board(*out);
    REQUIRE_OK(reread);
    // Converting again is the identity.
    kicad::Board expected = b;
    expected.version() = kicad::board::versions::current;
    CHECK(*reread == expected);
}

TEST_CASE("board: a 2020 board converts page, module, legacy arcs and widths") {
    const auto parsed = kicad::parse_board(fixture("legacy_2020.kicad_pcb"));
    REQUIRE_OK(parsed);
    CHECK_EQ(parsed->paper()->name, std::string("A4"));                              // from page
    const auto fp = all_of<kicad::board::FootprintInstance>(parsed->items()).at(0);  // from module
    CHECK_EQ(fp.footprint.lib_id(), std::string("Lib:Arc"));
    // Legacy (start C) (end S) (angle A): S is kept as the start, and the
    // mid and end points are S rotated about C by A/2 and A (positive is
    // clockwise on screen, since Y grows downward).
    const auto arc = all_of<kicad::board::Graphic>(parsed->items()).at(0);
    REQUIRE(arc.shape == kicad::board::GraphicShape::Arc);
    CHECK((*arc.start == kicad::Point{1, 0}));
    CHECK((*arc.mid == kicad::Point{0.707107, 0.707107}));
    CHECK((*arc.end == kicad::Point{0, 1}));
    const auto fp_arc = all_of<kicad::board::Graphic>(fp.footprint.items()).at(0);
    CHECK((*fp_arc.start == kicad::Point{2, 0}));
    CHECK((*fp_arc.mid == kicad::Point{1.414214, -1.414214}));  // negative sweep kept signed
    CHECK((*fp_arc.end == kicad::Point{0, -2}));
    // Legacy (width W) becomes a solid stroke of that width.
    REQUIRE(arc.stroke.has_value());
    CHECK_EQ(*arc.stroke->width, 0.1);
    CHECK(arc.stroke->type == kicad::StrokeType::Solid);
    CHECK(arc.extra.empty());
    CHECK_EQ(*fp_arc.stroke->width, 0.12);
    CHECK(fp_arc.stroke->type == kicad::StrokeType::Solid);
    // Tracks keep their own width member.
    CHECK_EQ(*all_of<kicad::board::Segment>(parsed->items()).at(0).width, 0.25);
    const auto out = kicad::serialize_board(*parsed);
    REQUIRE_OK(out);
    CHECK(out->find("(paper \"A4\")") != std::string::npos);
    CHECK(out->find("(angle") == std::string::npos);
    CHECK(out->find("(mid 0.707107 0.707107)") != std::string::npos);
    CHECK(test::flat(*out).find("(stroke (width 0.1) (type solid))") != std::string::npos);
    // The width rule ends before 20211229, and a legacy graphic cannot have both.
    const auto before = kicad::parse_board(board("(gr_line (start 0 0) (end 1 0) (width 0.2))", "20211228"));
    REQUIRE_OK(before);
    CHECK(all_of<kicad::board::Graphic>(before->items()).at(0).stroke->type == kicad::StrokeType::Solid);
    const auto after = kicad::parse_board(board("(gr_line (start 0 0) (end 1 0) (width 0.2))", "20211229"));
    REQUIRE_OK(after);
    CHECK(!all_of<kicad::board::Graphic>(after->items()).at(0).stroke.has_value());
    expect_error(board("(gr_line (start 0 0) (end 1 0) (width 0.2) (stroke (width 0.2)))", "20211228"), kicad::ErrorCode::DuplicateEntry,
                 "cannot also have (stroke");
    // The arc boundary is inclusive: 20210925 is still legacy, 20210926 is not.
    CHECK(kicad::parse_board(board("(gr_arc (start 0 0) (end 1 0) (angle 90))", "20210925")).has_value());
    expect_error(board("(gr_arc (start 0 0) (end 1 0) (angle 90))", "20210926"), kicad::ErrorCode::MissingRequiredField, "(mid ...)");
    expect_error(board("(gr_arc (start 0 0) (mid 1 1) (end 1 0))", "20210925"), kicad::ErrorCode::InvalidValue, "legacy centre/start/angle");
}

TEST_CASE("board: legacy forms are selected by the declared version") {
    using kicad::ErrorCode;
    expect_error(board("(page A4)"), ErrorCode::InvalidValue, "spelling before format 20200512");
    expect_error(board("(paper \"A4\")", "20200101"), ErrorCode::InvalidValue, "begins at format 20200512");
    // Either footprint spelling is accepted at any version, also unversioned.
    CHECK(kicad::parse_board(board("(module \"L:F\")")).has_value());
    CHECK(kicad::parse_board(board("(footprint \"L:F\")", "20201101")).has_value());
    CHECK(kicad::parse_board("(kicad_pcb (module \"L:F\"))").has_value());
    // Net references.
    expect_error(board("(segment (start 0 0) (end 1 1) (net 1 \"GND\"))"), ErrorCode::InvalidDimensions, "segment[0]/net");
    expect_error(board("(segment (start 0 0) (end 1 1) (net \"GND\"))", "20250101"), ErrorCode::TypeMismatch, "expected an integer");
    expect_error(board("(segment (start 0 0) (end 1 1) (net 7))", "20250101"), ErrorCode::InvalidValue, "net code 7 is not defined");
    expect_error(board("(footprint \"L:F\" (pad \"1\" smd rect (net 1)))", "20250101"), ErrorCode::InvalidDimensions, "(net CODE NAME)");
    expect_error(board("(footprint \"L:F\" (pad \"1\" smd rect (net 1 \"VCC\")))", "20250101"), ErrorCode::InvalidValue, "is \"GND\" on the board");
    // A current board names nets; digits are a name, not a code.
    const auto named = kicad::parse_board(board("(segment (start 0 0) (end 1 1) (net 1))"));
    REQUIRE_OK(named);
    CHECK_EQ(all_of<kicad::board::Segment>(named->items()).at(0).net->name, std::string("1"));
    // Footprint placement: either form is accepted for recovery, and the
    // version chooses how the children are read.
    const auto current_at = kicad::parse_board(board("(footprint \"L:F\" (at 1 2 90) (fp_text user \"t\" (at 0 0 90) (layer \"F.Fab\")))", "20260616"));
    REQUIRE_OK(current_at);
    const auto current_fp = all_of<kicad::board::FootprintInstance>(current_at->items()).at(0);
    CHECK((current_fp.transform->translate == kicad::Point{1, 2}));
    CHECK_EQ(*all_of<kicad::board::FootprintText>(current_fp.footprint.items()).at(0).attributes.at->angle, 90.0);  // unchanged
    const auto legacy_transform =
        kicad::parse_board(board("(footprint \"L:F\" (transform (translate 1 2) (rotate 90) (scale 1 1)) (fp_text user \"t\" (at 0 0 90) "
                                 "(layer \"F.Fab\")))",
                                 "20250101"));
    REQUIRE_OK(legacy_transform);
    const auto legacy_fp = all_of<kicad::board::FootprintInstance>(legacy_transform->items()).at(0);
    CHECK_EQ(legacy_fp.transform->rotate, 90.0);
    CHECK_EQ(*all_of<kicad::board::FootprintText>(legacy_fp.footprint.items()).at(0).attributes.at->angle, 0.0);  // made relative
    // A legacy footprint's transform is kept exactly, scale included...
    const auto scaled = kicad::parse_board(board("(footprint \"L:F\" (transform (translate 0 0) (rotate 0) (scale 2 2)))", "20250101"));
    REQUIRE_OK(scaled);
    CHECK((all_of<kicad::board::FootprintInstance>(scaled->items()).at(0).transform->scale == kicad::Point{2, 2}));
    // ...but `at` placement cannot express the scale, so it is not written.
    const auto unscaled = kicad::serialize_board(scaled.value());
    REQUIRE(!unscaled);
    CHECK(unscaled.error().code == ErrorCode::ConversionRefused);
    expect_error(board("(footprint \"L:F\" (at 0 0) (transform (translate 0 0) (rotate 0) (scale 1 1)))"), ErrorCode::DuplicateEntry, "not both");
}

TEST_CASE("board: footprints are written with at placement in its frame") {
    using kicad::ErrorCode;
    // Read in the transform frame (20260616): children are footprint-relative.
    const auto b = kicad::parse_board(board(R"((footprint "L:F" (version 20260616)
        (transform (translate 10 20) (rotate 90) (scale 1 1))
        (fp_text user "t" (at 1 0 30) (layer "F.Fab"))
        (property "Value" "v" (at 0 0 0) (layer "F.Fab"))
        (zone (layer "F.Cu") (polygon (pts (xy 1 0) (xy 1 1) (xy 0 1))))))"));
    REQUIRE_OK(b);
    const auto text = kicad::serialize_board(*b, kicad::WriteOptions{.allow_version_downgrade = true});
    REQUIRE_OK(text);
    CHECK(text->find("(at 10 20 90)") != std::string::npos);
    CHECK(text->find("(at 1 0 120)") != std::string::npos);  // text angles become absolute
    CHECK(text->find("(at 0 0 90)") != std::string::npos);
    CHECK(test::flat(*text).find("(xy 10 21) (xy 9 21) (xy 9 20)") != std::string::npos);  // zone in board coordinates
    CHECK(text->find("(version 20260616)") == std::string::npos);                          // the board version governs
    // Reading it back gives the same footprint (its own version aside).
    const auto reread = kicad::parse_board(*text);
    REQUIRE_OK(reread);
    auto fp = all_of<kicad::board::FootprintInstance>(b->items()).at(0);
    fp.footprint.version().reset();
    CHECK(all_of<kicad::board::FootprintInstance>(reread->items()).at(0) == fp);

    // A footprint newer than the written format is a downgrade.
    const auto refused = kicad::serialize_board(*b);
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::UnsupportedVersion);

    // Content whose frame under `at` is unspecified cannot be mapped.
    const auto boxed = kicad::parse_board(board(R"((footprint "L:F" (version 20260616)
        (transform (translate 10 20) (rotate 90) (scale 1 1)) (fp_text_box "x" (start 0 0) (end 1 1))))"));
    REQUIRE_OK(boxed);
    const auto unmapped = kicad::serialize_board(*boxed, kicad::WriteOptions{.allow_version_downgrade = true});
    REQUIRE(!unmapped);
    CHECK(unmapped.error().code == ErrorCode::ConversionRefused);
    CHECK(unmapped.error().message.find("fp_text_box") != std::string::npos);
}

TEST_CASE("board: later milestones are read but not written") {
    using kicad::ErrorCode;
    const auto expect_refused = [](const std::string& body, const std::string& what) {
        const auto b = kicad::parse_board(board(body, "20261018"));
        if (!b) {
            test::fail(__FILE__, __LINE__, "could not read: " + b.error().message);
            return;
        }
        const auto r = kicad::serialize_board(*b, kicad::WriteOptions{.validation = kicad::Validation::Lenient, .allow_version_downgrade = true});
        if (r || r.error().code != ErrorCode::ConversionRefused || r.error().message.find(what) == std::string::npos) {
            test::fail(__FILE__, __LINE__, "expected a refusal mentioning " + what + " for: " + body);
        }
    };
    expect_refused("(gr_ellipse (center 0 0) (major_radius 5) (minor_radius 3) (rotation_angle 30))", "20260508");
    expect_refused("(net_chains (net_chain (name \"c\")))", "20260512");
    expect_refused("(zone (fill yes (mode thieving)) (polygon (pts (xy 0 0))))", "20260513");
    expect_refused("(constraint (type \"x\"))", "20260624");
    expect_refused("(grid_item (at 0 0))", "20260728");
    expect_refused("(drill_chart (at 0 0))", "20260901");
    expect_refused("(footprint \"L:F\" (height 1.75))", "20261017");
    expect_refused(
        "(footprint \"L:F\" (fp_ellipse (center 0 0) (major_radius 5) (minor_radius 3) "
        "(rotation_angle 0)))",
        "20260508");
    // Without the later forms, a 20261018 board converts once downgrading is allowed.
    const auto plain = kicad::parse_board(board("(gr_line (start 0 0) (end 1 0))", "20261018"));
    REQUIRE_OK(plain);
    CHECK(!kicad::serialize_board(*plain));
    CHECK(kicad::serialize_board(*plain, kicad::WriteOptions{.allow_version_downgrade = true}).has_value());
}

TEST_CASE("board: forms before their milestone") {
    using kicad::ErrorCode;
    // A structurally valid group before 20200811 is accepted, its `id` as identity.
    const auto early = kicad::parse_board(board(R"((group "g" (id "1234") (members)))", "20200801"));
    REQUIRE_OK(early);
    CHECK_EQ(*all_of<kicad::Group>(early->items()).at(0).uuid, kicad::Uuid("1234"));
    // So are an ellipse and a footprint height (whose output is still refused).
    CHECK(kicad::parse_board(board("(gr_ellipse (center 0 0) (major_radius 2) (minor_radius 1) (rotation_angle 0))", "20250101")));
    CHECK(kicad::parse_board(board("(footprint \"L:F\" (height 1))", "20250101")));
    // Thieving fill is explicitly date-gated.
    const std::string thieving = "(zone (fill yes (mode thieving)) (polygon (pts (xy 0 0))))";
    expect_error(board(thieving, "20260512"), ErrorCode::InvalidValue, "thieving fill begins at format 20260513");
    CHECK(kicad::parse_board(board(thieving, "20260513")).has_value());
}

TEST_CASE("board: field-specific presence booleans") {
    using kicad::ErrorCode;
    expect_error(board("(footprint \"L:F\" (fp_text user \"t\" (locked)))"), ErrorCode::InvalidDimensions, "found 0");
    expect_error(board("(footprint \"L:F\" (fp_text user \"t\" (unlocked)))"), ErrorCode::InvalidDimensions, "found 0");
    expect_error(board("(zone (locked) (polygon (pts (xy 0 0))))"), ErrorCode::InvalidDimensions, "found 0");
    expect_error(board("(group \"g\" (locked) (members))"), ErrorCode::InvalidDimensions, "found 0");
    // The bare legacy flag is positional: elsewhere it makes the group
    // malformed, kept whole leniently and never read as a lock.
    expect_error(board("(group \"g\" (members) locked)"), ErrorCode::InvalidValue, "immediately after the group name");
    const auto late = kicad::parse_board(board("(group \"g\" (members) locked)"), kicad::ReadOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(late);
    CHECK(all_of<kicad::Group>(late->value.items()).empty());
    CHECK_EQ(raw_lists(late->value.items(), "group").size(), 1U);
    // Still presence-compatible: footprint, pad and graphic lock, bare group lock.
    const auto ok = kicad::parse_board(board(R"((footprint "L:F" (locked) (pad "1" smd rect (locked))
        (fp_line (start 0 0) (end 1 0) (layer "F.SilkS") (locked)))
        (group "g" locked (members)))"));
    REQUIRE_OK(ok);
    CHECK_EQ(*all_of<kicad::Group>(ok->items()).at(0).locked, true);
}

TEST_CASE("board: a footprint's own version raises its effective version") {
    using kicad::ErrorCode;
    // A current footprint in an older board: transform placement, current
    // arcs and name-only nets.
    const auto newer = kicad::parse_board(board(R"((footprint "L:F" (version 20260206)
        (transform (translate 1 1) (rotate 0) (scale 1 1))
        (fp_arc (start 0 0) (mid 1 1) (end 2 0) (stroke (width 0.1) (type solid)) (layer "F.SilkS"))
        (pad "1" smd rect (net "GND")))
        (segment (start 0 0) (end 1 0) (net 1)))",
                                                "20201201"));
    REQUIRE_OK(newer);
    const auto fp = all_of<kicad::board::FootprintInstance>(newer->items()).at(0);
    CHECK((fp.transform->translate == kicad::Point{1, 1}));
    CHECK((*all_of<kicad::board::Graphic>(fp.footprint.items()).at(0).mid == kicad::Point{1, 1}));
    CHECK_EQ(all_of<kicad::board::Pad>(fp.footprint.items()).at(0).net->name, std::string("GND"));
    // '|' splits atoms inside the newer footprint only.
    expect_error(board("(footprint \"L:F\" (version 20260206) (descr a|b))", "20201201"), ErrorCode::InvalidDimensions, "found 3");
    CHECK(kicad::parse_board(board("(footprint \"L:F\" (descr a|b))", "20201201")).has_value());
    CHECK_EQ(all_of<kicad::board::Segment>(newer->items()).at(0).net->name, std::string("GND"));  // board rules outside
    // An older footprint version never lowers the board's.
    expect_error(board("(footprint \"L:F\" (version 20200101) (fp_arc (start 0 0) (end 1 0) (angle 90) "
                       "(layer \"F.SilkS\")))"),
                 ErrorCode::MissingRequiredField, "mid");
    expect_error(board("(footprint \"L:F\" (version 20990101))"), ErrorCode::UnsupportedVersion, "20990101");
}

TEST_CASE("board: legacy text boxes stay in their frame") {
    using kicad::ErrorCode;
    const std::string text = board(R"((footprint "L:F" (version 20250101) (at 5 5 90)
        (fp_text user "t" (at 0 0 90) (layer "F.Fab"))
        (fp_text_box "x" (start 0 0) (end 1 1))
        (point (at 6 5) (size 1) (layer "F.Fab") (uuid "p"))))",
                                   "20250101");
    const auto b = kicad::parse_board(text);
    REQUIRE_OK(b);
    const auto fp = all_of<kicad::board::FootprintInstance>(b->items()).at(0);  // typed, not verbatim
    REQUIRE(fp.unresolved_frame.has_value());
    CHECK(*fp.unresolved_frame == *fp.transform);
    CHECK_EQ(*all_of<kicad::board::FootprintText>(fp.footprint.items()).at(0).attributes.at->angle, 0.0);
    CHECK((all_of<kicad::board::ReferencePoint>(fp.footprint.items()).at(0).at == kicad::Point{0, -1}));  // full inverse transform
    // Written with the same placement, the text box is unchanged and the
    // other children are mapped back.
    const auto out = kicad::serialize_board(*b);
    REQUIRE_OK(out);
    CHECK(out->find("(at 5 5 90)") != std::string::npos);
    CHECK(test::flat(*out).find("(fp_text_box \"x\" (start 0 0) (end 1 1))") != std::string::npos);
    CHECK(test::flat(*out).find("(point (at 6 5)") != std::string::npos);
    CHECK(out->find("(version 20250101)") == std::string::npos);
    const auto reread = kicad::parse_board(*out);
    REQUIRE_OK(reread);
    auto expected = fp;
    expected.footprint.version().reset();
    CHECK(all_of<kicad::board::FootprintInstance>(reread->items()).at(0) == expected);
    // Moved, it cannot be written.
    auto moved = *b;
    std::get<kicad::board::FootprintInstance>(moved.items().at(0)).transform->translate = {7, 7};
    const auto refused = kicad::serialize_board(moved);
    REQUIRE(!refused);
    CHECK(refused.error().code == ErrorCode::ConversionRefused);
}

TEST_CASE("board: legacy zone outlines with arcs, and unknown outline records") {
    using kicad::ErrorCode;
    const std::string text = board(R"((footprint "L:F" (at 5 5 90)
        (zone (layer "F.Cu") (polygon (pts (xy 6 5) (arc (start 6 5) (mid 7 6) (end 5 7)))))
        (zone (layer "F.Cu") (polygon (pts (xy 6 5) (bezier (xy 1 1)))))))",
                                   "20250101");
    const auto b = kicad::parse_board(text);
    REQUIRE_OK(b);
    const auto fp = all_of<kicad::board::FootprintInstance>(b->items()).at(0);  // typed, not verbatim
    const auto zones = all_of<kicad::board::Zone>(fp.footprint.items());
    REQUIRE(zones.size() == 2U);
    // Every point of an arc record gets the full inverse transform...
    CHECK((std::get<kicad::Point>(zones[0].polygons[0].pts[0]) == kicad::Point{0, -1}));
    CHECK((std::get<kicad::PathArc>(zones[0].polygons[0].pts[1]) == kicad::PathArc{{0, -1}, {1, -2}, {2, 0}}));
    // ...but an unknown record keeps its zone as read, under the placement.
    CHECK((std::get<kicad::Point>(zones[1].polygons[0].pts[0]) == kicad::Point{6, 5}));
    REQUIRE(fp.unresolved_frame.has_value());
    // Written with that placement, both come back as read.
    const auto out = kicad::serialize_board(*b);
    REQUIRE_OK(out);
    CHECK(test::flat(*out).find("(xy 6 5) (arc (start 6 5) (mid 7 6) (end 5 7))") != std::string::npos);
    CHECK(test::flat(*out).find("(xy 6 5) (bezier (xy 1 1))") != std::string::npos);
    // Moved, the unknown record cannot follow.
    auto moved = *b;
    std::get<kicad::board::FootprintInstance>(moved.items().at(0)).transform->rotate = 0;
    REQUIRE(!kicad::serialize_board(moved));
}

TEST_CASE("board: image scales from 20260623") {
    // 37.8 px/cm: corrected PPI 96, legacy PPI 94.
    const std::string png = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAACXBIWXMAAA7EAAAOxAGVKw4bAAAADElEQVR4nGP4z8AAAAMBAQDJ/pLvAAAAAElFTkSuQmCC";
    const std::string bmp = "Qk06AAAAAAAAADYAAAAoAAAAAQAAAAEAAAABABgAAAAAAAQAAADEDgAAxA4AAAAAAAAAAAAAAAD/AA==";
    const auto scale_of = [](const kicad::Board& b) {
        const auto image = all_of<kicad::board::Image>(b.items()).at(0);
        return image.scale.value_or(-1.0);
    };
    const auto newer = kicad::parse_board(board("(image (at 0 0) (layer \"F.Fab\") (scale 2) (data |" + png + "|))", "20260623"));
    REQUIRE_OK(newer);
    CHECK_EQ(scale_of(*newer), 2.0 * 94 / 96);  // held with the written (legacy) meaning
    const auto missing = kicad::parse_board(board("(image (at 0 0) (data |" + bmp + "|))", "20261018"));
    REQUIRE_OK(missing);
    CHECK_EQ(scale_of(*missing), 94.0 / 96);  // a missing scale is 1; BMP resolution from its header
    const auto older = kicad::parse_board(board("(image (at 0 0) (scale 2) (data |" + png + "|))", "20260206"));
    REQUIRE_OK(older);
    CHECK_EQ(scale_of(*older), 2.0);  // already the written meaning
    REQUIRE_OK(kicad::serialize_board(*newer, kicad::WriteOptions{.allow_version_downgrade = true}));
}

TEST_CASE("board: later-milestone forms are read and refused on output") {
    using kicad::ErrorCode;
    const auto refused = [](const std::string& body, const std::string& what) {
        const auto b = kicad::parse_board(board(body, "20261018"));
        if (!b) {
            test::fail(__FILE__, __LINE__, "could not read: " + b.error().message);
            return;
        }
        const auto r = kicad::serialize_board(*b, kicad::WriteOptions{.validation = kicad::Validation::Lenient, .allow_version_downgrade = true});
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
    const auto b = kicad::parse_board(board(text, "20260826"));
    REQUIRE_OK(b);
    const auto texts = all_of<kicad::board::FootprintText>(all_of<kicad::board::FootprintInstance>(b->items()).at(0).footprint.items());
    CHECK_EQ(*texts.at(0).attributes.effects->font.thickness, 0.24);  // rendered width: 0.15 x 1.6
    // The KiCad stroke font named explicitly converts too.
    const auto named = kicad::parse_board(
        board(R"((gr_text "d" (at 0 0) (layer "F.SilkS") (effects (font (face "KiCad Font") (size 1 1) (thickness 0.1) (bold yes)))))", "20260826"));
    REQUIRE_OK(named);
    CHECK(kicad::serialize_board(*named, kicad::WriteOptions{.allow_version_downgrade = true}).value_or("").find("(thickness 0.16)") != std::string::npos);
    CHECK_EQ(*texts.at(1).attributes.effects->font.thickness, 0.15);  // not bold
    const auto out = kicad::serialize_board(*b, kicad::WriteOptions{.allow_version_downgrade = true});
    REQUIRE_OK(out);
    CHECK(out->find("(thickness 0.24)") != std::string::npos);
    // Not a stroke font.
    CHECK(test::flat(*out).find("(face \"Arial\") (size 1 1) (thickness 0.15)") != std::string::npos);
    // Before the milestone the thickness is already the rendered width.
    const auto old = kicad::parse_board(board(text, "20260206"));
    REQUIRE_OK(old);
    CHECK_EQ(*all_of<kicad::board::FootprintText>(all_of<kicad::board::FootprintInstance>(old->items()).at(0).footprint.items())
                  .at(0)
                  .attributes.effects->font.thickness,
             0.15);
}

TEST_CASE("board: unquoted atoms with a vertical bar from older content") {
    // In an unknown form quoting would change the atom's kind: refused.
    const auto unknown = kicad::parse_board(board("(future a|b)", "20240101"));
    REQUIRE_OK(unknown);
    const auto refused = kicad::serialize_board(*unknown);
    REQUIRE(!refused);
    CHECK(refused.error().code == kicad::ErrorCode::ConversionRefused);
    // A known string field is written quoted.
    const auto known = kicad::parse_board(board("(property \"k\" a|b)", "20240101"));
    REQUIRE_OK(known);
    CHECK(kicad::serialize_board(*known).value_or("").find("(property \"k\" \"a|b\")") != std::string::npos);
}

TEST_CASE("board: uuid and tstamp - the last one wins") {
    const auto b = kicad::parse_board(board("(segment (start 0 0) (end 1 1) (uuid \"first\") (tstamp \"second\"))"));
    REQUIRE_OK(b);
    CHECK_EQ(*all_of<kicad::board::Segment>(b->items()).at(0).uuid, kicad::Uuid("second"));
    const auto text = kicad::serialize_board(*b);
    REQUIRE_OK(text);
    CHECK(text->find("(uuid \"second\")") != std::string::npos);
    CHECK(text->find("first") == std::string::npos);
}

TEST_CASE("board: format versions") {
    expect_error("(kicad_pcb (version 20261019))", kicad::ErrorCode::UnsupportedVersion, "newer");
    // A board without a version is the legacy 20201115 fallback.
    const auto unversioned = kicad::parse_board(
        "(kicad_pcb (generator \"x\") (net 1 \"GND\") (segment (start 0 0) "
        "(end 1 0) (net 1)))");
    REQUIRE_OK(unversioned);
    CHECK_EQ(unversioned->version(), std::int64_t{20201115});
    CHECK_EQ(all_of<kicad::board::Segment>(unversioned->items()).at(0).net->name, std::string("GND"));  // code resolved
    CHECK(kicad::parse_board("(kicad_pcb (version 20261018))").has_value());
    expect_error("(kicad_pcb (version 2026.1))", kicad::ErrorCode::TypeMismatch, "integer");
    expect_error("(not_a_board (version 1))", kicad::ErrorCode::InvalidValue, "kicad_pcb");

    // Lenient mode preserves a newer board with a warning, but it is not
    // written back unless the downgrade is explicit.
    const auto lenient = kicad::parse_board("(kicad_pcb (version 20300101) (future (x 1)))", kicad::ReadOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(lenient);
    CHECK_EQ(lenient->diagnostics.size(), 1U);
    CHECK(lenient->diagnostics[0].code == kicad::ErrorCode::UnsupportedVersion);
    const auto refused = kicad::serialize_board(lenient->value);
    REQUIRE(!refused);
    CHECK(refused.error().code == kicad::ErrorCode::UnsupportedVersion);
    const auto downgraded = kicad::serialize_board(lenient->value, kicad::WriteOptions{.allow_version_downgrade = true});
    REQUIRE_OK(downgraded);
    CHECK(downgraded->find("(version 20260206)") != std::string::npos);
    CHECK(test::flat(*downgraded).find("(future (x 1))") != std::string::npos);
}

TEST_CASE("board: vertical bar rule from 20240706") {
    // From 20240706 `|` is a token of its own: a|b is three tokens.
    expect_error(board("(property \"k\" a|b)"), kicad::ErrorCode::InvalidDimensions, "found 4");
    CHECK(kicad::parse_board(board("(property \"k\" \"a|b\")")).has_value());
    CHECK(kicad::parse_board(board("(property \"k\" a|b)", "20240705")).has_value());
    expect_error(board("(a|b 1)"), kicad::ErrorCode::InvalidSyntax, "cannot begin a list");
    const auto data = kicad::parse_board(board("(embedded_files (file (name \"f\") (data |AAAA|)))"));
    REQUIRE_OK(data);
    const auto text = kicad::serialize_board(*data);
    REQUIRE_OK(text);
    CHECK(text->find("(data | AAAA |)") != std::string::npos);
}

TEST_CASE("board: field validation") {
    using kicad::ErrorCode;
    const std::string fp = "(footprint \"L:F\" (layer \"F.Cu\") ";
    expect_error(board(fp + "(pad \"1\" surface rect (at 0 0)))"), ErrorCode::InvalidValue, "not one of");
    expect_error(board(fp + "(pad \"1\" smd round-rect (at 0 0)))"), ErrorCode::InvalidValue, "round-rect");
    expect_error(board(fp + "(pad \"1\" smd rect (size 1)))"), ErrorCode::InvalidDimensions, "pad[0]/size");
    expect_error(board(fp + "(pad \"1\" smd rect (drill oval 1)))"), ErrorCode::InvalidDimensions, "drill oval");
    expect_error(board(fp + "(pad \"1\" smd rect (chamfer top)))"), ErrorCode::InvalidValue, "chamfer corner");
    expect_error(board(fp + "(fp_line (start 0 0) (end 1 1) (stroke (width 0.1) (type dash-dot))))"), ErrorCode::InvalidValue, "dash-dot");
    expect_error(board(fp + "(property \"Reference\" \"R1\" (effects (font (size 1 1)) (justify left right))))"), ErrorCode::InvalidValue,
                 "more than one horizontal");
    expect_error(board(fp + "(property \"Reference\" \"R1\" (effects (justify left))))"), ErrorCode::MissingRequiredField, "(font ...)");
    expect_error(board(fp + "(transform (translate 0 0) (rotate 0)))"), ErrorCode::MissingRequiredField, "(scale ...)");
    expect_error(board("(segment (start 0 0) (end 1 1) (width 0.1) (width 0.2))"), ErrorCode::DuplicateEntry, "segment[0]/width");
    expect_error(board("(segment (start 0 0) (end 1 x))"), ErrorCode::TypeMismatch, "expected a number");
    expect_error(board("(segment (start 0 0) (end 1 1e999))"), ErrorCode::OutOfRange, "finite");
    expect_error(board("(segment (start 0 0))"), ErrorCode::MissingRequiredField, "(end ...)");
    expect_error(board("(via (at 0 0) (size 1) (layers \"F.Cu\" \"B.Cu\"))"), ErrorCode::MissingRequiredField, "(drill ...)");
    expect_error(board("(via (at 0 0) (size 1) (drill 0.5) (layers \"F.Cu\"))"), ErrorCode::InvalidDimensions, "via[0]/layers");
    expect_error(board("(via blind micro (at 0 0) (size 1) (drill 0.5) (layers \"F.Cu\" \"B.Cu\"))"), ErrorCode::InvalidValue, "at most one type");
    expect_error(board("(via (at 0 0) (size 1) (drill 0.5) (layers \"F.Cu\" \"B.Cu\") (locked maybe))"), ErrorCode::InvalidValue, "not a boolean");
    // `true` is legacy tolerance only for the listed compatibility fields.
    expect_error(board("(zone (layer \"F.Cu\") (filled_polygon (island true) (pts (xy 0 0))))"), ErrorCode::InvalidValue, "not a boolean");
    expect_error(board("(gr_curve (pts (xy 0 0) (xy 1 1) (xy 2 2)) (layer \"F.SilkS\"))"), ErrorCode::InvalidDimensions, "exactly four");
    expect_error(board("(gr_poly (pts (xy 0 0) 5) (layer \"F.SilkS\"))"), ErrorCode::InvalidValue, "point records");
    expect_error(board("(zone (hatch dotted 0.5))"), ErrorCode::InvalidValue, "dotted");
    expect_error(board("(zone (keepout (tracks forbidden)))"), ErrorCode::InvalidValue, "forbidden");
    expect_error(board("(zone (fill yes (mode spiral)))"), ErrorCode::InvalidValue, "spiral");
    expect_error(board("(net 1 \"VCC\")"), ErrorCode::DuplicateEntry, "net code 1");
    expect_error(board("(title_block (comment 10 \"x\"))"), ErrorCode::OutOfRange, "1..9");
    expect_error(board("(layers (0 \"F.Cu\" copper))"), ErrorCode::InvalidValue, "copper");
    expect_error(board("(layers (0 \"F.Cu\" signal) (1 \"F.Cu\" signal))"), ErrorCode::DuplicateEntry, "F.Cu");
    expect_error(board("(paper \"User\" 100)"), ErrorCode::InvalidDimensions, "width and a height");
    expect_error(board("(general (thickness 1.6)) (general (thickness 1.6))"), ErrorCode::DuplicateEntry, "general");
}

TEST_CASE("board: unknown forms and members are preserved") {
    const std::string text = board(
        "(gr_line (start 0 0) (end 1 1) (layer \"F.SilkS\") (future_member 1 2) (uuid \"u\"))\n"
        "(segment (start 0 0) (end 1 1) (shiny yes))\n"
        "(zone (layer \"F.Cu\") (fill_segments (layer \"F.Cu\") (pts (xy 0 0))) (polygon (pts (xy 0 0) (arc (start 0 0) (mid 1 1) (end 2 0)) (spline (xy 1 "
        "1)))))\n"
        "(dimension (type aligned) (layer \"F.Fab\") (uuid \"d\"))\n"
        "(future_top_level (anything \"here\"))");
    const auto b = kicad::parse_board(text);
    REQUIRE_OK(b);
    const auto line = all_of<kicad::board::Graphic>(b->items()).at(0);
    REQUIRE(line.extra.size() == 1U);
    CHECK_EQ(std::get<kicad::Unrecognized>(line.extra[0]).name(), std::string("future_member"));
    const auto zone = all_of<kicad::board::Zone>(b->items()).at(0);
    CHECK_EQ(zone.extra.size(), 1U);  // fill_segments
    // An arc record is typed; an unknown outline record stays in place inside pts.
    REQUIRE(zone.polygons.at(0).pts.size() == 3U);
    CHECK(std::holds_alternative<kicad::PathArc>(zone.polygons[0].pts[1]));
    CHECK_EQ(std::get<kicad::Unrecognized>(zone.polygons[0].pts[2]).name(), std::string("spline"));
    CHECK_EQ(all_of<kicad::board::Dimension>(b->items()).size(), 1U);

    const auto out = kicad::serialize_board(*b);
    REQUIRE_OK(out);
    for (const std::string_view kept : std::initializer_list<std::string_view>{
             "(future_member 1 2)", "(shiny yes)", "(fill_segments", "(arc (start 0 0) (mid 1 1)", "(dimension (type aligned)",
             "(future_top_level (anything \"here\"))"}) {
        CHECK(test::flat(*out).find(kept) != std::string::npos);
    }
}

TEST_CASE("board: lenient mode keeps invalid data verbatim") {
    const std::string text = board(
        "(segment (start 0 0) (end 1 1) (width wide) (layer \"F.Cu\"))\n"
        "(via (at 0 0))\n"
        "(gr_line (start 0 0) (end 1 1) (stroke (width 0.1) (type wavy)))");
    CHECK(!kicad::parse_board(text).has_value());
    const auto result = kicad::parse_board(text, kicad::ReadOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(result);
    CHECK_EQ(result->diagnostics.size(), 5U);  // width, 3 missing via members, stroke type
    const auto seg = all_of<kicad::board::Segment>(result->value.items()).at(0);
    CHECK(!seg.width.has_value());
    CHECK_EQ(std::get<kicad::Unrecognized>(seg.extra.at(0)).name(), std::string("width"));  // invalid member kept
    CHECK_EQ(raw_lists(result->value.items(), "via").size(), 1U);                           // invalid object kept
    // An invalid member of a nested form is kept inside that form.
    const auto line = all_of<kicad::board::Graphic>(result->value.items()).at(0);
    REQUIRE(line.stroke.has_value());
    CHECK(!line.stroke->type.has_value());
    CHECK_EQ(std::get<kicad::Unrecognized>(line.stroke->extra.at(0)).name(), std::string("type"));

    // Strict writing refuses the preserved invalid data; lenient writing keeps it.
    CHECK(!kicad::serialize_board(result->value).has_value());
    const auto out = kicad::serialize_board(result->value, kicad::WriteOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(out);
    CHECK(out->find("(width wide)") != std::string::npos);
    CHECK(out->find("(type wavy)") != std::string::npos);
    CHECK(!kicad::validate_board(result->value).empty());
}

TEST_CASE("board: building a board from code") {
    kicad::Board b = kicad::Board();
    b.layers() = std::vector<kicad::board::LayerDefinition>{
        {0, "F.Cu", kicad::board::LayerType::Signal, false, std::nullopt}, {2, "B.Cu", kicad::board::LayerType::Signal, false, std::nullopt}};
    b.nets() = {{0, ""}, {1, "GND"}};
    kicad::board::Segment s;
    s.start = {0, 0};
    s.end = {10, 0};
    s.width = 0.25;
    s.layer = "F.Cu";
    s.net = kicad::board::NetRef{"GND"};
    s.uuid = kicad::Uuid("seg");
    b.items().emplace_back(s);
    kicad::board::Via v;
    v.type = kicad::board::ViaType::Micro;
    v.at = {10, 0};
    v.size = 0.3;
    v.drill = 0.1;
    v.layers = kicad::board::ViaLayers{"F.Cu", "In1.Cu"};
    b.items().emplace_back(v);

    const auto text = kicad::serialize_board(b);
    REQUIRE_OK(text);
    CHECK(text->find("(generator \"kicad_rw\")") != std::string::npos);
    CHECK(text->find("(0 \"F.Cu\" signal)") != std::string::npos);
    CHECK(test::flat(*text).find("(via micro (at 10 0)") != std::string::npos);
    const auto reread = kicad::parse_board(*text);
    REQUIRE_OK(reread);
    CHECK(*reread == b);
}

TEST_CASE("board: writer rejects invalid models") {
    {
        kicad::Board b = kicad::Board();
        kicad::board::Segment s;
        s.end = {std::numeric_limits<double>::infinity(), 0};
        b.items().emplace_back(s);
        // Not writable even leniently.
        const auto r = kicad::serialize_board(b, kicad::WriteOptions{.validation = kicad::Validation::Lenient});
        REQUIRE(!r);
        CHECK(r.error().code == kicad::ErrorCode::OutOfRange);
    }
    {
        kicad::Board b = kicad::Board();
        kicad::board::Graphic g;
        g.shape = kicad::board::GraphicShape::Circle;  // missing center and end
        g.layer = "F.SilkS";
        b.items().emplace_back(g);
        const auto r = kicad::serialize_board(b);
        REQUIRE(!r);
        CHECK(r.error().code == kicad::ErrorCode::MissingRequiredField);
        CHECK_EQ(kicad::validate_board(b).size(), 2U);
    }
    {
        kicad::Board b = kicad::Board();
        kicad::board::Via v;
        v.type = static_cast<kicad::board::ViaType>(42);
        b.items().emplace_back(v);
        const auto r = kicad::serialize_board(b, kicad::WriteOptions{.validation = kicad::Validation::Lenient});
        REQUIRE(!r);
        CHECK(r.error().code == kicad::ErrorCode::InvalidValue);
    }
    {
        // Whatever version a board was read from, it is written as current.
        kicad::Board b = kicad::Board();
        b.version() = 20250101;
        kicad::board::FootprintInstance f;
        f.footprint.lib_id() = "L:F";
        f.transform = kicad::board::FootprintTransform{};
        b.items().emplace_back(f);
        const auto r = kicad::serialize_board(b);
        REQUIRE_OK(r);
        CHECK(r->find("(version 20260206)") != std::string::npos);
    }
}

TEST_CASE("board: files") {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "kicad_rw_board_test";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const auto source = kicad::read_board(fs::path(KICAD_RW_TEST_DATA_DIR) / "full.kicad_pcb");
    REQUIRE_OK(source);
    const fs::path target = dir / "copy.kicad_pcb";
    REQUIRE_OK(kicad::write_board(target, *source));
    const auto reread = kicad::read_board(target);
    REQUIRE_OK(reread);
    CHECK(*reread == *source);

    const auto wrong = kicad::read_board(dir / "copy.kicad_pro");
    REQUIRE(!wrong);
    CHECK(wrong.error().code == kicad::ErrorCode::InvalidFileName);

    std::ofstream(dir / "newer.kicad_pcb") << "(kicad_pcb (version 20990101))";
    const auto refused = kicad::write_board(dir / "newer.kicad_pcb", *source);
    REQUIRE(!refused);
    CHECK(refused.error().code == kicad::ErrorCode::UnsupportedVersion);

    std::ofstream(dir / "broken.kicad_pcb") << "(kicad_pcb (version 20260206)\n  (net 1 \"unterminated)\n)";
    const auto broken = kicad::read_board(dir / "broken.kicad_pcb");
    REQUIRE(!broken);
    CHECK(broken.error().code == kicad::ErrorCode::InvalidSyntax);
    CHECK(broken.error().message.find("broken.kicad_pcb") != std::string::npos);
    CHECK(broken.error().message.find("line 2") != std::string::npos);
    fs::remove_all(dir);
}
