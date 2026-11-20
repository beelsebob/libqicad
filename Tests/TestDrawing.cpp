#include <cstdint>
#include <string>
#include <vector>

#include "Detail/Drawing.hpp"
#include "KiCad/Geometry/Path.hpp"
#include "TestFramework.hpp"

namespace {

    using kicad::Vector2d;
    using kicad::detail::DrawnPage;
    using kicad::detail::StrokeStyle;
    using kicad::geo::Path2d;

    /// A one-page drawing, 100 points square, mapped one drawing unit to two
    /// points, holding `operations`.
    kicad::detail::Drawing drawingOf(std::vector<DrawnPage::Operation> operations) {
        kicad::detail::Drawing drawing;
        drawing.background = kicad::Color4f(255, 255, 255, 1.0f);
        DrawnPage page;
        page.width = 100.0;
        page.height = 100.0;
        page.mapping = {2.0, Vector2d(0.0), 100.0};
        page.operations = std::move(operations);
        drawing.pages.push_back(std::move(page));
        return drawing;
    }

    std::string text(const std::vector<std::uint8_t>& bytes) {
        return {bytes.begin(), bytes.end()};
    }

    /// The vee from (0, 0) through (10, 10) to (20, 0).
    Path2d vee() {
        return Path2d::polyline({Vector2d(0, 0), Vector2d(10, 10), Vector2d(20, 0)});
    }

    StrokeStyle styled() {
        StrokeStyle style;
        style.cap = StrokeStyle::Cap::round;
        style.join = StrokeStyle::Join::bevel;
        style.mitreLimit = 4.0;
        style.dashes = {3.0, 1.5};
        style.dashOffset = 0.5;
        return style;
    }

}  // namespace

TEST_CASE("geometry: paths") {
    const Path2d path = vee();
    REQUIRE(path.edges.size() == 2);
    CHECK((path.startPoint() == Vector2d(0, 0)));
    CHECK((path.endPoint() == Vector2d(20, 0)));
    CHECK(path.connected());
    CHECK((path.boundingBox().min() == Vector2d(0, 0)));
    CHECK((path.boundingBox().max() == Vector2d(20, 10)));
    const Path2d back = path.reversed();
    CHECK((back.startPoint() == Vector2d(20, 0)));
    CHECK((back.endPoint() == Vector2d(0, 0)));
    CHECK(back.reversed() == path);
    CHECK((path.transformed(kicad::geo::translationMatrix(Vector2d(1, 2))).endPoint() == Vector2d(21, 2)));
    CHECK(Path2d::polyline({Vector2d(1, 1)}).empty());
    Path2d broken = path;
    broken.edges.pop_back();
    broken.edges.emplace_back(kicad::geo::Line<2, double>{Vector2d(11, 10), Vector2d(20, 0)});
    CHECK(!broken.connected());
    CHECK(broken.connected(1.0));
}

TEST_CASE("drawing: a path is stroked open, however it ends") {
    // A path whose ends meet is still not closed.
    Path2d ring = vee();
    ring.edges.emplace_back(kicad::geo::Line<2, double>{Vector2d(20, 0), Vector2d(0, 0)});
    const auto drawing = drawingOf({DrawnPage::Stroke{ring, 1.0}});
    const std::string pdf = text(kicad::detail::drawingPdf(drawing));
    CHECK(pdf.find("0.0000 100.0000 m\n20.0000 80.0000 l\n40.0000 100.0000 l\n0.0000 100.0000 l\n2.0000 w S\n") != std::string::npos);
    CHECK(text(kicad::detail::drawingPostScript(drawing)).find("lineto\n2.0000 setlinewidth stroke\n") != std::string::npos);
    CHECK(text(kicad::detail::drawingSvg(drawing, 0)).find("d=\"M 0.0000 0.0000 L 20.0000 20.0000 L 40.0000 0.0000 L 0.0000 0.0000\"") != std::string::npos);
}

