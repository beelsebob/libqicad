#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "KiCad/Board.hpp"
#include "KiCad/Board/FootprintInstanceItem.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Project.hpp"
#include "KiCad/Stylesheet.hpp"
#include "TestFramework.hpp"

namespace {

    kicad::Board fullBoard() {
        auto board = kicad::Board::read(std::filesystem::path(KICAD_RW_TEST_DATA_DIR) / "full.kicad_pcb");
        REQUIRE(board.has_value());
        return std::move(*board);
    }

    std::string text(const std::vector<std::uint8_t>& data) {
        return {data.begin(), data.end()};
    }

    /// An environment drawing in `stylesheet`.
    kicad::Environment drawingIn(const kicad::Stylesheet& stylesheet) {
        kicad::Environment environment;
        environment.stylesheet = stylesheet;
        return environment;
    }

    std::size_t count(const std::string& haystack, const std::string& needle) {
        std::size_t n = 0;
        for (std::size_t at = haystack.find(needle); at != std::string::npos; at = haystack.find(needle, at + needle.size())) {
            ++n;
        }
        return n;
    }

}  // namespace

TEST_CASE("board pdf: a page for each copper layer by default") {
    const kicad::Board board = fullBoard();
    const auto data = board.pdfData({});
    REQUIRE(data.has_value());
    const std::string pdf = text(*data);
    CHECK(pdf.starts_with("%PDF-1.4\n"));
    CHECK(pdf.ends_with("%%EOF\n"));
    CHECK(count(pdf, "/Type /Page ") == board.copperLayerCount());
    CHECK(pdf.find("(F.Cu) Tj") != std::string::npos);
    CHECK(pdf.find("/Annot") == std::string::npos);
}

TEST_CASE("board pdf: layer groups make the pages, titled by their primary layer") {
    const kicad::Board board = fullBoard();
    kicad::Stylesheet sheet;
    sheet.pcb.drawing.layers.push_back({{std::string("F.Cu"), std::string("B.Cu")}, 1});
    const auto data = board.pdfData(drawingIn(sheet));
    REQUIRE(data.has_value());
    const std::string pdf = text(*data);
    CHECK(count(pdf, "/Type /Page ") == 1);
    CHECK(pdf.find("(B.Cu) Tj") != std::string::npos);
}

TEST_CASE("board pdf: layers the board lacks are left out") {
    const kicad::Board board = fullBoard();
    kicad::Stylesheet unknown;
    unknown.pcb.drawing.layers.push_back({{std::string("No.Such"), std::string("F.Cu")}, 0});
    const auto data = board.pdfData(drawingIn(unknown));
    REQUIRE(data.has_value());
    const std::string pdf = text(*data);
    CHECK(count(pdf, "/Type /Page ") == 1);
    CHECK(pdf.find("(No.Such) Tj") != std::string::npos);

    kicad::Stylesheet primary;
    primary.pcb.drawing.layers.push_back({{std::string("F.Cu")}, 1});
    const auto refused = board.pdfData(drawingIn(primary));
    REQUIRE(!refused.has_value());
    CHECK(refused.error().code == kicad::ErrorCode::InvalidArgument);
}

TEST_CASE("board pdf: a group's layers are drawn last first, whichever is primary") {
    const kicad::Board board = fullBoard();
    kicad::Stylesheet sheet;
    sheet.pcb.layers["F.Cu"].color = kicad::Color4f(255, 0, 0, 1.0f);
    sheet.pcb.layers["B.Cu"].color = kicad::Color4f(0, 0, 255, 1.0f);
    const std::string red = "1.0000 0.0000 0.0000 rg";
    const std::string blue = "0.0000 0.0000 1.0000 rg";
    for (const std::size_t primary : {std::size_t{0}, std::size_t{1}}) {
        sheet.pcb.drawing.layers = {{{std::string("F.Cu"), std::string("B.Cu")}, primary}};
        const auto data = board.pdfData(drawingIn(sheet));
        REQUIRE(data.has_value());
        const std::string pdf = text(*data);
        REQUIRE(pdf.find(red) != std::string::npos);
        REQUIRE(pdf.find(blue) != std::string::npos);
        CHECK(pdf.find(blue) < pdf.find(red));
        CHECK(pdf.find(primary == 0 ? "(F.Cu) Tj" : "(B.Cu) Tj") != std::string::npos);
    }
}

