#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <numbers>
#include <string>
#include <tuple>
#include <variant>
#include <vector>

#include "KiCad/Drawing.hpp"
#include "KiCad/Geometry/RigidTransform.hpp"
#include "TestFramework.hpp"

using kicad::ErrorCode;
using kicad::Font;
using kicad::HorizontalJustification;
using kicad::Justification;
using kicad::Text;
using kicad::Vector2d;
using kicad::VerticalJustification;
using kicad::geometry::Bezier2d;
using kicad::geometry::Box2d;
using kicad::geometry::BRep2d;
using kicad::geometry::Line2d;
using kicad::geometry::Polygon2d;

namespace {

    // The fonts in Tests/Data/fonts are made by Tools/GenerateTestFonts.py: a
    // regular and a bold face of "KiCad RW Test" with 1000 units per em, an
    // ascender of 800, a descender of -200 and a line height of 1200.  Their
    // A, B and V are boxes from 50 to 50 short of the advance and from the
    // baseline to 700 up; O is a ring of curves.
    const std::filesystem::path fontDirectory = std::filesystem::path(KICAD_RW_TEST_DATA_DIR) / "fonts";

    Font testFont(double height) {
        Font font;
        font.face = "KiCad RW Test";
        font.height = height;
        return font;
    }

    /// Text in its own frame, as kicad::Text measures and outlines it, set on
    /// the page by `placement` as an owner would place it.
    struct PlacedText : Text {
        kicad::geometry::RigidTransform placement;

        [[nodiscard]] kicad::Result<kicad::geometry::OrientedBox2d> measure(const std::vector<std::filesystem::path>& fontPaths, bool useSystemFonts) const {
            return Text::measure(fontPaths, useSystemFonts).transform([&](const auto& box) { return box.transformed(placement.matrix()); });
        }

        [[nodiscard]] kicad::Result<std::vector<Polygon2d>> polygons(const std::vector<std::filesystem::path>& fontPaths, bool useSystemFonts) const {
            return Text::polygons(fontPaths, useSystemFonts).transform([&](std::vector<Polygon2d> out) {
                for (auto& polygon : out) {
                    polygon.transform(placement.matrix());
                }
                return out;
            });
        }

        [[nodiscard]] kicad::Result<BRep2d> brep(const std::vector<std::filesystem::path>& fontPaths, bool useSystemFonts) const {
            return Text::brep(fontPaths, useSystemFonts).transform([&](BRep2d shape) {
                shape.transform(placement.matrix());
                return shape;
            });
        }
    };

    PlacedText testText(const std::string& text, double height) {
        PlacedText out;
        out.text = text;
        out.placement.position = {10.0, 20.0};
        out.font = testFont(height);
        return out;
    }

}  // namespace

#if KICAD_RW_TEST_FONTS

namespace {

    const std::filesystem::path regularFile = fontDirectory / "KiCadRWTest-Regular.ttf";

    bool near(double a, double b) {
        return std::abs(a - b) < 1e-9;
    }

    bool near(const Vector2d& size, double width, double height) {
        return near(size.x(), width) && near(size.y(), height);
    }

    bool near(const Box2d& box, const Vector2d& start, const Vector2d& end) {
        return near(box.start, start.x(), start.y()) && near(box.end, end.x(), end.y());
    }

    bool near(const Polygon2d& polygon, const std::vector<Vector2d>& points) {
        if (polygon.points.size() != points.size()) {
            return false;
        }
        for (std::size_t i = 0; i < points.size(); ++i) {
            if (!near(polygon.points[i], points[i].x(), points[i].y())) {
                return false;
            }
        }
        return true;
    }

}  // namespace

TEST_CASE("measureText measures one line in millimetres") {
    const auto size = testFont(2.0).measureText("AB", {fontDirectory}, false);
    REQUIRE_OK(size);
    // A (600) + B (700) wide and ascender (800) to descender (-200) tall, at 2 mm per 1000 units.
    CHECK(near(*size, 2.6, 2.0));
}

TEST_CASE("measureText applies kerning") {
    const auto size = testFont(1.0).measureText("AV", {fontDirectory}, false);
    REQUIRE_OK(size);
    CHECK(near(size->x(), 1.1));
}

