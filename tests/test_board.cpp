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

/// Raw (untyped) list items with the given head.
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

/// A minimal board around `body`, at `version`.
std::string board(const std::string& body, const std::string& version = "20261018") {
    return "(kicad_pcb (version " + version + ") (net 1 \"GND\")\n" + body + "\n)";
}

void expect_error(const std::string& text, kicad::ErrorCode code, const std::string& fragment) {
    const auto result = kicad::parse_board(text);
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

} // namespace

TEST_CASE("board: full fixture parses with typed values") {
    const auto parsed = kicad::parse_board(fixture("full.kicad_pcb"));
    REQUIRE_OK(parsed);
    const kicad::Board& b = *parsed;

    CHECK_EQ(b.version, 20261018);
    CHECK_EQ(*b.generator, std::string("pcbnew"));
    CHECK_EQ(*b.general->thickness, 1.6);
    CHECK_EQ(b.paper->name, std::string("A4"));
    CHECK_EQ(*b.title_block->title, std::string("Test \"board\""));
    CHECK_EQ(*b.title_block->company, std::string("Example\tCo"));
    CHECK_EQ(b.title_block->comments.at(9), std::string("line\nbreak AB"));
    REQUIRE(b.layers && b.layers->size() == 5U);
    CHECK_EQ(*(*b.layers)[1].display_name, std::string("Bottom"));
    CHECK((*b.layers)[2].type == kicad::LayerType::User);
    CHECK((*b.layers)[4].hidden);
    REQUIRE(b.setup);
    CHECK_EQ(b.setup->args.size(), 3U); // kept verbatim
    CHECK_EQ(b.properties.at(0).value, std::string("B"));
    CHECK_EQ(b.nets.size(), 3U);
    CHECK_EQ(b.nets[0].name, std::string(""));
    CHECK_EQ(b.leading_comments.size(), 1U);
    CHECK_EQ(b.trailing_comments.size(), 1U);

    const auto footprints = all_of<kicad::Footprint>(b.items);
    REQUIRE(footprints.size() == 1U);
    const auto& fp = footprints[0];
    CHECK_EQ(fp.lib_id, std::string("Resistor_SMD:R_0603"));
    REQUIRE(fp.transform.has_value());
    CHECK_EQ(fp.transform->rotate, 90.0);
    CHECK((*fp.attributes == kicad::StringList{"smd", "future_attr"}));
    const auto props = all_of<kicad::FootprintProperty>(fp.items);
    REQUIRE(props.size() == 2U);
    CHECK_EQ(props[1].value, std::string("10k"));
    CHECK_EQ(*props[1].attributes.hide, true);
    CHECK(*props[1].attributes.effects->font.bold);
    CHECK(props[1].attributes.effects->justify->horizontal == kicad::HorizontalJustify::Left);
    CHECK(props[1].attributes.effects->justify->vertical == kicad::VerticalJustify::Bottom);
    const auto texts = all_of<kicad::FootprintText>(fp.items);
    REQUIRE(texts.size() == 1U);
    CHECK(texts[0].role == kicad::TextRole::User);
    CHECK_EQ(*texts[0].attributes.effects->font.face, std::string("KiCad Font"));
    CHECK_EQ(*texts[0].attributes.effects->font.height, 0.4);
    const auto graphics = all_of<kicad::Graphic>(fp.items);
    REQUIRE(graphics.size() == 2U);
    CHECK(graphics[1].stroke->type == kicad::StrokeType::DashDot);
    CHECK(graphics[1].fill->type == kicad::FillType::No);
    const auto pads = all_of<kicad::Pad>(fp.items);
    REQUIRE(pads.size() == 2U);
    CHECK(pads[0].shape == kicad::PadShape::RoundRect);
    CHECK_EQ(pads[0].net->name, std::string("GND"));
    CHECK_EQ(pads[0].extra.size(), 1U); // zone_connect, kept verbatim
    CHECK(pads[1].drill->oval);
    CHECK_EQ(*pads[1].drill->height, 0.8);
    CHECK_EQ(pads[1].drill->offset->x, 0.1);
    CHECK(pads[1].chamfer->top_left && pads[1].chamfer->bottom_right && !pads[1].chamfer->top_right);
    CHECK_EQ(*pads[1].at->angle, 90.0);
    CHECK_EQ(raw_lists(fp.items, "model").size(), 1U);
    // The comment inside the footprint is kept in place, before fp_text.
    bool comment_before_text = false;
    for (std::size_t i = 0; i + 1 < fp.items.size(); ++i) {
        if (std::holds_alternative<kicad::sexpr::Node>(fp.items[i]) &&
            std::get<kicad::sexpr::Node>(fp.items[i]).is_comment()) {
            comment_before_text = std::holds_alternative<kicad::FootprintText>(fp.items[i + 1]);
        }
    }
    CHECK(comment_before_text);

    const auto board_graphics = all_of<kicad::Graphic>(b.items);
    REQUIRE(board_graphics.size() == 6U);
    CHECK_EQ(board_graphics[1].stroke->color->r, 255);
    CHECK(board_graphics[2].shape == kicad::GraphicShape::Arc);
    CHECK_EQ(board_graphics[3].pts->size(), 3U);
    CHECK(board_graphics[5].shape == kicad::GraphicShape::EllipseArc);
    CHECK_EQ(raw_lists(b.items, "gr_text").size(), 1U);
    CHECK_EQ(raw_lists(b.items, "target").size(), 1U);
    CHECK_EQ(raw_lists(b.items, "net_chains").size(), 1U);

    const auto vias = all_of<kicad::Via>(b.items);
    REQUIRE(vias.size() == 2U);
    CHECK(vias[0].type == kicad::ViaType::Through);
    CHECK(vias[1].type == kicad::ViaType::Blind);
    CHECK_EQ(*vias[1].free, true);
    CHECK_EQ(vias[1].layers->end, std::string("In1.Cu"));
    CHECK_EQ(all_of<kicad::TrackArc>(b.items).at(0).mid.y, 15.0);

    const auto zones = all_of<kicad::Zone>(b.items);
    REQUIRE(zones.size() == 2U);
    CHECK_EQ(zones[0].layers->size(), 2U);
    CHECK(zones[0].hatch->style == kicad::HatchStyle::Edge);
    CHECK(*zones[0].fill->filled);
    CHECK(zones[0].fill->mode == kicad::ZoneFillMode::Hatch);
    CHECK_EQ(zones[0].fill->extra.size(), 2U); // tuning members kept
    CHECK_EQ(zones[0].filled_polygons.at(0).pts.size(), 3U);
    CHECK(zones[1].keepout->tracks == kicad::KeepoutRule::NotAllowed);
    CHECK(zones[1].keepout->pads == kicad::KeepoutRule::Allowed);
    CHECK(zones[1].connect_pads->mode == kicad::PadConnection::ThruHoleOnly);

    const auto groups = all_of<kicad::Group>(b.items);
    REQUIRE(groups.size() == 1U);
    CHECK_EQ(groups[0].members.size(), 2U);
    CHECK_EQ(*groups[0].locked, true);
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
    CHECK(text->find("(version 20261018)") != std::string::npos);
}