TEST_CASE("board pdf: footprint popups by side") {
    const kicad::Board board = fullBoard();
    std::size_t front = 0;
    std::size_t back = 0;
    for (const auto& footprint : board.items<kicad::board::ItemType::FootprintInstance>()) {
        ++(footprint.layer() == "B.Cu" ? back : front);
    }
    const kicad::Stylesheet sheet;
    const auto pages = board.copperLayerCount();
    const auto annotations = [&](kicad::FootprintPopupStyle style) {
        const auto data = board.pdfData(drawingIn(sheet), style);
        REQUIRE(data.has_value());
        return count(text(*data), "/Subtype /Square");
    };
    CHECK(annotations(kicad::FootprintPopupStyleFront) == front * pages);
    CHECK(annotations(kicad::FootprintPopupStyleBack) == back * pages);
    CHECK(annotations(kicad::FootprintPopupStyleFrontAndBack) == (front + back) * pages);
    CHECK(front + back > 0);
}

TEST_CASE("board pdf: popup bits") {
    CHECK(kicad::FootprintPopupStyleNone.none());
    CHECK(kicad::FootprintPopupStyleFront.test(static_cast<std::size_t>(kicad::BoardSide::Front)));
    CHECK(!kicad::FootprintPopupStyleFront.test(static_cast<std::size_t>(kicad::BoardSide::Back)));
    CHECK(kicad::FootprintPopupStyleBack.test(static_cast<std::size_t>(kicad::BoardSide::Back)));
    CHECK(kicad::FootprintPopupStyleFrontAndBack.all());
}

TEST_CASE("board pdf: refilling leaves the board alone, and exportPdf writes pdfData") {
    const kicad::Board board = fullBoard();
    const kicad::Board before{board};
    kicad::Stylesheet sheet;
    sheet.pcb.drawing.refillZones = true;
    const auto data = board.pdfData(drawingIn(sheet));
    REQUIRE(data.has_value());
    CHECK((board == before));

    const auto path = std::filesystem::temp_directory_path() / "kicad_rw_board_pdf_test.pdf";
    REQUIRE(board.exportPdf(path, drawingIn(sheet)).has_value());
    std::ifstream in(path, std::ios::binary);
    const std::vector<std::uint8_t> written{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    CHECK((written == *data));
    std::filesystem::remove(path);
}

TEST_CASE("board pdf: net colours come from the environment's project") {
    const kicad::Board board = fullBoard();
    kicad::project::Content content;
    content.netSettings.emplace();
    content.netSettings->netColors["GND"] = kicad::Color4f(0, 255, 0, 1.0f);
    const kicad::Project project{std::move(content)};
    kicad::Environment environment;
    environment.project = &project;
    environment.stylesheet.pcb.drawing.layers.push_back({{std::string("F.Cu")}, 0});
    const auto plain = board.pdfData(environment);
    environment.stylesheet.pcb.drawing.netColours = true;
    const auto coloured = board.pdfData(environment);
    environment.project = nullptr;
    const auto noProject = board.pdfData(environment);
    REQUIRE(plain.has_value());
    REQUIRE(coloured.has_value());
    REQUIRE(noProject.has_value());
    CHECK(text(*plain).find("0.0000 1.0000 0.0000 rg") == std::string::npos);
    CHECK(text(*coloured).find("0.0000 1.0000 0.0000 rg") != std::string::npos);
    CHECK((*noProject == *plain));
}

namespace {

    /// A board with a closed outline and a footprint whose pad opens the
    /// mask under its reference.
    kicad::Board layeredBoard() {
        auto board = kicad::Board::parse(R"((kicad_pcb (version 20260206)
            (layers (0 "F.Cu" signal) (2 "B.Cu" signal) (1 "F.Mask" user) (25 "Edge.Cuts" user) (5 "F.SilkS" user "F.Silkscreen"))
            (footprint "R" (layer "F.Cu") (at 10 10)
                (property "Reference" "R1" (at 0 0) (layer "F.SilkS") (effects (font (size 1 1) (thickness 0.15))))
                (pad "1" smd rect (at 0 0) (size 2 2) (layers "F.Cu" "*.Mask")))
            (gr_rect (start 0 0) (end 20 20) (stroke (width 0.1) (type solid)) (fill no) (layer "Edge.Cuts"))
            (gr_line (start 2 18) (end 18 18) (stroke (width 0.2) (type solid)) (layer "F.SilkS"))))");
        REQUIRE(board.has_value());
        return std::move(*board);
    }

}  // namespace