TEST_CASE("measureText scales the em square to the font width and height") {
    auto font = testFont(2.0);
    font.width = 1.0;
    const auto size = font.measureText("AB", {fontDirectory}, false);
    REQUIRE_OK(size);
    CHECK(near(*size, 1.3, 2.0));

    font.height.reset();
    const auto widthOnly = font.measureText("AB", {fontDirectory}, false);
    REQUIRE_OK(widthOnly);
    CHECK(near(*widthOnly, 1.3, 1.0));
}

TEST_CASE("measureText spaces lines by the line height and line spacing") {
    auto font = testFont(1.0);
    font.lineSpacing = 1.5;
    const auto size = font.measureText("A\r\nBB", {fontDirectory}, false);
    REQUIRE_OK(size);
    // The widest line is BB (1400); the second baseline is 1.5 * 1200 below the first.
    CHECK(near(*size, 1.4, 2.8));

    const auto empty = testFont(1.0).measureText("", {fontDirectory}, false);
    REQUIRE_OK(empty);
    CHECK(near(*empty, 0.0, 1.0));
}

TEST_CASE("measureText picks the face closest to the style asked for") {
    auto font = testFont(1.0);
    font.bold = true;
    const auto bold = font.measureText("AB", {fontDirectory}, false);
    REQUIRE_OK(bold);
    CHECK(near(bold->x(), 1.5));

    // There is no italic face: the regular one stands in, unslanted.
    font.bold = false;
    font.italic = true;
    const auto italic = font.measureText("AB", {fontDirectory}, false);
    REQUIRE_OK(italic);
    CHECK(near(italic->x(), 1.3));
}

TEST_CASE("measureText matches family and full names ignoring case") {
    auto font = testFont(1.0);
    font.face = "kicad rw TEST";
    const auto family = font.measureText("AB", {fontDirectory}, false);
    REQUIRE_OK(family);
    CHECK(near(family->x(), 1.3));

    font.face = "KiCad RW Test Bold";
    const auto fullName = font.measureText("AB", {fontDirectory}, false);
    REQUIRE_OK(fullName);
    CHECK(near(fullName->x(), 1.5));
}

TEST_CASE("measureText searches the font paths in order") {
    auto font = testFont(1.0);
    font.bold = true;
    // The regular file is listed first, so its face is used despite the bold one later.
    const auto first = font.measureText("AB", {"/no/such/directory", regularFile, fontDirectory}, false);
    REQUIRE_OK(first);
    CHECK(near(first->x(), 1.3));

    const auto directory = font.measureText("AB", {fontDirectory, regularFile}, false);
    REQUIRE_OK(directory);
    CHECK(near(directory->x(), 1.5));
}

TEST_CASE("measureText reports a face that cannot be found") {
    auto font = testFont(1.0);
    font.face = "No Such Font Face For kicad_rw";
    const auto local = font.measureText("AB", {fontDirectory}, false);
    REQUIRE(!local);
    CHECK_EQ(local.error().code, ErrorCode::FontNotFound);

    // Fontconfig substitutes another family, which is not taken for the one asked for.
    const auto system = font.measureText("AB", {}, true);
    REQUIRE(!system);
    CHECK_EQ(system.error().code, ErrorCode::FontNotFound);

    const auto nowhere = testFont(1.0).measureText("AB", {}, false);
    REQUIRE(!nowhere);
    CHECK_EQ(nowhere.error().code, ErrorCode::FontNotFound);
}

TEST_CASE("measureText reports a character the face has no glyph for") {
    const auto size = testFont(1.0).measureText("AZ", {fontDirectory}, false);
    REQUIRE(!size);
    CHECK_EQ(size.error().code, ErrorCode::RenderingFailed);
    CHECK(size.error().message.find("U+005A") != std::string::npos);

    const auto nonAscii = testFont(1.0).measureText("A\xC3\xA9", {fontDirectory}, false);
    REQUIRE(!nonAscii);
    CHECK(nonAscii.error().message.find("U+00E9") != std::string::npos);
}

TEST_CASE("Text::measure centres the text on its position by default") {
    const auto box = testText("AB", 2.0).measure({fontDirectory}, false);
    REQUIRE_OK(box);
    // 2.6 mm wide and 2 mm tall about (10, 20).
    CHECK(near(box->boundingBox(), {8.7, 19.0}, {11.3, 21.0}));
}