TEST_CASE("drawing: the default stroke style writes nothing") {
    const auto drawing = drawingOf({DrawnPage::Stroke{vee(), 1.0}});
    const std::string pdf = text(kicad::detail::drawingPdf(drawing));
    CHECK(pdf.find(" J\n") == std::string::npos);
    CHECK(pdf.find(" j\n") == std::string::npos);
    CHECK(pdf.find(" M\n") == std::string::npos);
    CHECK(pdf.find(" d\n") == std::string::npos);
    const std::string ps = text(kicad::detail::drawingPostScript(drawing));
    CHECK(ps.find("setlinecap") == std::string::npos);
    CHECK(ps.find("setdash") == std::string::npos);
    const std::string svg = text(kicad::detail::drawingSvg(drawing, 0));
    CHECK(svg.find("stroke-linecap") == std::string::npos);
    CHECK(svg.find("stroke-dasharray") == std::string::npos);
}

TEST_CASE("drawing: stroke styles in each format") {
    // Lengths are in drawing units, written in points (two each).
    const auto drawing = drawingOf({DrawnPage::Stroke{vee(), 1.0, styled()}});
    const std::string pdf = text(kicad::detail::drawingPdf(drawing));
    CHECK(pdf.find("1 J\n2 j\n4.0000 M\n[6.0000 3.0000] 1.0000 d\n0.0000 100.0000 m\n") != std::string::npos);
    const std::string ps = text(kicad::detail::drawingPostScript(drawing));
    CHECK(ps.find("1 setlinecap\n2 setlinejoin\n4.0000 setmiterlimit\n[6.0000 3.0000] 1.0000 setdash\n") != std::string::npos);
    const std::string svg = text(kicad::detail::drawingSvg(drawing, 0));
    CHECK(svg.find(" stroke-linecap=\"round\" stroke-linejoin=\"bevel\" stroke-dasharray=\"6.0000 3.0000\" stroke-dashoffset=\"1.0000\"/>") != std::string::npos);

    StrokeStyle mitred;
    mitred.mitreLimit = 2.0;
    CHECK(text(kicad::detail::drawingSvg(drawingOf({DrawnPage::Stroke{vee(), 1.0, mitred}}), 0)).find(" stroke-miterlimit=\"2.0000\"/>") != std::string::npos);
}

TEST_CASE("drawing: a style is written only where it changes") {
    StrokeStyle round;
    round.cap = StrokeStyle::Cap::round;
    const auto drawing = drawingOf({DrawnPage::Stroke{vee(), 1.0, round}, DrawnPage::Stroke{vee(), 1.0, round}, DrawnPage::Stroke{vee(), 1.0, styled()},
                                    DrawnPage::Stroke{vee(), 1.0}});
    const std::string pdf = text(kicad::detail::drawingPdf(drawing));
    const auto count = [&](const std::string& s, const std::string& what) {
        std::size_t n = 0;
        for (auto at = s.find(what); at != std::string::npos; at = s.find(what, at + 1)) {
            ++n;
        }
        return n;
    };
    // Round, unchanged, then dashed (cap already round), then back to plain.
    CHECK(count(pdf, "1 J\n") == 1);
    CHECK(count(pdf, "0 J\n") == 1);
    CHECK(count(pdf, " d\n") == 2);
    CHECK(pdf.find("[] 0.0000 d\n") != std::string::npos);
    const std::string ps = text(kicad::detail::drawingPostScript(drawing));
    CHECK(count(ps, "setlinecap") == 2);
    CHECK(ps.find("[] 0.0000 setdash\n") != std::string::npos);
}

