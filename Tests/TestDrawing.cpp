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
