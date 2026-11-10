#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <variant>
#include <vector>

#include "Detail/WorksheetDrawing.hpp"
#include "KiCad/Board.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Stylesheet.hpp"
#include "KiCad/Worksheet.hpp"
#include "KiCad/Worksheet/Items.hpp"
#include "TestFramework.hpp"

namespace {

    using kicad::detail::DrawnPage;

    kicad::worksheet::Content fullWorksheet() {
        auto sheet = kicad::Worksheet::read(std::filesystem::path(KICAD_RW_TEST_DATA_DIR) / "full.kicad_wks");
        REQUIRE(sheet.has_value());
        return sheet->content();
    }

    template <class Operation>
    std::size_t countOf(const std::vector<DrawnPage::Operation>& operations) {
        std::size_t n = 0;
        for (const auto& operation : operations) {
            n += std::holds_alternative<Operation>(operation) ? 1 : 0;
        }
        return n;
    }

    /// A worksheet holding only `item`, with the default setup.
    template <class Item>
    kicad::worksheet::Content holding(Item item) {
        kicad::worksheet::Content content;
        content.items.emplace_back(std::move(item));
        return content;
    }

    std::string text(const std::vector<std::uint8_t>& data) {
        return {data.begin(), data.end()};
    }

}  // namespace

TEST_CASE("worksheet drawing: paper sizes") {
    using kicad::PageSetup;
    using kicad::Vector2d;
    CHECK(*kicad::detail::paperSize(std::nullopt) == Vector2d(297.0, 210.0));
    CHECK(*kicad::detail::paperSize(PageSetup{std::string("A3"), true}) == Vector2d(297.0, 420.0));
    const auto letter = kicad::detail::paperSize(PageSetup{std::string("USLetter"), false});
    CHECK(std::abs(letter->x() - 279.4) < 1e-9);
    CHECK(std::abs(letter->y() - 215.9) < 1e-9);
    CHECK(*kicad::detail::paperSize(PageSetup{Vector2d(100.0, 50.0), false}) == Vector2d(100.0, 50.0));
    CHECK(*kicad::detail::paperSize(PageSetup{Vector2d(100.0, 50.0), true}) == Vector2d(50.0, 100.0));
    CHECK(!kicad::detail::paperSize(PageSetup{std::string("Napkin"), false}).has_value());
    CHECK(!kicad::detail::paperSize(PageSetup{Vector2d(0.0, 50.0), false}).has_value());
    CHECK(kicad::detail::paperName(std::nullopt) == "A4");
    CHECK(kicad::detail::paperName(PageSetup{Vector2d(1.0, 1.0), false}) == "User");
}

TEST_CASE("worksheet drawing: incremented labels") {
    using kicad::detail::incrementLabel;
    CHECK(incrementLabel("1", 2) == "3");
    CHECK(incrementLabel("Row9", 1) == "Row10");
    CHECK(incrementLabel("A", 2) == "C");
    CHECK(incrementLabel("b", -1) == "a");
    CHECK(incrementLabel("Z", 1) == "Z");
    CHECK(incrementLabel("${#}", 1) == "${#}");
    CHECK(incrementLabel("", 3).empty());
}

TEST_CASE("worksheet drawing: repeats stop at the usable page") {
    kicad::worksheet::GeometryItem line;
    line.geometry = kicad::Line{kicad::geo::Line2d{kicad::Point2d(0, 0), kicad::Point2d(0, 10)}, std::nullopt};
    line.anchor = line.endAnchor = kicad::worksheet::Anchor::LeftTop;
    line.repeat = 10;
    line.incrementX = 100.0;  // on A4 landscape, copies at 0, 100 and 200 mm fit in 277 mm
    const auto content = holding(kicad::worksheet::GeometryItemPtr(std::move(line)));
    kicad::ItemStyle style{kicad::Color4f(1, 2, 3, 1.0f), 0.25, kicad::board::FillType::None};
    kicad::Environment environment;
    kicad::detail::ImageSet images;
    kicad::detail::WorksheetPainter painter(content, style, environment, images);
    const auto operations = painter.draw({kicad::Vector2d(297.0, 210.0), 1, [](std::string_view t) { return std::string(t); }});
    REQUIRE(operations.has_value());
    CHECK(countOf<DrawnPage::Stroke>(*operations) == 3);
    CHECK(countOf<DrawnPage::SetColour>(*operations) == 1);
    // A width of 0 in the setup leaves the style's.
    CHECK(std::get<DrawnPage::Stroke>(operations->back()).width == 0.25);
}