TEST_CASE("drawing: hatching is plain whatever the stroke before it") {
    DrawnPage::Hatch hatch;
    hatch.region = kicad::geo::BRep2d{{kicad::geo::BRep2d::Loop{Path2d::polyline({Vector2d(0, 0), Vector2d(5, 0), Vector2d(5, 5), Vector2d(0, 0)}).edges}}};
    hatch.lines = {{Vector2d(0, 0), Vector2d(5, 5)}};
    hatch.width = 0.1;
    const auto drawing = drawingOf({DrawnPage::Stroke{vee(), 1.0, styled()}, hatch, DrawnPage::Stroke{vee(), 1.0, styled()}});
    const std::string pdf = text(kicad::detail::drawingPdf(drawing));
    const auto hatchAt = pdf.find("q\n");
    REQUIRE(hatchAt != std::string::npos);
    // Plain inside the q ... Q, and the dashed style back after it without
    // being written again.
    CHECK(pdf.find("q\n0 J\n0 j\n10.0000 M\n[] 0.0000 d\n", hatchAt) == hatchAt);
    CHECK(pdf.find(" d\n", pdf.find("Q\n", hatchAt)) == std::string::npos);
    const std::string ps = text(kicad::detail::drawingPostScript(drawing));
    CHECK(ps.find("gsave\n0 setlinecap\n0 setlinejoin\n10.0000 setmiterlimit\n[] 0.0000 setdash\n") != std::string::npos);
}

TEST_CASE("drawing: each page has its own size") {
    // 100 by 100, then two of 200 by 50 at half the scale.
    auto drawing = drawingOf({DrawnPage::Stroke{vee(), 1.0}});
    for (int i = 0; i < 2; ++i) {
        DrawnPage page;
        page.width = 200.0;
        page.height = 50.0;
        page.mapping = {1.0, Vector2d(0.0), 50.0};
        page.operations = {DrawnPage::Stroke{vee(), 1.0}};
        drawing.pages.push_back(std::move(page));
    }
    const std::string pdf = text(kicad::detail::drawingPdf(drawing));
    CHECK(pdf.find("/MediaBox [0 0 100.0000 100.0000]") != std::string::npos);
    CHECK(pdf.find("/MediaBox [0 0 200.0000 50.0000]") != std::string::npos);
    // Each page is mapped by its own mapping: y flipped within its height.
    CHECK(pdf.find("0.0000 100.0000 m\n20.0000 80.0000 l\n") != std::string::npos);
    CHECK(pdf.find("0.0000 50.0000 m\n10.0000 40.0000 l\n") != std::string::npos);

    const std::string ps = text(kicad::detail::drawingPostScript(drawing));
    CHECK(ps.find("%%BoundingBox: 0 0 200 100\n") != std::string::npos);
    CHECK(ps.find("%%BeginSetup\n<< /PageSize [100.0000 100.0000] >> setpagedevice\n%%EndSetup\n") != std::string::npos);
    // The second page sets its size ahead of its save; the third, the same size, doesn't.
    CHECK(ps.find("%%Page: 2 2\n%%PageBoundingBox: 0 0 200 50\n%%BeginPageSetup\n<< /PageSize [200.0000 50.0000] >> setpagedevice\n%%EndPageSetup\nsave\n") !=
          std::string::npos);
    CHECK(ps.find("%%Page: 3 3\nsave\n") != std::string::npos);
    CHECK(ps.find("%%Page: 1 1\nsave\n") != std::string::npos);

    const std::string first = text(kicad::detail::drawingSvg(drawing, 0));
    const std::string second = text(kicad::detail::drawingSvg(drawing, 1));
    CHECK(first.find("width=\"100.0000pt\" height=\"100.0000pt\" viewBox=\"0 0 100.0000 100.0000\"") != std::string::npos);
    CHECK(second.find("width=\"200.0000pt\" height=\"50.0000pt\" viewBox=\"0 0 200.0000 50.0000\"") != std::string::npos);
    CHECK(second.find("d=\"M 0.0000 0.0000 L 10.0000 10.0000 L 20.0000 0.0000\"") != std::string::npos);
}