TEST_CASE("board: a 2022 board is converted to the current format") {
    const auto parsed = kicad::parse_board(fixture("legacy.kicad_pcb"));
    REQUIRE_OK(parsed);
    const kicad::Board& b = *parsed;
    CHECK_EQ(b.version, 20221018); // the source version
    CHECK_EQ(b.paper->name, std::string("A4"));
    CHECK(b.paper->portrait);
    CHECK_EQ(b.properties.at(0).value, std::string("a|b")); // '|' allowed before 20240706

    const auto fp = all_of<kicad::Footprint>(b.items).at(0);
    CHECK_EQ(fp.lib_id, std::string("Lib:Old"));
    CHECK_EQ(*fp.uuid, std::string("5A1B2C3D")); // from tstamp
    CHECK_EQ(*fp.locked, true);                  // bare keyword
    // (at 10 20 180) becomes a unit-scale transform.
    REQUIRE(fp.transform.has_value());
    CHECK((fp.transform->translate == kicad::Point{10, 20}));
    CHECK_EQ(fp.transform->rotate, 180.0);
    CHECK((fp.transform->scale == kicad::Point{1, 1}));
    // Text keeps its local position; its absolute legacy angle becomes
    // relative to the footprint rotation.
    const auto texts = all_of<kicad::FootprintText>(fp.items);
    REQUIRE(texts.size() == 2U);
    CHECK((*texts[0].attributes.at == kicad::Placement{1, 0, -180.0}));
    CHECK((*texts[1].attributes.at == kicad::Placement{0, 2, -90.0}));
    CHECK_EQ(*texts[0].attributes.hide, true);
    CHECK_EQ(*texts[0].attributes.effects->font.bold, true);
    // Other children keep their local coordinates.
    CHECK((*all_of<kicad::Graphic>(fp.items).at(0).start == kicad::Point{-1, 0}));
    // A footprint zone is mapped from board coordinates into the footprint frame.
    const auto fp_zone = all_of<kicad::Zone>(fp.items).at(0);
    const auto& outline = fp_zone.polygons.at(0).pts;
    REQUIRE(outline.size() == 3U);
    CHECK((std::get<kicad::Point>(outline[0]) == kicad::Point{0, 0}));
    CHECK((std::get<kicad::Point>(outline[1]) == kicad::Point{-2, 0}));
    CHECK((std::get<kicad::Point>(outline[2]) == kicad::Point{-2, -1}));
    CHECK_EQ(fp_zone.net->name, std::string("GND")); // (net 1) resolved

    const auto pad = all_of<kicad::Pad>(fp.items).at(0);
    CHECK_EQ(pad.net->name, std::string("GND")); // (net 1 GND) validated
    CHECK_EQ(*pad.locked, true);                 // (locked)
    CHECK_EQ(all_of<kicad::Segment>(b.items).at(0).net->name, std::string("GND"));
    const auto via = all_of<kicad::Via>(b.items).at(0);
    CHECK_EQ(via.net->name, std::string("GND"));
    CHECK_EQ(*via.free, true);
    CHECK_EQ(*via.locked, true); // (locked true)
    CHECK_EQ(all_of<kicad::Zone>(b.items).at(0).net->name, std::string("")); // net 0
    CHECK_EQ(*all_of<kicad::Group>(b.items).at(0).uuid, std::string("5A1B2C42")); // from id

    const auto out = kicad::serialize_board(b);
    REQUIRE_OK(out);
    CHECK(out->find("(version 20261018)") != std::string::npos); // upgraded on save
    CHECK(out->find("(version 20221018)") == std::string::npos);
    CHECK(out->find("(transform (translate 10 20) (rotate 180) (scale 1 1))") != std::string::npos);
    CHECK(out->find("(at 10 20") == std::string::npos);
    CHECK(out->find("tstamp") == std::string::npos);
    CHECK(out->find("(uuid \"5A1B2C3D\")") != std::string::npos);
    CHECK(out->find("(net \"GND\")") != std::string::npos);
    CHECK(out->find("(net 1)") == std::string::npos);
    CHECK(out->find("(net 1 \"GND\")") != std::string::npos); // the board definition
    CHECK(out->find("(locked yes)") != std::string::npos);
    CHECK(out->find("(id ") == std::string::npos);
    const auto reread = kicad::parse_board(*out);
    REQUIRE_OK(reread);
    // Converting again is the identity.
    kicad::Board expected = b;
    expected.version = kicad::pcb_versions::current;
    CHECK(*reread == expected);
}