TEST_CASE("Text::measure sets the text against its position by the justification") {
    auto text = testText("AB", 2.0);
    text.justification = Justification{HorizontalJustification::Left, VerticalJustification::Top};
    const auto leftTop = text.measure({fontDirectory}, false);
    REQUIRE_OK(leftTop);
    CHECK(near(leftTop->boundingBox(), {10.0, 20.0}, {12.6, 22.0}));

    text.justification = Justification{HorizontalJustification::Right, VerticalJustification::Bottom};
    const auto rightBottom = text.measure({fontDirectory}, false);
    REQUIRE_OK(rightBottom);
    CHECK(near(rightBottom->boundingBox(), {7.4, 18.0}, {10.0, 20.0}));

    text.justification = Justification{HorizontalJustification::Left, VerticalJustification::Top, true};
    const auto mirrored = text.measure({fontDirectory}, false);
    REQUIRE_OK(mirrored);
    CHECK(near(mirrored->boundingBox(), {7.4, 20.0}, {10.0, 22.0}));
}

TEST_CASE("Text::measure turns the text about its position") {
    auto text = testText("AB", 2.0);
    text.justification = Justification{HorizontalJustification::Left, VerticalJustification::Top};
    text.placement.angle = kicad::Angled::degrees(90.0);
    const auto box = text.measure({fontDirectory}, false);
    REQUIRE_OK(box);
    // The text's x axis turns toward y: it runs 2.6 mm down from the position, its top to the right.
    CHECK(near(box->boundingBox(), {8.0, 20.0}, {10.0, 22.6}));
}

TEST_CASE("Text::measure mirrors the text across its local y axis") {
    auto text = testText("AB", 2.0);
    text.justification = Justification{HorizontalJustification::Left, VerticalJustification::Top, true};
    text.placement.angle = kicad::Angled::degrees(90.0);
    const auto box = text.measure({fontDirectory}, false);
    REQUIRE_OK(box);
    // Mirrored, the text runs along its negative x axis, which the turn points up the page.
    CHECK(near(box->boundingBox(), {8.0, 17.4}, {10.0, 20.0}));
}

TEST_CASE("Text::polygons outlines each glyph as placed") {
    auto text = testText("AB", 2.0);
    text.justification = Justification{HorizontalJustification::Left, VerticalJustification::Top};
    const auto polygons = text.polygons({fontDirectory}, false);
    REQUIRE_OK(polygons);
    REQUIRE(polygons->size() == 2u);
    // The baseline is the ascender (1.6 mm) below the top; B starts after A's 1.2 mm advance.
    CHECK(near((*polygons)[0], {{10.1, 21.6}, {10.1, 20.2}, {11.1, 20.2}, {11.1, 21.6}}));
    CHECK(near((*polygons)[1], {{11.3, 21.6}, {11.3, 20.2}, {12.5, 20.2}, {12.5, 21.6}}));
    CHECK(near((*polygons)[0].signedArea(), 1.4));
}

TEST_CASE("Text::polygons sets each line by the horizontal justification") {
    auto text = testText("A\nBB", 1.0);
    text.justification = Justification{HorizontalJustification::Right, VerticalJustification::Top};
    const auto polygons = text.polygons({fontDirectory}, false);
    REQUIRE_OK(polygons);
    REQUIRE(polygons->size() == 3u);
    // BB is 1.4 mm wide and ends at the position, as does A on the line above it.
    CHECK(near((*polygons)[0].boundingBox(), {9.45, 20.1}, {9.95, 20.8}));
    CHECK(near((*polygons)[1].boundingBox(), {8.65, 21.3}, {9.25, 22.0}));
    CHECK(near((*polygons)[2].boundingBox(), {9.35, 21.3}, {9.95, 22.0}));
}

TEST_CASE("Text::polygons keeps filled contours clockwise when mirrored and turned") {
    auto text = testText("A", 2.0);
    text.justification = Justification{HorizontalJustification::Left, VerticalJustification::Top, true};
    text.placement.angle = kicad::Angled::degrees(30.0);
    const auto polygons = text.polygons({fontDirectory}, false);
    REQUIRE_OK(polygons);
    REQUIRE(polygons->size() == 1u);
    CHECK(near((*polygons)[0].signedArea(), 1.4));

    text.placement.angle = kicad::Angled::degrees(0.0);
    const auto unturned = text.polygons({fontDirectory}, false);
    REQUIRE_OK(unturned);
    CHECK(near((*unturned)[0].boundingBox(), {8.9, 20.2}, {9.9, 21.6}));
}