TEST_CASE("drawing: named pages and links") {
    // The root, 100 square, links to its child (200 by 50) and out; a third
    // page reuses the child's name, so links reach the first.
    auto drawing = drawingOf({});
    DrawnPage& root = drawing.pages.front();
    root.name = "root";
    const kicad::geo::Box2d area{Vector2d(10, 10), Vector2d(20, 15)};
    root.annotations = {DrawnPage::PageLink{area, "child"}, DrawnPage::Link{area, "https://example.com/a(b)&c"}, DrawnPage::PageLink{area, "missing"},
                        DrawnPage::Popup{area, "note"}};
    for (const char* name : {"child", "child"}) {
        DrawnPage page;
        page.width = 200.0;
        page.height = 50.0;
        page.mapping = {1.0, Vector2d(0.0), 50.0};
        page.name = name;
        drawing.pages.push_back(std::move(page));
    }
    CHECK(kicad::detail::namedPage(drawing, "child") == std::optional<std::size_t>(1));
    CHECK(!kicad::detail::namedPage(drawing, "missing"));
    CHECK(!kicad::detail::namedPage(drawing, ""));

    const std::string pdf = text(kicad::detail::drawingPdf(drawing));
    // Mapped to points: x doubled, y flipped within the page.
    CHECK(pdf.find("/Subtype /Link /Rect [20.0000 70.0000 40.0000 80.0000] /Border [0 0 0] /F 4 /Dest (child) >>") != std::string::npos);
    CHECK(pdf.find("/A << /S /URI /URI (https://example.com/a\\(b\\)&c) >>") != std::string::npos);
    CHECK(pdf.find("(missing)") == std::string::npos);
    CHECK(pdf.find("/Subtype /Square") != std::string::npos);
    // The name tree, in byte order, its child entry the first page so named.
    const auto tree = pdf.find("/Names << /Dests << /Names [(child) [");
    REQUIRE(tree != std::string::npos);
    const std::string childObject = pdf.substr(tree + 37, pdf.find(' ', tree + 37) - tree - 37);
    const auto object = pdf.find("\n" + childObject + " 0 obj\n<< /Type /Page ");
    REQUIRE(object != std::string::npos);
    CHECK(pdf.find("/MediaBox [0 0 200.0000 50.0000]", object) < pdf.find("endobj", object));
    CHECK(pdf.find("(root) [", tree) != std::string::npos);
    CHECK(pdf.find("(child)", tree + 30) > pdf.find("(root)", tree));

    const std::string ps = text(kicad::detail::drawingPostScript(drawing));
    CHECK(ps.find("/pdfmark where { pop } { userdict /pdfmark /cleartomark load put } ifelse\n%%EndProlog\n") != std::string::npos);
    CHECK(ps.find("[ /Dest (root) cvn /View [/Fit] /DEST pdfmark\n") != std::string::npos);
    const auto child = ps.find("[ /Dest (child) cvn /View [/Fit] /DEST pdfmark\n");
    REQUIRE(child != std::string::npos);
    CHECK(ps.find("/DEST pdfmark", ps.find('\n', child)) == std::string::npos);  // not again for the third page
    CHECK(ps.find("[ /Rect [20.0000 70.0000 40.0000 80.0000] /Border [0 0 0] /Dest (child) cvn /Subtype /Link /ANN pdfmark\n") != std::string::npos);
    CHECK(ps.find("/Action << /Subtype /URI /URI (https://example.com/a\\(b\\)&c) >> /Subtype /Link /ANN pdfmark\n") != std::string::npos);
    CHECK(ps.find("(missing)") == std::string::npos);
    // Without names or links, no pdfmark at all.
    CHECK(text(kicad::detail::drawingPostScript(drawingOf({}))).find("pdfmark") == std::string::npos);

    const std::string svg = text(kicad::detail::drawingSvg(drawing, 0, [](std::size_t page) { return "page" + std::to_string(page + 1) + ".svg"; }));
    CHECK(svg.find("<a href=\"page2.svg\" xlink:href=\"page2.svg\"><rect x=\"20.0000\" y=\"20.0000\" width=\"20.0000\" height=\"10.0000\"") != std::string::npos);
    CHECK(svg.find("<a href=\"https://example.com/a(b)&amp;c\"") != std::string::npos);
    CHECK(svg.find("<title>note</title>") != std::string::npos);
    // Without page files, page links are left out but the others stay.
    const std::string alone = text(kicad::detail::drawingSvg(drawing, 0));
    CHECK(alone.find("page2.svg") == std::string::npos);
    CHECK(alone.find("<a href=") != std::string::npos);
}