TEST_CASE("board: a 2020 board converts page, module, legacy arcs and widths") {
    const auto parsed = kicad::parse_board(fixture("legacy_2020.kicad_pcb"));
    REQUIRE_OK(parsed);
    CHECK_EQ(parsed->paper->name, std::string("A4")); // from page
    const auto fp = all_of<kicad::Footprint>(parsed->items).at(0); // from module
    CHECK_EQ(fp.lib_id, std::string("Lib:Arc"));
    // Legacy (start C) (end S) (angle A): S is kept as the start, and the
    // mid and end points are S rotated about C by A/2 and A (positive is
    // clockwise on screen, since Y grows downward).
    const auto arc = all_of<kicad::Graphic>(parsed->items).at(0);
    REQUIRE(arc.shape == kicad::GraphicShape::Arc);
    CHECK((*arc.start == kicad::Point{1, 0}));
    CHECK((*arc.mid == kicad::Point{0.707107, 0.707107}));
    CHECK((*arc.end == kicad::Point{0, 1}));
    const auto fp_arc = all_of<kicad::Graphic>(fp.items).at(0);
    CHECK((*fp_arc.start == kicad::Point{2, 0}));
    CHECK((*fp_arc.mid == kicad::Point{1.414214, -1.414214})); // negative sweep kept signed
    CHECK((*fp_arc.end == kicad::Point{0, -2}));
    // Legacy (width W) becomes a solid stroke of that width.
    REQUIRE(arc.stroke.has_value());
    CHECK_EQ(*arc.stroke->width, 0.1);
    CHECK(arc.stroke->type == kicad::StrokeType::Solid);
    CHECK(arc.extra.empty());
    CHECK_EQ(*fp_arc.stroke->width, 0.12);
    CHECK(fp_arc.stroke->type == kicad::StrokeType::Solid);
    // Tracks keep their own width member.
    CHECK_EQ(*all_of<kicad::Segment>(parsed->items).at(0).width, 0.25);
    const auto out = kicad::serialize_board(*parsed);
    REQUIRE_OK(out);
    CHECK(out->find("(paper \"A4\")") != std::string::npos);
    CHECK(out->find("(angle") == std::string::npos);
    CHECK(out->find("(mid 0.707107 0.707107)") != std::string::npos);
    CHECK(out->find("(stroke (width 0.1) (type solid))") != std::string::npos);
    // The width rule ends before 20211229, and a legacy graphic cannot have both.
    const auto before = kicad::parse_board(board("(gr_line (start 0 0) (end 1 0) (width 0.2))", "20211228"));
    REQUIRE_OK(before);
    CHECK(all_of<kicad::Graphic>(before->items).at(0).stroke->type == kicad::StrokeType::Solid);
    const auto after = kicad::parse_board(board("(gr_line (start 0 0) (end 1 0) (width 0.2))", "20211229"));
    REQUIRE_OK(after);
    CHECK(!all_of<kicad::Graphic>(after->items).at(0).stroke.has_value());
    expect_error(board("(gr_line (start 0 0) (end 1 0) (width 0.2) (stroke (width 0.2)))", "20211228"),
                 kicad::ErrorCode::DuplicateEntry, "cannot also have (stroke");
    // The arc boundary is inclusive: 20210925 is still legacy, 20210926 is not.
    CHECK(kicad::parse_board(board("(gr_arc (start 0 0) (end 1 0) (angle 90))", "20210925")).has_value());
    expect_error(board("(gr_arc (start 0 0) (end 1 0) (angle 90))", "20210926"),
                 kicad::ErrorCode::MissingRequiredField, "(mid ...)");
    expect_error(board("(gr_arc (start 0 0) (mid 1 1) (end 1 0))", "20210925"), kicad::ErrorCode::InvalidValue,
                 "legacy centre/start/angle");
}