TEST_CASE("Text::polygons flattens curves within a thousandth of the font size") {
    auto text = testText("O", 2.0);
    text.justification = Justification{HorizontalJustification::Left, VerticalJustification::Top};
    const auto polygons = text.polygons({fontDirectory}, false);
    REQUIRE_OK(polygons);
    REQUIRE(polygons->size() == 2u);
    // The ring is centred 350 units across and up, at 2 mm per 1000 units.
    const Vector2d centre{10.7, 20.9};
    const double tolerance = 0.002;
    // The curves through the ring's points stray outside its circles by
    // under 0.4%, and the glyph's control points are rounded to whole units.
    const double rounding = 0.002;
    for (const auto& [index, radius, sign] : {std::tuple{0u, 0.6, 1.0}, std::tuple{1u, 0.4, -1.0}}) {
        const auto& points = (*polygons)[index].points;
        CHECK(points.size() > 16u);
        CHECK(sign * (*polygons)[index].signedArea() > 0.0);
        for (std::size_t i = 0; i < points.size(); ++i) {
            const Vector2d vertex = points[i] - centre;
            const Vector2d midpoint = (points[i] + points[(i + 1) % points.size()]) * 0.5 - centre;
            CHECK(vertex.magnitude() <= radius * 1.004 + rounding);
            CHECK(vertex.magnitude() >= radius - rounding);
            CHECK(midpoint.magnitude() >= radius - rounding - tolerance);
        }
    }
}

TEST_CASE("Text::polygons gives nothing for spaces and empty text") {
    const auto spaces = testText("  ", 1.0).polygons({fontDirectory}, false);
    REQUIRE_OK(spaces);
    CHECK(spaces->empty());
    const auto empty = testText("", 1.0).polygons({fontDirectory}, false);
    REQUIRE_OK(empty);
    CHECK(empty->empty());
}

TEST_CASE("Text::polygons reports what measureText reports") {
    const auto missing = testText("AZ", 1.0).polygons({fontDirectory}, false);
    REQUIRE(!missing);
    CHECK_EQ(missing.error().code, ErrorCode::RenderingFailed);
}

TEST_CASE("Text::brep outlines every glyph as one shape") {
    auto text = testText("AB\nV", 2.0);
    text.justification = Justification{HorizontalJustification::Left, VerticalJustification::Top};
    const auto shape = text.brep({fontDirectory}, false);
    REQUIRE_OK(shape);
    REQUIRE(shape->loops.size() == 3u);
    CHECK(shape->closed(1e-9));
    for (const auto& loop : shape->loops) {
        CHECK(loop.edges.size() == 4u);
        CHECK(std::ranges::all_of(loop.edges, [](const BRep2d::Edge& edge) { return std::holds_alternative<Line2d>(edge); }));
    }
    // Each loop has the box and area of the matching polygon; B is wider.
    const auto polygons = text.polygons({fontDirectory}, false);
    REQUIRE_OK(polygons);
    REQUIRE(polygons->size() == 3u);
    for (std::size_t i = 0; i < 3; ++i) {
        const auto a = BRep2d{{shape->loops[i]}}.boundingBox();
        const auto b = (*polygons)[i].boundingBox();
        CHECK(near(a, b.min(), b.max()));
        CHECK(near(shape->loops[i].signedArea(), (*polygons)[i].signedArea()));
    }
    CHECK(near(shape->signedArea(), 1.4 + 1.68 + 1.4));
}

TEST_CASE("Text::brep keeps curves, with holes turning the other way") {
    auto text = testText("O", 2.0);
    text.justification = Justification{HorizontalJustification::Left, VerticalJustification::Top};
    const auto shape = text.brep({fontDirectory}, false);
    REQUIRE_OK(shape);
    REQUIRE(shape->loops.size() == 2u);
    CHECK(shape->closed(1e-9));
    const Vector2d centre{10.7, 20.9};
    const double rounding = 0.002;
    for (const auto& [index, radius, sign] : {std::tuple{0u, 0.6, 1.0}, std::tuple{1u, 0.4, -1.0}}) {
        const auto& loop = shape->loops[index];
        CHECK(sign * loop.signedArea() > 0.0);
        CHECK(std::abs(std::abs(loop.signedArea()) - std::numbers::pi * radius * radius) < 0.01);
        for (const auto& edge : loop.edges) {
            const auto* curve = std::get_if<Bezier2d>(&edge);
            REQUIRE(curve != nullptr);
            for (double t = 0.0; t <= 1.0; t += 0.125) {
                const double distance = (curve->pointAt(t) - centre).magnitude();
                CHECK(distance <= radius * 1.004 + rounding);
                CHECK(distance >= radius - rounding);
            }
        }
    }
    // The flattened polygons enclose nearly the same area.
    const auto polygons = text.polygons({fontDirectory}, false);
    REQUIRE_OK(polygons);
    CHECK(std::abs(shape->signedArea() - ((*polygons)[0].signedArea() + (*polygons)[1].signedArea())) < 0.005);
}