#if KICAD_RW_WITH_POPPLER
#include <memory>

#include <poppler-document.h>
#include <poppler-page.h>
#endif

namespace {

    /// A line of `text` in the box from `at`, `size` big, turned `degrees`.
    DrawnPage::Text line(std::string text, Vector2d at, Vector2d size, double degrees = 0.0) {
        return {std::move(text), kicad::geo::translationMatrix(at) * kicad::geo::rotationMatrix(kicad::geo::Angle<double>::degrees(degrees)) *
                                     kicad::geo::scaleMatrix(size)};
    }

#if KICAD_RW_WITH_POPPLER
    /// The text a viewer finds on each page of `pdf`.
    std::vector<std::string> extracted(const std::vector<std::uint8_t>& pdf) {
        const std::unique_ptr<poppler::document> document{
            poppler::document::load_from_raw_data(reinterpret_cast<const char*>(pdf.data()), static_cast<int>(pdf.size()))};
        REQUIRE(document != nullptr);
        std::vector<std::string> out;
        for (int i = 0; i < document->pages(); ++i) {
            const std::unique_ptr<poppler::page> page{document->create_page(i)};
            const auto utf8 = page->text().to_utf8();
            out.emplace_back(utf8.begin(), utf8.end());
        }
        return out;
    }
#endif

}  // namespace