TEST_CASE("board: legacy forms are selected by the declared version") {
    using kicad::ErrorCode;
    expect_error(board("(page A4)"), ErrorCode::InvalidValue, "spelling before format 20200512");
    expect_error(board("(paper \"A4\")", "20200101"), ErrorCode::InvalidValue, "begins at format 20200512");
    expect_error(board("(module \"L:F\")"), ErrorCode::InvalidValue, "spelling before format 20201115");
    expect_error(board("(footprint \"L:F\")", "20201101"), ErrorCode::InvalidValue, "begins at format 20201115");
    // Net references.
    expect_error(board("(segment (start 0 0) (end 1 1) (net 1 \"GND\"))"), ErrorCode::InvalidDimensions,
                 "segment[0]/net");
    expect_error(board("(segment (start 0 0) (end 1 1) (net \"GND\"))", "20250101"), ErrorCode::TypeMismatch,
                 "expected an integer");
    expect_error(board("(segment (start 0 0) (end 1 1) (net 7))", "20250101"), ErrorCode::InvalidValue,
                 "net code 7 is not defined");
    expect_error(board("(footprint \"L:F\" (pad \"1\" smd rect (net 1)))", "20250101"), ErrorCode::InvalidDimensions,
                 "(net CODE NAME)");
    expect_error(board("(footprint \"L:F\" (pad \"1\" smd rect (net 1 \"VCC\")))", "20250101"),
                 ErrorCode::InvalidValue, "is \"GND\" on the board");
    // A current board names nets; digits are a name, not a code.
    const auto named = kicad::parse_board(board("(segment (start 0 0) (end 1 1) (net 1))"));
    REQUIRE_OK(named);
    CHECK_EQ(all_of<kicad::Segment>(named->items).at(0).net->name, std::string("1"));
    // Footprint placement.
    expect_error(board("(footprint \"L:F\" (at 1 2))"), ErrorCode::InvalidValue, "current boards use (transform");
    expect_error(board("(footprint \"L:F\" (transform (translate 0 0) (rotate 0) (scale 1 1)))", "20250101"),
                 ErrorCode::InvalidValue, "requires format version 20260616");
}