TEST_CASE("board pdf: non-copper layers and the board area are drawn") {
    const kicad::Board board = layeredBoard();
    kicad::Stylesheet sheet;
    sheet.pcb.layers["F.SilkS"].color = kicad::Color4f(255, 0, 255, 1.0f);
    sheet.pcb.layers["Edge.Cuts"].color = kicad::Color4f(0, 255, 255, 1.0f);
    sheet.pcb.boardArea.color = kicad::Color4f(255, 255, 0, 1.0f);
    sheet.pcb.drawing.layers.push_back({{std::string("Edge.Cuts"), std::string("F.SilkS")}, 0});
    const auto data = board.pdfData(drawingIn(sheet));
    REQUIRE(data.has_value());
    const std::string pdf = text(*data);
    const std::string magenta = "1.0000 0.0000 1.0000 rg";
    const std::string cyan = "0.0000 1.0000 1.0000 rg";
    const std::string yellow = "1.0000 1.0000 0.0000 rg";
    REQUIRE(pdf.find(magenta) != std::string::npos);
    REQUIRE(pdf.find(cyan) != std::string::npos);
    REQUIRE(pdf.find(yellow) != std::string::npos);
    CHECK(pdf.find(yellow) < pdf.find(magenta));
    CHECK(pdf.find(magenta) < pdf.find(cyan));
}

TEST_CASE("board pdf: silkscreen overrides and trimming") {
    const kicad::Board board = layeredBoard();
    kicad::Stylesheet sheet;
    sheet.pcb.drawing.layers.push_back({{std::string("F.SilkS")}, 0});
    sheet.pcb.frontSilkscreenReference = kicad::ItemStyle{kicad::Color4f(0, 128, 0, 1.0f)};
    const std::string green = "0.0000 0.5020 0.0000 rg";
    const auto data = board.pdfData(drawingIn(sheet));
    REQUIRE(data.has_value());
    CHECK(text(*data).find(green) != std::string::npos);

    // The reference lies wholly inside the pad's mask opening.
    sheet.pcb.drawing.trimSilkscreenToSolderMask = true;
    const auto trimmed = board.pdfData(drawingIn(sheet));
    REQUIRE(trimmed.has_value());
    CHECK(text(*trimmed).find(green) == std::string::npos);
}

TEST_CASE("board shapes: any layer of the board, pads on masks by wildcard") {
    const kicad::Board board = layeredBoard();
    std::size_t silk = 0;
    std::size_t mask = 0;
    for (const auto& item : board.items()) {
        const auto parts = board.layerShapes(item, "F.SilkS", {});
        REQUIRE(parts.has_value());
        silk += parts->size();
        const auto openings = board.layerShapes(item, "F.Mask", {});
        REQUIRE(openings.has_value());
        mask += openings->size();
    }
    CHECK(silk == 2);
    CHECK(mask == 1);
    const auto refused = board.layerShapes(*board.items().begin(), "No.Such", {});
    REQUIRE(!refused.has_value());
    CHECK(refused.error().code == kicad::ErrorCode::InvalidArgument);
}

TEST_CASE("board pdf: layers by display name, in groups and styles") {
    const kicad::Board board = layeredBoard();
    kicad::Stylesheet sheet;
    sheet.pcb.layers["F.Silkscreen"].color = kicad::Color4f(255, 0, 255, 1.0f);
    sheet.pcb.drawing.layers.push_back({{std::string("F.Silkscreen")}, 0});
    const auto data = board.pdfData(drawingIn(sheet));
    REQUIRE(data.has_value());
    const std::string pdf = text(*data);
    CHECK(pdf.find("(F.SilkS) Tj") != std::string::npos);
    CHECK(pdf.find("1.0000 0.0000 1.0000 rg") != std::string::npos);
}