TEST_CASE("drawing: searchable text") {
    const auto drawing = drawingOf({line("R1 10k", Vector2d(5, 5), Vector2d(12, 2)), line("Ω µF 𝔸 \xFF!", Vector2d(5, 20), Vector2d(16, 2)),
                                    line("", Vector2d(0, 0), Vector2d(1, 1))});
    const std::string pdf = text(kicad::detail::drawingPdf(drawing));
    // Invisible, in an em as tall as the box (4 points, two to the unit),
    // y flipped, the baseline 0.8 of the way down: 10 + 0.8 * 4 points below
    // the top.  Without advances the box's 12 by 2 is shared evenly but a
    // space a quarter: letters 6 / 5.25 ems, the space a quarter that.  The
    // second 1 shares the first's code; the second line's letters, at their
    // own width, have codes of their own.
    CHECK(pdf.find("q BT 3 Tr 4.0000 0.0000 0.0000 4.0000 10.0000 86.8000 Tm /T0 1 Tf <000000010002000100030004> Tj ET Q\n") != std::string::npos);
    CHECK(pdf.find("/W [0 [1143 1143 286 1143 1143 1185 296 1185 1185 1185 1185 1185]]") != std::string::npos);
    // Codes are given in the order the code points first appear, and shared;
    // a stray byte is U+FFFD and a code point past the basic plane a
    // surrogate pair.
    CHECK(pdf.find("<0001> <0031>\n") != std::string::npos);
    CHECK(pdf.find("<0005> <03A9>\n") != std::string::npos);
    CHECK(pdf.find("<0006> <0020>\n") != std::string::npos);
    CHECK(pdf.find("<0009> <D835DD38>\n") != std::string::npos);
    CHECK(pdf.find("<000A> <FFFD>\n") != std::string::npos);
    CHECK(pdf.find("12 beginbfchar\n") != std::string::npos);
    CHECK(pdf.find("/Subtype /Type0 /BaseFont /Helvetica /Encoding /Identity-H") != std::string::npos);
    CHECK(pdf.find("/FontFile") == std::string::npos);
    CHECK(pdf.find("/T0 ") != std::string::npos);
    // An empty line draws nothing, and without text there is no text font.
    CHECK(pdf.find("3 Tr", pdf.find("<0005000600070008000600090006000A000B>Tj")) == std::string::npos);
    CHECK(text(kicad::detail::drawingPdf(drawingOf({}))).find("/Type0") == std::string::npos);
    // PostScript has no invisible text.
    CHECK(text(kicad::detail::drawingPostScript(drawing)).find("R1") == std::string::npos);

    const std::string svg = text(kicad::detail::drawingSvg(drawing, 0));
    CHECK(svg.find("<text x=\"0\" textLength=\"1\" lengthAdjust=\"spacingAndGlyphs\" y=\"0\" font-family=\"Helvetica, Arial, sans-serif\" font-size=\"1\" "
                   "xml:space=\"preserve\" fill-opacity=\"0\" transform=\"matrix(24.0000 0.0000 0.0000 4.0000 10.0000 13.2000)\">R1 10k</text>") !=
          std::string::npos);
    // With advances, each character where its glyph starts.
    DrawnPage::Text placed = line("AB C", Vector2d(0, 0), Vector2d(10, 2));
    placed.advances = {0.3, 0.3, 0.1, 0.3};
    const std::string spaced = text(kicad::detail::drawingSvg(drawingOf({placed}), 0));
    CHECK(spaced.find("<text x=\"0.0000 0.3000 0.6000 0.7000\" y=\"0\"") != std::string::npos);
    const std::string spacedPdf = text(kicad::detail::drawingPdf(drawingOf({placed})));
    CHECK(spacedPdf.find("/W [0 [1500 1500 500 1500]]") != std::string::npos);
    CHECK(spacedPdf.find("<0000000100020003> Tj") != std::string::npos);

#if KICAD_RW_WITH_POPPLER
    const auto pages = extracted(kicad::detail::drawingPdf(drawing));
    REQUIRE(pages.size() == 1);
    CHECK(pages[0].find("R1 10k") != std::string::npos);
    CHECK(pages[0].find("Ω µF 𝔸 \xEF\xBF\xBD!") != std::string::npos);
#endif
}

TEST_CASE("drawing: searchable text in many scripts, and turned") {
    // 300 different code points, all in one font.
    std::string many;
    for (char32_t c = 0x4E00; c < 0x4E00 + 300; ++c) {
        many += static_cast<char>(0xE0 | (c >> 12U));
        many += static_cast<char>(0x80 | ((c >> 6U) & 0x3FU));
        many += static_cast<char>(0x80 | (c & 0x3FU));
    }
    const auto drawing = drawingOf({line(many, Vector2d(0, 30), Vector2d(48, 1)), line("sheet pin", Vector2d(40, 40), Vector2d(10, 2), -90.0)});
    const std::string pdf = text(kicad::detail::drawingPdf(drawing));
    CHECK(pdf.find("/T1 ") == std::string::npos);
    CHECK(pdf.find("012B") != std::string::npos);
#if KICAD_RW_WITH_POPPLER
    const auto pages = extracted(kicad::detail::drawingPdf(drawing));
    REQUIRE(pages.size() == 1);
    std::string found;
    for (const char c : pages[0]) {
        if (c != '\n' && c != ' ') {
            found += c;
        }
    }
    CHECK(found.find(many) != std::string::npos);
    CHECK(found.find("sheetpin") != std::string::npos);
#endif
}