TEST_CASE("worksheet drawing: page options, labels and variables") {
    kicad::worksheet::TextItem row;
    row.text.text = "A";
    row.anchor = kicad::worksheet::Anchor::LeftTop;
    row.placement = kicad::geo::RigidTransform(kicad::Point2d(1, 5));
    row.repeat = 3;
    row.incrementY = 10.0;
    row.incrementLabel = 2;
    row.pages = kicad::worksheet::Pages::FirstOnly;
    const auto content = holding(kicad::worksheet::TextItemPtr(std::move(row)));
    kicad::Environment environment;
    kicad::detail::ImageSet images;
    kicad::detail::WorksheetPainter painter(content, kicad::ItemStyle{}, environment, images);
    std::vector<std::string> asked;
    const auto expand = [&](std::string_view t) {
        asked.emplace_back(t);
        return std::string(t);
    };
    const auto first = painter.draw({kicad::Vector2d(297.0, 210.0), 1, expand});
    REQUIRE(first.has_value());
    CHECK((asked == std::vector<std::string>{"A", "C", "E"}));
    CHECK(countOf<DrawnPage::Fill>(*first) == 3);
    const auto second = painter.draw({kicad::Vector2d(297.0, 210.0), 2, expand});
    REQUIRE(second.has_value());
    CHECK(second->empty());
}

TEST_CASE("worksheet drawing: every kind of item in a full worksheet") {
    const auto content = fullWorksheet();
    kicad::Environment environment;
    kicad::detail::ImageSet images;
    kicad::detail::WorksheetPainter painter(content, kicad::ItemStyle{}, environment, images);
    const auto operations = painter.draw({kicad::Vector2d(297.0, 210.0), 1, [](std::string_view t) { return std::string(t); }});
    REQUIRE(operations.has_value());
    CHECK(countOf<DrawnPage::Image>(*operations) == 1);
    REQUIRE(images.images().size() == 1);
    CHECK(images.images()[0].pixels.width == 2);
    CHECK(images.images()[0].pixels.rgba.size() == 2 * 2 * 4);
    // The bitmap is 2 pixels at 300 per inch, doubled, centred on its position.
    const auto& image = std::get<DrawnPage::Image>(*std::ranges::find_if(*operations, [](const auto& o) { return std::holds_alternative<DrawnPage::Image>(o); }));
    const double side = 2 * 25.4 / 300.0 * 2.0;
    CHECK(std::abs(image.matrix[0, 0] - side) < 1e-9);
    CHECK(std::abs(image.matrix[2, 0] - (297.0 - 10.0 - 40.0 - side / 2.0)) < 1e-9);
    // Drawn again, the bitmap is not decoded twice.
    REQUIRE(painter.draw({kicad::Vector2d(297.0, 210.0), 2, [](std::string_view t) { return std::string(t); }}).has_value());
    CHECK(images.images().size() == 1);
}

TEST_CASE("board pdf: the worksheet on the board's paper") {
    auto board = kicad::Board::read(std::filesystem::path(KICAD_RW_TEST_DATA_DIR) / "full.kicad_pcb");
    REQUIRE(board.has_value());
    kicad::Environment environment;
    environment.stylesheet.pcb.drawing.worksheet = true;
    environment.stylesheet.worksheet = fullWorksheet();
    const auto data = board->pdfData(environment);
    REQUIRE(data.has_value());
    const std::string pdf = text(*data);
    const auto paper = kicad::detail::paperSize(board->pageSetup());
    REQUIRE(paper.has_value());
    CHECK(pdf.find("/MediaBox [0 0 " + kicad::detail::drawingNumber(paper->x() * 72.0 / 25.4) + ' ' +
                   kicad::detail::drawingNumber(paper->y() * 72.0 / 25.4) + ']') != std::string::npos);
    CHECK(pdf.find("/Subtype /Image") != std::string::npos);
    CHECK(pdf.find(" cm /I0 Do Q") != std::string::npos);

    const auto ps = board->postScriptData(environment);
    REQUIRE(ps.has_value());
    CHECK(text(*ps).find("colorimage") != std::string::npos);
    const auto svg = board->svgData(environment);
    REQUIRE(svg.has_value());
    CHECK(text(*svg).find("<image width=\"1\" height=\"1\"") != std::string::npos);

    // Off, the board is fitted to A4 with no worksheet.
    environment.stylesheet.pcb.drawing.worksheet = false;
    const auto fitted = board->pdfData(environment);
    REQUIRE(fitted.has_value());
    CHECK(text(*fitted).find("/MediaBox [0 0 842.0000 595.0000]") != std::string::npos);
    CHECK(text(*fitted).find("/Subtype /Image") == std::string::npos);
}

TEST_CASE("stylesheet: the worksheet drawing setting") {
    const auto sheet = kicad::Stylesheet::parse(R"json({ "pcb": { "drawing": { "worksheet": true } } })json");
    REQUIRE(sheet.has_value());
    CHECK(sheet->pcb.drawing.worksheet);
    const auto json = sheet->serialize();
    REQUIRE(json.has_value());
    CHECK(json->find("\"worksheet\": true") != std::string::npos);
}