TEST_CASE("board pdf: pads labelled with their numbers and nets in their styles") {
    const kicad::Board board = fullBoard();
    kicad::Stylesheet sheet;
    sheet.pcb.padName.color = {12.0f, 34.0f, 56.0f, 1.0f};
    sheet.pcb.trackNetName.color = {78.0f, 90.0f, 12.0f, 1.0f};
    const auto data = board.pdfData(drawingIn(sheet));
    REQUIRE(data.has_value());
    const std::string pdf = text(*data);
    const std::string selected = "0.0471 0.1333 0.2196 rg";
    CHECK(count(pdf, selected) == board.copperLayerCount());
    CHECK(count(pdf, "0.3059 0.3529 0.0471 rg") == board.copperLayerCount());
    // The labels are glyphs, each placed between the colour's selection and
    // the title's as a form drawn once for the file.
    const std::size_t at = pdf.find(selected);
    REQUIRE(at != std::string::npos);
    const std::size_t end = pdf.find("/GS", at + selected.size());
    REQUIRE(end != std::string::npos);
    const std::string labels = pdf.substr(at, end - at);
    CHECK(count(labels, " cm /G") > 0);
    CHECK(count(labels, "f\n") == 0);
    CHECK(count(pdf, "/Subtype /Form") > 0);
    CHECK(count(pdf, "/Subtype /Form") < count(pdf, " cm /G"));
}

TEST_CASE("board pdf: vias labelled with their nets in black by default") {
    const kicad::Board board = fullBoard();
    CHECK(kicad::Stylesheet{}.pcb.viaNetName.color == kicad::Color4f(0, 0, 0, 1.0f));
    kicad::Stylesheet sheet;
    sheet.pcb.viaNetName.color = {98.0f, 76.0f, 54.0f, 1.0f};
    const auto data = board.pdfData(drawingIn(sheet));
    REQUIRE(data.has_value());
    const std::string pdf = text(*data);
    const std::string selected = "0.3843 0.2980 0.2118 rg";
    CHECK(count(pdf, selected) > 0);
    const std::size_t at = pdf.find(selected);
    REQUIRE(at != std::string::npos);
    CHECK(pdf.find(" cm /G", at) < pdf.find("/GS", at));
}