TEST_CASE("drawing: a PDF outline nests its entries, the top level open") {
    auto drawing = drawingOf({});
    using Entry = kicad::detail::Drawing::OutlineEntry;
    Entry root{"root", 0, std::nullopt, {}};
    root.children.push_back(Entry{"R1 (10k)", 0, kicad::geo::Box2d{Vector2d(10, 10), Vector2d(20, 15)}, {}});
    Entry inner{"Gr\xC3\xBC\xC3\x9F" "e \xF0\x9F\x98\x80", 0, std::nullopt, {Entry{"leaf", 0, std::nullopt, {}}}};
    root.children.push_back(std::move(inner));
    root.children.push_back(Entry{"nowhere", 5, std::nullopt, {Entry{"lost", 0, std::nullopt, {}}}});
    drawing.outline.push_back(std::move(root));

    const std::string pdf = text(kicad::detail::drawingPdf(drawing));
    CHECK(pdf.find("/PageMode /UseOutlines") != std::string::npos);
    // The root: three visible entries (itself and its two shown children).
    CHECK(pdf.find("<< /Type /Outlines /First ") != std::string::npos);
    CHECK(pdf.find(" /Count 3 >>") != std::string::npos);
    // Open at the top, closed below; a box is an /XYZ view in page points,
    // centred on it and zoomed so it fills the page's shape.
    CHECK(pdf.find("<< /Title (root) /Parent ") != std::string::npos);
    CHECK(pdf.find(" /Count 2 /Dest [") != std::string::npos);
    CHECK(pdf.find(" /Count -1 /Dest [") != std::string::npos);
    CHECK(pdf.find("/Title (R1 \\(10k\\))") != std::string::npos);
    CHECK(pdf.find(" 0 R /XYZ 20.0000 85.0000 5.0000] >>") != std::string::npos);
    // Text beyond ASCII as UTF-16BE, a surrogate pair beyond the basic plane.
    CHECK(pdf.find("/Title <FEFF0047007200FC00DF00650020D83DDE00>") != std::string::npos);
    // An entry for a page there is not is left out, with its children.
    CHECK(pdf.find("nowhere") == std::string::npos);
    CHECK(pdf.find("lost") == std::string::npos);
    // Without an outline, none.
    CHECK(text(kicad::detail::drawingPdf(drawingOf({}))).find("/Outlines") == std::string::npos);
}

TEST_CASE("drawing: links can lead to a place on a page, zoomed to it") {
    auto drawing = drawingOf({});
    DrawnPage& page = drawing.pages.front();
    page.name = "page";
    page.places = {DrawnPage::Place{"spot", kicad::geo::Box2d{Vector2d(10, 10), Vector2d(20, 15)}}, DrawnPage::Place{"page", kicad::geo::Box2d{}}};
    page.annotations = {DrawnPage::PageLink{kicad::geo::Box2d{Vector2d(0, 0), Vector2d(5, 5)}, "spot"}};
    CHECK(kicad::detail::namedPage(drawing, "spot") == std::optional<std::size_t>(0));

    const std::string pdf = text(kicad::detail::drawingPdf(drawing));
    CHECK(pdf.find("/Dest (spot) >>") != std::string::npos);
    const auto spot = pdf.find("(spot) [");
    REQUIRE(spot != std::string::npos);
    CHECK(pdf.find(" 0 R /XYZ 20.0000 85.0000 5.0000] ", spot) < pdf.find(']', spot) + 1);
    // A page's name wins over a place's.
    const auto named = pdf.find("(page) [");
    REQUIRE(named != std::string::npos);
    CHECK(pdf.find(" 0 R /Fit] ", named) < pdf.find(']', named) + 1);

    const std::string ps = text(kicad::detail::drawingPostScript(drawing));
    CHECK(ps.find("[ /Dest (spot) cvn /View [/XYZ 20.0000 85.0000 5.0000] /DEST pdfmark\n") != std::string::npos);
    CHECK(ps.find("/Dest (spot) cvn /Subtype /Link /ANN pdfmark") != std::string::npos);
}