TEST_CASE("board: a legacy footprint that cannot be converted is kept and blocks writing") {
    const std::string text =
        board("(footprint \"L:F\" (at 5 5 90) (fp_text_box \"x\" (start 0 0) (end 1 1)))", "20250101");
    const auto strict = kicad::parse_board(text);
    REQUIRE_OK(strict); // reading is fine
    REQUIRE(raw_lists(strict->items, "footprint").size() == 1U);
    CHECK(all_of<kicad::Footprint>(strict->items).empty());
    const auto out = kicad::serialize_board(*strict, kicad::WriteOptions{.validation = kicad::Validation::Lenient});
    REQUIRE(!out);
    CHECK(out.error().code == kicad::ErrorCode::ConversionRefused);
    CHECK_EQ(kicad::validate_board(*strict).size(), 1U);

    const auto lenient = kicad::parse_board(text, kicad::ReadOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(lenient);
    REQUIRE(lenient->diagnostics.size() == 1U);
    CHECK(lenient->diagnostics[0].code == kicad::ErrorCode::ConversionRefused);
    CHECK(lenient->diagnostics[0].message.find("fp_text_box") != std::string::npos);
}

TEST_CASE("board: uuid and tstamp - the last one wins") {
    const auto b = kicad::parse_board(board("(segment (start 0 0) (end 1 1) (uuid \"first\") (tstamp \"second\"))"));
    REQUIRE_OK(b);
    CHECK_EQ(*all_of<kicad::Segment>(b->items).at(0).uuid, std::string("second"));
    const auto text = kicad::serialize_board(*b);
    REQUIRE_OK(text);
    CHECK(text->find("(uuid \"second\")") != std::string::npos);
    CHECK(text->find("first") == std::string::npos);
}

TEST_CASE("board: format versions") {
    expect_error("(kicad_pcb (version 20261019))", kicad::ErrorCode::UnsupportedVersion, "newer");
    expect_error("(kicad_pcb (generator \"x\"))", kicad::ErrorCode::MissingRequiredField, "(version ...)");
    expect_error("(kicad_pcb (version 2026.1))", kicad::ErrorCode::TypeMismatch, "integer");
    expect_error("(not_a_board (version 1))", kicad::ErrorCode::InvalidValue, "kicad_pcb");

    // Lenient mode preserves a newer board with a warning, but it is not
    // written back unless the downgrade is explicit.
    const auto lenient = kicad::parse_board("(kicad_pcb (version 20300101) (future (x 1)))",
                                            kicad::ReadOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(lenient);
    CHECK_EQ(lenient->diagnostics.size(), 1U);
    CHECK(lenient->diagnostics[0].code == kicad::ErrorCode::UnsupportedVersion);
    const auto refused = kicad::serialize_board(lenient->value);
    REQUIRE(!refused);
    CHECK(refused.error().code == kicad::ErrorCode::UnsupportedVersion);
    const auto downgraded =
        kicad::serialize_board(lenient->value, kicad::WriteOptions{.allow_version_downgrade = true});
    REQUIRE_OK(downgraded);
    CHECK(downgraded->find("(version 20261018)") != std::string::npos);
    CHECK(downgraded->find("(future (x 1))") != std::string::npos);
}

TEST_CASE("board: vertical bar rule from 20240706") {
    expect_error(board("(property \"k\" a|b)"), kicad::ErrorCode::InvalidSyntax, "'|'");
    CHECK(kicad::parse_board(board("(property \"k\" \"a|b\")")).has_value());
    CHECK(kicad::parse_board(board("(property \"k\" a|b)", "20240705")).has_value());
}

TEST_CASE("board: field validation") {
    using kicad::ErrorCode;
    const std::string fp = "(footprint \"L:F\" (layer \"F.Cu\") ";
    expect_error(board(fp + "(pad \"1\" surface rect (at 0 0)))"), ErrorCode::InvalidValue, "not one of");
    expect_error(board(fp + "(pad \"1\" smd round-rect (at 0 0)))"), ErrorCode::InvalidValue, "round-rect");
    expect_error(board(fp + "(pad \"1\" smd rect (size 1)))"), ErrorCode::InvalidDimensions, "pad[0]/size");
    expect_error(board(fp + "(pad \"1\" smd rect (drill oval 1)))"), ErrorCode::InvalidDimensions, "drill oval");
    expect_error(board(fp + "(pad \"1\" smd rect (chamfer top)))"), ErrorCode::InvalidValue, "chamfer corner");
    expect_error(board(fp + "(fp_line (start 0 0) (end 1 1) (stroke (width 0.1) (type dash-dot))))"),
                 ErrorCode::InvalidValue, "dash-dot");
    expect_error(board(fp + "(property \"Reference\" \"R1\" (effects (font (size 1 1)) (justify left right))))"),
                 ErrorCode::InvalidValue, "more than one horizontal");
    expect_error(board(fp + "(property \"Reference\" \"R1\" (effects (justify left))))"),
                 ErrorCode::MissingRequiredField, "(font ...)");
    expect_error(board(fp + "(transform (translate 0 0) (rotate 0)))"), ErrorCode::MissingRequiredField,
                 "(scale ...)");
    expect_error(board("(segment (start 0 0) (end 1 1) (width 0.1) (width 0.2))"), ErrorCode::DuplicateEntry,
                 "segment[0]/width");
    expect_error(board("(segment (start 0 0) (end 1 x))"), ErrorCode::TypeMismatch, "expected a number");
    expect_error(board("(segment (start 0 0) (end 1 1e999))"), ErrorCode::OutOfRange, "finite");
    expect_error(board("(segment (start 0 0))"), ErrorCode::MissingRequiredField, "(end ...)");
    expect_error(board("(via (at 0 0) (size 1) (layers \"F.Cu\" \"B.Cu\"))"), ErrorCode::MissingRequiredField,
                 "(drill ...)");
    expect_error(board("(via (at 0 0) (size 1) (drill 0.5) (layers \"F.Cu\"))"), ErrorCode::InvalidDimensions,
                 "via[0]/layers");
    expect_error(board("(via blind micro (at 0 0) (size 1) (drill 0.5) (layers \"F.Cu\" \"B.Cu\"))"),
                 ErrorCode::InvalidValue, "at most one type");
    expect_error(board("(via (at 0 0) (size 1) (drill 0.5) (layers \"F.Cu\" \"B.Cu\") (locked maybe))"),
                 ErrorCode::InvalidValue, "not a boolean");
    // `true` is legacy tolerance only for the listed compatibility fields.
    expect_error(board("(zone (layer \"F.Cu\") (filled_polygon (island true) (pts (xy 0 0))))"),
                 ErrorCode::InvalidValue, "not a boolean");
    expect_error(board("(gr_curve (pts (xy 0 0) (xy 1 1) (xy 2 2)) (layer \"F.SilkS\"))"),
                 ErrorCode::InvalidDimensions, "exactly four");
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
        "(zone (layer \"F.Cu\") (fill_segments (layer \"F.Cu\") (pts (xy 0 0))) (polygon (pts (xy 0 0) (arc (start 0 0) (mid 1 1) (end 2 0)))))\n"
        "(dimension (type aligned) (layer \"F.Fab\") (uuid \"d\"))\n"
        "(future_top_level (anything \"here\"))");
    const auto b = kicad::parse_board(text);
    REQUIRE_OK(b);
    const auto line = all_of<kicad::Graphic>(b->items).at(0);
    REQUIRE(line.extra.size() == 1U);
    CHECK_EQ(line.extra[0].list().head, std::string("future_member"));
    const auto zone = all_of<kicad::Zone>(b->items).at(0);
    CHECK_EQ(zone.extra.size(), 1U); // fill_segments
    // A non-xy outline record stays in place inside pts.
    REQUIRE(zone.polygons.at(0).pts.size() == 2U);
    CHECK(std::holds_alternative<kicad::sexpr::Node>(zone.polygons[0].pts[1]));
    CHECK_EQ(raw_lists(b->items, "dimension").size(), 1U);

    const auto out = kicad::serialize_board(*b);
    REQUIRE_OK(out);
    for (const std::string_view kept : std::initializer_list<std::string_view>{"(future_member 1 2)", "(shiny yes)", "(fill_segments", "(arc (start 0 0) (mid 1 1)",
                             "(dimension (type aligned)", "(future_top_level (anything \"here\"))"}) {
        CHECK(out->find(kept) != std::string::npos);
    }
}

TEST_CASE("board: lenient mode keeps invalid data verbatim") {
    const std::string text = board("(segment (start 0 0) (end 1 1) (width wide) (layer \"F.Cu\"))\n"
                                   "(via (at 0 0))\n"
                                   "(gr_line (start 0 0) (end 1 1) (stroke (width 0.1) (type wavy)))");
    CHECK(!kicad::parse_board(text).has_value());
    const auto result = kicad::parse_board(text, kicad::ReadOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(result);
    CHECK_EQ(result->diagnostics.size(), 5U); // width, 3 missing via members, stroke type
    const auto seg = all_of<kicad::Segment>(result->value.items).at(0);
    CHECK(!seg.width.has_value());
    CHECK_EQ(seg.extra.at(0).list().head, std::string("width")); // invalid member kept
    CHECK_EQ(raw_lists(result->value.items, "via").size(), 1U);  // invalid object kept
    // An invalid member of a nested form is kept inside that form.
    const auto line = all_of<kicad::Graphic>(result->value.items).at(0);
    REQUIRE(line.stroke.has_value());
    CHECK(!line.stroke->type.has_value());
    CHECK_EQ(line.stroke->extra.at(0).list().head, std::string("type"));

    // Strict writing refuses the preserved invalid data; lenient writing keeps it.
    CHECK(!kicad::serialize_board(result->value).has_value());
    const auto out =
        kicad::serialize_board(result->value, kicad::WriteOptions{.validation = kicad::Validation::Lenient});
    REQUIRE_OK(out);
    CHECK(out->find("(width wide)") != std::string::npos);
    CHECK(out->find("(type wavy)") != std::string::npos);
    CHECK(!kicad::validate_board(result->value).empty());
}

TEST_CASE("board: building a board from code") {
    kicad::Board b = kicad::Board::make_new();
    b.layers = std::vector<kicad::LayerDefinition>{{0, "F.Cu", kicad::LayerType::Signal, false, std::nullopt},
                                                   {2, "B.Cu", kicad::LayerType::Signal, false, std::nullopt}};
    b.nets = {{0, ""}, {1, "GND"}};
    kicad::Segment s;
    s.start = {0, 0};
    s.end = {10, 0};
    s.width = 0.25;
    s.layer = "F.Cu";
    s.net = kicad::NetRef{"GND"};
    s.uuid = "seg";
    b.items.emplace_back(s);
    kicad::Via v;
    v.type = kicad::ViaType::Micro;
    v.at = {10, 0};
    v.size = 0.3;
    v.drill = 0.1;
    v.layers = kicad::ViaLayers{"F.Cu", "In1.Cu"};
    b.items.emplace_back(v);

    const auto text = kicad::serialize_board(b);
    REQUIRE_OK(text);
    CHECK(text->find("(generator \"kicad_rw\")") != std::string::npos);
    CHECK(text->find("(0 \"F.Cu\" signal)") != std::string::npos);
    CHECK(text->find("(via micro (at 10 0)") != std::string::npos);
    const auto reread = kicad::parse_board(*text);
    REQUIRE_OK(reread);
    CHECK(*reread == b);
}

TEST_CASE("board: writer rejects invalid models") {
    {
        kicad::Board b = kicad::Board::make_new();
        kicad::Segment s;
        s.end = {std::numeric_limits<double>::infinity(), 0};
        b.items.emplace_back(s);
        // Not writable even leniently.
        const auto r = kicad::serialize_board(b, kicad::WriteOptions{.validation = kicad::Validation::Lenient});
        REQUIRE(!r);
        CHECK(r.error().code == kicad::ErrorCode::OutOfRange);
    }
    {
        kicad::Board b = kicad::Board::make_new();
        kicad::Graphic g;
        g.shape = kicad::GraphicShape::Circle; // missing center and end
        g.layer = "F.SilkS";
        b.items.emplace_back(g);
        const auto r = kicad::serialize_board(b);
        REQUIRE(!r);
        CHECK(r.error().code == kicad::ErrorCode::MissingRequiredField);
        CHECK_EQ(kicad::validate_board(b).size(), 2U);
    }
    {
        kicad::Board b = kicad::Board::make_new();
        kicad::Via v;
        v.type = static_cast<kicad::ViaType>(42);
        b.items.emplace_back(v);
        const auto r = kicad::serialize_board(b, kicad::WriteOptions{.validation = kicad::Validation::Lenient});
        REQUIRE(!r);
        CHECK(r.error().code == kicad::ErrorCode::InvalidValue);
    }
    {
        kicad::Board b = kicad::Board::make_new();
        kicad::sexpr::List raw("thing");
        raw.symbol("not an atom");
        b.items.emplace_back(kicad::sexpr::Node(raw));
        const auto r = kicad::serialize_board(b, kicad::WriteOptions{.validation = kicad::Validation::Lenient});
        REQUIRE(!r);
        CHECK(r.error().code == kicad::ErrorCode::InvalidValue);
    }
    {
        // Whatever version a board was read from, it is written as current.
        kicad::Board b = kicad::Board::make_new();
        b.version = 20250101;
        kicad::Footprint f;
        f.lib_id = "L:F";
        f.transform = kicad::FootprintTransform{};
        b.items.emplace_back(f);
        const auto r = kicad::serialize_board(b);
        REQUIRE_OK(r);
        CHECK(r->find("(version 20261018)") != std::string::npos);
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

    std::ofstream(dir / "broken.kicad_pcb") << "(kicad_pcb (version 20261018)\n  (net 1 \"unterminated)\n)";
    const auto broken = kicad::read_board(dir / "broken.kicad_pcb");
    REQUIRE(!broken);
    CHECK(broken.error().code == kicad::ErrorCode::InvalidSyntax);
    CHECK(broken.error().message.find("broken.kicad_pcb") != std::string::npos);
    CHECK(broken.error().message.find("line 2") != std::string::npos);
    fs::remove_all(dir);
}