TEST_CASE("Text::brep keeps filled loops clockwise when mirrored and turned") {
    auto text = testText("AO", 2.0);
    text.justification = Justification{HorizontalJustification::Left, VerticalJustification::Top, true};
    text.placement.angle = kicad::Angled::degrees(30.0);
    const auto shape = text.brep({fontDirectory}, false);
    REQUIRE_OK(shape);
    REQUIRE(shape->loops.size() == 3u);
    CHECK(shape->closed(1e-9));
    CHECK(near(shape->loops[0].signedArea(), 1.4));
    CHECK(shape->loops[1].signedArea() > 0.0);
    CHECK(shape->loops[2].signedArea() < 0.0);
}

TEST_CASE("Text::brep gives nothing for spaces and fails as polygons fails") {
    const auto spaces = testText("  ", 1.0).brep({fontDirectory}, false);
    REQUIRE_OK(spaces);
    CHECK(spaces->loops.empty());
    const auto missing = testText("AZ", 1.0).brep({fontDirectory}, false);
    REQUIRE(!missing);
    CHECK_EQ(missing.error().code, ErrorCode::RenderingFailed);
}

#else

TEST_CASE("Text::brep fails without font support") {
    const auto shape = testText("AB", 1.0).brep({fontDirectory}, false);
    REQUIRE(!shape);
    CHECK_EQ(shape.error().code, ErrorCode::RenderingFailed);
}

TEST_CASE("Text::polygons fails without font support") {
    const auto polygons = testText("AB", 1.0).polygons({fontDirectory}, false);
    REQUIRE(!polygons);
    CHECK_EQ(polygons.error().code, ErrorCode::RenderingFailed);
}

TEST_CASE("Text::measure fails without font support") {
    const auto box = testText("AB", 1.0).measure({fontDirectory}, false);
    REQUIRE(!box);
    CHECK_EQ(box.error().code, ErrorCode::RenderingFailed);
}

TEST_CASE("measureText fails without font support") {
    const auto size = testFont(1.0).measureText("AB", {fontDirectory}, false);
    REQUIRE(!size);
    CHECK_EQ(size.error().code, ErrorCode::RenderingFailed);
}

#endif

TEST_CASE("measureText refuses stroke fonts, missing sizes and invalid text") {
    Font stroke;
    stroke.height = 1.0;
    const auto noFace = stroke.measureText("AB", {fontDirectory}, false);
    REQUIRE(!noFace);
    CHECK_EQ(noFace.error().code, ErrorCode::InvalidArgument);

    stroke.face = "KiCad Font";
    const auto kicadFont = stroke.measureText("AB", {fontDirectory}, false);
    REQUIRE(!kicadFont);
    CHECK_EQ(kicadFont.error().code, ErrorCode::InvalidArgument);

    auto font = testFont(1.0);
    font.height.reset();
    const auto noSize = font.measureText("AB", {fontDirectory}, false);
    REQUIRE(!noSize);
    CHECK_EQ(noSize.error().code, ErrorCode::InvalidArgument);

    font.height = -1.0;
    const auto negative = font.measureText("AB", {fontDirectory}, false);
    REQUIRE(!negative);
    CHECK_EQ(negative.error().code, ErrorCode::InvalidArgument);

    const auto invalid = testFont(1.0).measureText("A\xFF", {fontDirectory}, false);
    REQUIRE(!invalid);
    CHECK_EQ(invalid.error().code, ErrorCode::InvalidEncoding);
}

TEST_CASE("Text::measure reports what measuring the font reports") {
    auto text = testText("AB", 1.0);
    text.font.face.reset();
    const auto box = text.measure({fontDirectory}, false);
    REQUIRE(!box);
    CHECK_EQ(box.error().code, ErrorCode::InvalidArgument);
}