TEST_CASE("board pdf: net names pretty printed on pad labels") {
    std::ifstream in(std::filesystem::path(KICAD_RW_TEST_DATA_DIR) / "full.kicad_pcb");
    const std::string source{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    // The pdf with the board's /VCC net renamed `name`.
    const auto pdfNamed = [&](const std::string& name) {
        std::string renamed = source;
        for (std::size_t at = renamed.find("\"/VCC\""); at != std::string::npos; at = renamed.find("\"/VCC\"", at + name.size() + 2)) {
            renamed.replace(at, 6, '"' + name + '"');
        }
        auto board = kicad::Board::parse(renamed);
        REQUIRE(board.has_value());
        const auto data = board->pdfData(drawingIn(kicad::Stylesheet{}));
        REQUIRE(data.has_value());
        return text(*data);
    };
    const std::string plain = pdfNamed("VCC");
    // Unconnected nets are shown as `x`.
    CHECK(pdfNamed("unconnected-(U1-Pad3)") == pdfNamed("x"));
    // Markers are not drawn: raised and lowered text has the plain text's glyphs, placed differently.
    const std::string raised = pdfNamed("V^{CC}");
    const std::string lowered = pdfNamed("V_{CC}");
    CHECK(count(raised, " cm /G") == count(plain, " cm /G"));
    CHECK(count(lowered, " cm /G") == count(plain, " cm /G"));
    CHECK(raised != plain);
    CHECK(lowered != raised);
    // A barred name adds one bar to each label, drawn from one more shape.
    const std::string barred = pdfNamed("~{VCC}");
    CHECK(count(barred, " cm /G") > count(plain, " cm /G"));
    CHECK(count(barred, "/Subtype /Form") == count(plain, "/Subtype /Form") + 1);
    // A bar runs unbroken over raised and lowered text in its group.
    CHECK(count(pdfNamed("~{V_{CC}}"), " cm /G") == count(barred, " cm /G"));
    // Net names are shown without their sheet path, except within braces.
    CHECK(pdfNamed("/sheet/VCC") == plain);
    CHECK(count(pdfNamed("~{A/B}"), " cm /G") > count(pdfNamed("~{B}"), " cm /G"));
    // Unclosed or unmarked braces are text.
    CHECK(count(pdfNamed("V{CC}"), " cm /G") > count(plain, " cm /G"));
}

TEST_CASE("board pdf: straight tracks labelled with their nets along them") {
    // A board of one track on `net`, `length` long and 0.5 wide.
    const auto glyphsPlaced = [](const std::string& net, double length) {
        auto board = kicad::Board::parse("(kicad_pcb (version 20240108) (generator \"test\")\n"
                                         "  (layers (0 \"F.Cu\" signal) (31 \"B.Cu\" signal))\n"
                                         "  (net 0 \"\") (net 1 \"" + net + "\")\n"
                                         "  (segment (start 0 0) (end " + std::to_string(length) + " 0) (width 0.5) (layer \"F.Cu\") (net 1))\n)\n");
        REQUIRE(board.has_value());
        const auto data = board->pdfData(drawingIn(kicad::Stylesheet{}));
        REQUIRE(data.has_value());
        return count(text(*data), " cm /G");
    };
    CHECK(glyphsPlaced("/sheet/AB", 10.0) == 2);
    CHECK(glyphsPlaced("unconnected-(U1-Pad1)", 10.0) == 0);
    // Its body between the rounded ends no longer than the label's height: unlabelled.
    CHECK(glyphsPlaced("AB", 0.8) == 0);
}

TEST_CASE("board pdf: arc tracks labelled with their nets following them") {
    // A board of one arc track on `net` through `mid`, 0.5 wide.
    const auto glyphsPlaced = [](const std::string& net, const std::string& mid, const std::string& end) {
        auto board = kicad::Board::parse("(kicad_pcb (version 20240108) (generator \"test\")\n"
                                         "  (layers (0 \"F.Cu\" signal) (31 \"B.Cu\" signal))\n"
                                         "  (net 0 \"\") (net 1 \"" + net + "\")\n"
                                         "  (arc (start 0 0) (mid " + mid + ") (end " + end + ") (width 0.5) (layer \"F.Cu\") (net 1))\n)\n");
        REQUIRE(board.has_value());
        const auto data = board->pdfData(drawingIn(kicad::Stylesheet{}));
        REQUIRE(data.has_value());
        return count(text(*data), " cm /G");
    };
    CHECK(glyphsPlaced("/sheet/AB", "5 -5", "10 0") == 2);
    CHECK(glyphsPlaced("unconnected-(U1-Pad1)", "5 -5", "10 0") == 0);
    // Bent tighter than half its width: unlabelled.
    CHECK(glyphsPlaced("AB", "0.1 -0.1", "0.2 0") == 0);
}

#if KICAD_RW_WITH_POPPLER
#include <memory>

#include <poppler-document.h>
#include <poppler-page.h>

TEST_CASE("board pdf: the board's text can be found") {
    kicad::Stylesheet sheet;
    sheet.pcb.drawing.layers.push_back({{std::string("F.SilkS"), std::string("F.Fab")}, 0});
    const auto data = fullBoard().pdfData(drawingIn(sheet));
    REQUIRE(data.has_value());
    const std::unique_ptr<poppler::document> document{
        poppler::document::load_from_raw_data(reinterpret_cast<const char*>(data->data()), static_cast<int>(data->size()))};
    REQUIRE(document != nullptr);
    REQUIRE(document->pages() == 1);
    const std::unique_ptr<poppler::page> page{document->create_page(0)};
    const auto utf8 = page->text().to_utf8();
    const std::string found(utf8.begin(), utf8.end());
    // The board's own text, a footprint's reference, and footprint text with
    // its variable expanded, as drawn.
    CHECK(found.find("Hello") != std::string::npos);
    CHECK(found.find("R1") != std::string::npos);
    CHECK(found.find("${REFERENCE}") == std::string::npos);
}
#endif

#if KICAD_RW_WITH_POPPLER
TEST_CASE("board pdf: text in boxes, tables and dimensions can be found") {
    const std::string effects = "(effects (font (size 1 1)))";
    auto board = kicad::Board::parse(
        "(kicad_pcb (version 20260206)\n"
        "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (5 \"F.SilkS\" user))\n"
        "  (net 0 \"\")\n"
        "  (gr_text_box \"Boxed note\\nsecond line\" (start 0 0) (end 30 8) (layer \"F.SilkS\") (border no) " + effects + ")\n"
        "  (table (column_count 2) (layer \"F.SilkS\") (border (external no) (header no)) (separators (rows no) (cols no))"
        " (column_widths 15 15) (row_heights 5) (cells"
        " (table_cell \"Cell ${ADDR}\" (start 0 20) (end 15 25) (span 1 1) (layer \"F.SilkS\") " + effects + ")"
        " (table_cell \"Other\" (start 15 20) (end 30 25) (span 1 1) (layer \"F.SilkS\") " + effects + ")))\n"
        "  (dimension (type aligned) (layer \"F.SilkS\") (pts (xy 0 40) (xy 10 40)) (height 2)"
        " (format (prefix \"Span \") (units 2) (units_format 0) (precision 2))"
        " (style (thickness 0.1) (arrow_length 1) (text_position_mode 0))"
        " (gr_text \"\" (at 5 42) (layer \"F.SilkS\") " + effects + ")))");
    REQUIRE(board.has_value());
    kicad::Stylesheet sheet;
    sheet.pcb.drawing.layers.push_back({{std::string("F.SilkS")}, 0});
    const auto data = board->pdfData(drawingIn(sheet));
    REQUIRE(data.has_value());
    const std::unique_ptr<poppler::document> document{
        poppler::document::load_from_raw_data(reinterpret_cast<const char*>(data->data()), static_cast<int>(data->size()))};
    REQUIRE(document != nullptr);
    const std::unique_ptr<poppler::page> page{document->create_page(0)};
    const auto utf8 = page->text().to_utf8();
    const std::string found(utf8.begin(), utf8.end());
    CHECK(found.find("Boxed note") != std::string::npos);
    CHECK(found.find("second line") != std::string::npos);
    CHECK(found.find("Cell A1") != std::string::npos);
    CHECK(found.find("Other") != std::string::npos);
    CHECK(found.find("Span 10.00") != std::string::npos);
}
#endif

#if KICAD_RW_WITH_POPPLER
TEST_CASE("board pdf: scripts copy as plain text") {
    auto board = kicad::Board::parse(
        "(kicad_pcb (version 20260206)\n"
        "  (layers (0 \"F.Cu\" signal) (2 \"B.Cu\" signal) (5 \"F.SilkS\" user))\n"
        "  (net 0 \"\")\n"
        "  (gr_text \"V_{CC} I^{2}C H_{2}O ~{RESET} I_{max} 10^{-3}\" (at 20 10) (layer \"F.SilkS\") (effects (font (size 2 2)))))");
    REQUIRE(board.has_value());
    kicad::Stylesheet sheet;
    sheet.pcb.drawing.layers.push_back({{std::string("F.SilkS")}, 0});
    const auto data = board->pdfData(drawingIn(sheet));
    REQUIRE(data.has_value());
    const std::unique_ptr<poppler::document> document{
        poppler::document::load_from_raw_data(reinterpret_cast<const char*>(data->data()), static_cast<int>(data->size()))};
    REQUIRE(document != nullptr);
    const std::unique_ptr<poppler::page> page{document->create_page(0)};
    const auto utf8 = page->text().to_utf8();
    const std::string found(utf8.begin(), utf8.end());
    // Scripts and overbars copy as their plain characters, so that searching
    // for I2C finds I^{2}C.
    CHECK(found.find("VCC I2C H2O RESET Imax 10-3") != std::string::npos);
}
#endif
