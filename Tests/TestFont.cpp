/// @file
/// Fonts, and the text measured and drawn in them.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <numbers>
#include <optional>
#include <string>
#include <thread>
#include <tuple>
#include <variant>
#include <vector>

#include "Detail/Shapes.hpp"
#include "Detail/SvgGlyphs.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Geometry/RigidTransform.hpp"
#include "TestFramework.hpp"

using qicad::ErrorCode;
using qicad::Font;
using qicad::HorizontalJustification;
using qicad::Justification;
using qicad::Text;
using qicad::Vector2d;
using qicad::VerticalJustification;
using qicad::geo::Bezier2d;
using qicad::geo::Box2d;
using qicad::geo::BRep2d;
using qicad::geo::Line2d;
using qicad::geo::Polygon2d;

namespace {

    // The fonts in Tests/Data/fonts are made by Tools/GenerateTestFonts.py: a
    // regular and a bold face of "QiCad Test" with 1000 units per em, an
    // ascender of 800, a descender of -200 and a line height of 1200.  Their
    // A, B and V are boxes from 50 to 50 short of the advance and from the
    // baseline to 700 up; O is a ring of curves.
    const std::filesystem::path fontDirectory = std::filesystem::path(QICAD_TEST_DATA_DIR) / "fonts";

    /// The size that gives an outline face's em `em`: an em is 1.4 times the size.  The tests of outline
    /// faces are reckoned in their ems, as the face's units are.
    double sizeFor(double em) {
        return em / 1.4;
    }

    /// How far below its position one line of outline text, its em `em`, has its baseline when
    /// justified `vertical`: not by the face's metrics, but by its size H alone, in whole
    /// nanometres: H below for top, H less half of 1.17 H for centred, and H less 1.17 H for bottom.
    double baselineBelow(double em, VerticalJustification vertical) {
        const auto height = static_cast<std::int64_t>(std::llround(sizeFor(em) * 1e6));
        const auto block = static_cast<std::int64_t>(1.17 * static_cast<double>(height));
        std::int64_t below = height - block / 2;
        if (vertical == VerticalJustification::Top) {
            below = height;
        } else if (vertical == VerticalJustification::Bottom) {
            below = height - block;
        }
        return static_cast<double>(below) / 1e6;
    }

    /// The distance between the baselines of outline text, its em `em`: 1.68 times its size, in
    /// whole nanometres.
    double pitchFor(double em) {
        const auto height = static_cast<std::int64_t>(std::llround(sizeFor(em) * 1e6));
        return static_cast<double>(static_cast<std::int64_t>(1.68 * static_cast<double>(height))) / 1e6;
    }

    /// The test face, its em `height` tall.
    Font testFont(double height) {
        Font font;
        font.face = "QiCad Test";
        font.height = sizeFor(height);
        return font;
    }

    /// Text in its own frame, as qicad::Text measures and outlines it, set on
    /// the page by `placement` as an owner would place it.
    struct PlacedText : Text {
        qicad::geo::RigidTransform placement;

        [[nodiscard]] qicad::Result<qicad::geo::OrientedBox2d> measure(const std::vector<std::filesystem::path>& fontPaths, bool useSystemFonts) const {
            return Text::measure(fontPaths, useSystemFonts).transform([&](const auto& box) { return box.transformed(placement.matrix()); });
        }

        [[nodiscard]] qicad::Result<std::vector<Polygon2d>> polygons(const std::vector<std::filesystem::path>& fontPaths, bool useSystemFonts) const {
            return Text::polygons(fontPaths, useSystemFonts).transform([&](std::vector<Polygon2d> out) {
                for (auto& polygon : out) {
                    polygon.transform(placement.matrix());
                }
                return out;
            });
        }

        [[nodiscard]] qicad::Result<BRep2d> brep(const std::vector<std::filesystem::path>& fontPaths, bool useSystemFonts) const {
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

#if QICAD_TEST_FONTS

namespace {

    const std::filesystem::path regularFile = fontDirectory / "QiCadTest-Regular.ttf";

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
    font.width = sizeFor(1.0);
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
    font.face = "qicad TEST";
    const auto family = font.measureText("AB", {fontDirectory}, false);
    REQUIRE_OK(family);
    CHECK(near(family->x(), 1.3));

    font.face = "QiCad Test Bold";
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
    font.face = "No Such Font Face For qicad";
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

TEST_CASE("measureText takes a character the face has no glyph for from the default font") {
    const auto a = testFont(1.0).measureText("A", {fontDirectory}, false);
    const auto az = testFont(1.0).measureText("AZ", {fontDirectory}, false);
    REQUIRE_OK(a);
    REQUIRE_OK(az);
    CHECK(az->x() > a->x());
    CHECK_EQ(az->y(), a->y());

    const auto withPolygons = testText("AZ", 1.0).polygons({fontDirectory}, false);
    REQUIRE_OK(withPolygons);
    CHECK(withPolygons->size() > 1);
}

TEST_CASE("measureText draws a character no font has a glyph for as the missing glyph") {
    // U+E000 is for private use, so neither face has a glyph for it.
    const auto a = testFont(1.0).measureText("A", {fontDirectory}, false);
    const auto missing = testFont(1.0).measureText("A\xEE\x80\x80", {fontDirectory}, false);
    REQUIRE_OK(a);
    REQUIRE_OK(missing);
    CHECK(missing->x() >= a->x());

    REQUIRE_OK(testText("A\xEE\x80\x80", 1.0).polygons({fontDirectory}, false));
    REQUIRE_OK(testText("A\xEE\x80\x80", 1.0).brep({fontDirectory}, false));
    Font stroke;
    stroke.height = 1.0;
    REQUIRE_OK(stroke.measureText("\xEE\x80\x80", {}, false));
}

TEST_CASE("Text::measure centres the text on its position by default") {
    const auto box = testText("AB", 2.0).measure({fontDirectory}, false);
    REQUIRE_OK(box);
    // 2.6 mm wide about x = 10; its box, the ascender (1.6 mm) over the baseline to the descender
    // (0.4 mm) under it, is not centred on y = 20, but is where the size alone puts the baseline.
    const double top = 20.0 + baselineBelow(2.0, VerticalJustification::Center) - 1.6;
    CHECK(near(box->boundingBox(), {8.7, top}, {11.3, top + 2.0}));
}

TEST_CASE("Text::measure sets the text against its position by the justification") {
    auto text = testText("AB", 2.0);
    text.justification = Justification{HorizontalJustification::Left, VerticalJustification::Top};
    const auto leftTop = text.measure({fontDirectory}, false);
    REQUIRE_OK(leftTop);
    const double top = 20.0 + baselineBelow(2.0, VerticalJustification::Top) - 1.6;
    CHECK(near(leftTop->boundingBox(), {10.0, top}, {12.6, top + 2.0}));

    text.justification = Justification{HorizontalJustification::Right, VerticalJustification::Bottom};
    const auto rightBottom = text.measure({fontDirectory}, false);
    REQUIRE_OK(rightBottom);
    const double bottomTop = 20.0 + baselineBelow(2.0, VerticalJustification::Bottom) - 1.6;
    CHECK(near(rightBottom->boundingBox(), {7.4, bottomTop}, {10.0, bottomTop + 2.0}));

    text.justification = Justification{HorizontalJustification::Left, VerticalJustification::Top, true};
    const auto mirrored = text.measure({fontDirectory}, false);
    REQUIRE_OK(mirrored);
    CHECK(near(mirrored->boundingBox(), {7.4, top}, {10.0, top + 2.0}));
}

TEST_CASE("Text::measure turns the text about its position") {
    auto text = testText("AB", 2.0);
    text.justification = Justification{HorizontalJustification::Left, VerticalJustification::Top};
    text.placement.angle = qicad::Angled::degrees(90.0);
    const auto box = text.measure({fontDirectory}, false);
    REQUIRE_OK(box);
    // The text's x axis turns away from y: it runs 2.6 mm up from the position, its top to the left.
    const double left = 10.0 + baselineBelow(2.0, VerticalJustification::Top) - 1.6;
    CHECK(near(box->boundingBox(), {left, 17.4}, {left + 2.0, 20.0}));
}

TEST_CASE("Text::measure mirrors the text across its local y axis") {
    auto text = testText("AB", 2.0);
    text.justification = Justification{HorizontalJustification::Left, VerticalJustification::Top, true};
    text.placement.angle = qicad::Angled::degrees(90.0);
    const auto box = text.measure({fontDirectory}, false);
    REQUIRE_OK(box);
    // Mirrored, the text runs along its negative x axis, which the turn points down the page.
    const double left = 10.0 + baselineBelow(2.0, VerticalJustification::Top) - 1.6;
    CHECK(near(box->boundingBox(), {left, 20.0}, {left + 2.0, 22.6}));
}

TEST_CASE("Text::polygons outlines each glyph as placed") {
    auto text = testText("AB", 2.0);
    text.justification = Justification{HorizontalJustification::Left, VerticalJustification::Top};
    const auto polygons = text.polygons({fontDirectory}, false);
    REQUIRE_OK(polygons);
    REQUIRE(polygons->size() == 2u);
    // The baseline is the size below the position; B starts after A's 1.2 mm advance.
    const double base = 20.0 + baselineBelow(2.0, VerticalJustification::Top);
    CHECK(near((*polygons)[0], {{10.1, base}, {10.1, base - 1.4}, {11.1, base - 1.4}, {11.1, base}}));
    CHECK(near((*polygons)[1], {{11.3, base}, {11.3, base - 1.4}, {12.5, base - 1.4}, {12.5, base}}));
    CHECK(near((*polygons)[0].signedArea(), 1.4));
}

TEST_CASE("Text::polygons sets each line by the horizontal justification") {
    auto text = testText("A\nBB", 1.0);
    text.justification = Justification{HorizontalJustification::Right, VerticalJustification::Top};
    const auto polygons = text.polygons({fontDirectory}, false);
    REQUIRE_OK(polygons);
    REQUIRE(polygons->size() == 3u);
    // BB is 1.4 mm wide and ends at the position, as does A on the line above it.  The lines are
    // 1.68 times the size apart.
    const double first = 20.0 + baselineBelow(1.0, VerticalJustification::Top);
    const double second = first + pitchFor(1.0);
    CHECK(near((*polygons)[0].boundingBox(), {9.45, first - 0.7}, {9.95, first}));
    CHECK(near((*polygons)[1].boundingBox(), {8.65, second - 0.7}, {9.25, second}));
    CHECK(near((*polygons)[2].boundingBox(), {9.35, second - 0.7}, {9.95, second}));
}

TEST_CASE("Text::polygons keeps filled contours clockwise when mirrored and turned") {
    auto text = testText("A", 2.0);
    text.justification = Justification{HorizontalJustification::Left, VerticalJustification::Top, true};
    text.placement.angle = qicad::Angled::degrees(30.0);
    const auto polygons = text.polygons({fontDirectory}, false);
    REQUIRE_OK(polygons);
    REQUIRE(polygons->size() == 1u);
    CHECK(near((*polygons)[0].signedArea(), 1.4));

    text.placement.angle = qicad::Angled::degrees(0.0);
    const auto unturned = text.polygons({fontDirectory}, false);
    REQUIRE_OK(unturned);
    const double base = 20.0 + baselineBelow(2.0, VerticalJustification::Top);
    CHECK(near((*unturned)[0].boundingBox(), {8.9, base - 1.4}, {9.9, base}));
}

TEST_CASE("Text::polygons flattens curves within a thousandth of the font size") {
    auto text = testText("O", 2.0);
    text.justification = Justification{HorizontalJustification::Left, VerticalJustification::Top};
    const auto polygons = text.polygons({fontDirectory}, false);
    REQUIRE_OK(polygons);
    REQUIRE(polygons->size() == 2u);
    // The ring is centred 350 units across and up, at 2 mm per 1000 units.
    const Vector2d centre{10.7, 20.0 + baselineBelow(2.0, VerticalJustification::Top) - 0.7};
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
    auto unknown = testText("AB", 1.0);
    unknown.font.face = "No Such Font";
    const auto missing = unknown.polygons({fontDirectory}, false);
    REQUIRE(!missing);
    CHECK_EQ(missing.error().code, ErrorCode::FontNotFound);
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
    const Vector2d centre{10.7, 20.0 + baselineBelow(2.0, VerticalJustification::Top) - 0.7};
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
    text.placement.angle = qicad::Angled::degrees(30.0);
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
    auto unknown = testText("AB", 1.0);
    unknown.font.face = "No Such Font";
    const auto missing = unknown.brep({fontDirectory}, false);
    REQUIRE(!missing);
    CHECK_EQ(missing.error().code, ErrorCode::FontNotFound);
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

#if QICAD_TEST_FONTS

TEST_CASE("stroke font names are set in the default font") {
    Font stroke;
    stroke.height = 1.0;
    const auto noFace = stroke.measureText("AB", {}, false);
    REQUIRE_OK(noFace);
    CHECK(noFace->x() > 0.0);
    CHECK(noFace->y() > 0.0);

    // Default Font and the default font's own name, FontR4, are the same
    // face, as is KiCad Font when no KiCadFont is found.
    for (const char* face : {"", "Default Font", "FontR4", "KiCad Font"}) {
        stroke.face = face;
        const auto size = stroke.measureText("AB", {}, false);
        REQUIRE_OK(size);
        CHECK(*size == *noFace);
    }

    // FontR4 is proportional, as KiCad's stroke font is; Inductance, the
    // other font compiled in, is a different face, and fixed width.
    stroke.face.reset();
    CHECK(stroke.measureText("iiii", {}, false)->x() < stroke.measureText("WWWW", {}, false)->x());
    stroke.face = "Inductance";
    REQUIRE_OK(stroke.measureText("AB", {}, false));
    CHECK(stroke.measureText("AB", {}, false)->x() != noFace->x());
    CHECK(stroke.measureText("iiii", {}, false)->x() == stroke.measureText("WWWW", {}, false)->x());

    // Characters FontR4 lacks are taken from Inductance, not drawn missing.
    const auto inInductance = stroke.measureText("\u2014", {}, false);
    stroke.face.reset();
    const auto inDefault = stroke.measureText("\u2014", {}, false);
    REQUIRE_OK(inInductance);
    REQUIRE_OK(inDefault);
    CHECK(std::abs(inDefault->x() - inInductance->x()) < 1e-9);

    // It scales with the size and has every printable ASCII character.
    stroke.height = 2.0;
    CHECK(std::abs(stroke.measureText("AB", {}, false)->x() - 2.0 * noFace->x()) < 1e-9);
    std::string printable;
    for (char c = ' '; c <= '~'; ++c) {
        printable.push_back(c);
    }
    CHECK(stroke.measureText(printable, {}, false).has_value());

    Text text;
    text.text = "Ag";
    text.font = stroke;
    const auto outline = text.brep({}, false);
    REQUIRE_OK(outline);
    CHECK(outline->closed(1e-9));
    CHECK(outline->signedArea() > 0.0);
}

TEST_CASE("stroke font text has its face's cap height the size") {
    // FontR4's cap height is 720 of its 1000 units, read from the face: its
    // em is the size times 1000/720, so its digits, 686 units, advance
    // 0.686 * 1000/720 of the size.  The 720 is to the ink of the face's own
    // 80-unit stroke: an H's centre lines run from 40 to 680, so its ink is
    // 640/720 of the size and the thickness.
    Text text;
    text.font.height = 2.0;
    text.font.width = 2.0;
    text.font.thickness = 0.2;
    text.text = "00";
    const auto one = Font(text.font).measureText("0", {}, false);
    const auto two = Font(text.font).measureText("00", {}, false);
    REQUIRE_OK(one);
    REQUIRE_OK(two);
    CHECK(std::abs((two->x() - one->x()) - 2.0 * 0.686 * 1000.0 / 720.0) < 1e-9);
    text.text = "H";
    const auto ink = text.brep({}, false);
    REQUIRE_OK(ink);
    CHECK(std::abs(ink->boundingBox().size().y() - (2.0 * 640.0 / 720.0 + 0.2)) < 1e-6);

    // The width scales the em across alone.
    text.font.width = 1.0;
    const auto narrow = Font(text.font).measureText("00", {}, false);
    REQUIRE_OK(narrow);
    CHECK(std::abs(narrow->x() - two->x() / 2.0) < 1e-9);

    // Inductance's, by its own cap height, 737 units to the ink of its
    // 82-unit stroke: an H's centre lines run 655.36 of them.
    text.font.width = 2.0;
    text.font.face = "Inductance";
    const auto inductance = text.brep({}, false);
    REQUIRE_OK(inductance);
    CHECK(std::abs(inductance->boundingBox().size().y() - (2.0 * 655.36 / 737.0 + 0.2)) < 1e-6);
}

TEST_CASE("stroke font glyphs are drawn alike wherever they fall") {
    // A glyph's strokes are worked out once and moved to each place it is
    // drawn: twice over, well apart, it covers twice as much.
    Text one;
    one.text = "F";
    one.font.height = 1.0;
    Text two = one;
    two.text = "F    F";
    const auto single = one.brep({}, false);
    const auto pair = two.brep({}, false);
    REQUIRE_OK(single);
    REQUIRE_OK(pair);
    CHECK(pair->closed(1e-9));
    CHECK(pair->loops.size() == 2 * single->loops.size());
    CHECK(near(pair->signedArea(), 2 * single->signedArea()));
    const auto again = two.brep({}, false);
    REQUIRE_OK(again);
    CHECK(*again == *pair);
}

TEST_CASE("stroke font glyphs are stroked afresh for each size, width, mirroring and thickness") {
    // Strokes kept from drawing a glyph one way aren't taken for another:
    // each is drawn after the upright glyph, and shaped as it should be.
    Text text;
    text.text = "F";
    text.font.height = 1.0;
    text.justification = Justification{HorizontalJustification::Left, VerticalJustification::Top};
    const auto upright = text.brep({}, false);
    REQUIRE_OK(upright);
    const Box2d box = upright->boundingBox();
    const double width = box.end.x() - box.start.x();

    // Twice the size, with strokes twice as wide, covers four times as much.
    Text large = text;
    large.font.height = 2.0;
    const auto larger = large.brep({}, false);
    REQUIRE_OK(larger);
    CHECK(near(larger->signedArea(), 4 * upright->signedArea()));

    Text wide = text;
    wide.font.width = 2.0;
    const auto wider = wide.brep({}, false);
    REQUIRE_OK(wider);
    CHECK(wider->boundingBox().end.x() - wider->boundingBox().start.x() > 1.5 * width);

    // Mirrored, the glyph turns over about the text's position.
    Text mirror = text;
    mirror.justification->mirror = true;
    const auto mirrored = mirror.brep({}, false);
    REQUIRE_OK(mirrored);
    CHECK(near(mirrored->signedArea(), upright->signedArea()));
    CHECK(near(mirrored->boundingBox(), {-box.end.x(), box.start.y()}, {-box.start.x(), box.end.y()}));

    Text thick = text;
    thick.font.thickness = 0.2;
    const auto thicker = thick.brep({}, false);
    REQUIRE_OK(thicker);
    CHECK(thicker->signedArea() > 1.5 * upright->signedArea());
}

TEST_CASE("stroke font text is drawn alike on several threads at once") {
    // Glyphs never drawn before, at a thickness of their own, stroked on
    // several threads together, each keeping what the others work out.
    const auto draw = [] {
        Text text;
        text.text = "Thread safe 0123456789";
        text.font.height = 1.0;
        text.font.thickness = 0.0876543;
        return text.brep({}, false);
    };
    std::vector<BRep2d> drawn(8);
    {
        std::vector<std::thread> threads;
        for (std::size_t i = 0; i < drawn.size(); ++i) {
            threads.emplace_back([&, i] {
                if (auto shape = draw()) {
                    drawn[i] = std::move(*shape);
                }
            });
        }
        for (auto& thread : threads) {
            thread.join();
        }
    }
    const auto after = draw();
    REQUIRE_OK(after);
    CHECK(!after->loops.empty());
    for (const BRep2d& shape : drawn) {
        CHECK(shape == *after);
    }
}

TEST_CASE("KiCad Font is an installed KiCadFont when there is one") {
    // The test fonts include the regular test face renamed KiCadFont, whose
    // A and B advance 600 and 700 in a 1000-unit em: standing in for the stroke font, its em is the size.
    Font font;
    font.face = "KiCad Font";
    font.height = 1.0;
    const auto installed = font.measureText("AB", {fontDirectory}, false);
    REQUIRE_OK(installed);
    CHECK(std::abs(installed->x() - 1.3) < 1e-9);
    CHECK(std::abs(installed->y() - 1.0) < 1e-9);

    // Without it, KiCad Font is the default font, but the default font's
    // name never finds it.
    const auto fallback = font.measureText("AB", {}, false);
    REQUIRE_OK(fallback);
    CHECK(*fallback != *installed);
    font.face.reset();
    CHECK(*font.measureText("AB", {fontDirectory}, false) == *fallback);
}

#endif

TEST_CASE("measureText refuses missing sizes and invalid text") {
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
    text.font.height.reset();
    const auto box = text.measure({fontDirectory}, false);
    REQUIRE(!box);
    CHECK_EQ(box.error().code, ErrorCode::InvalidArgument);
}

TEST_CASE("Text::brep leaves the default font's open strokes open") {
    // Closing them would join each stroke's ends, leaving a hole inside.
    for (const char* string : {"1", "N", "G"}) {
        Text text{.text = string};
        text.font.height = 1.0;
        text.font.width = 1.0;
        const auto shape = text.brep({}, false);
        REQUIRE_OK(shape);
        REQUIRE(shape->loops.size() == 1);
        CHECK(shape->loops.front().signedArea() > 0.0);
    }
}

namespace {

    namespace svg = qicad::detail::svg;

    using Edge = BRep2d::Edge;

    bool isLine(const Edge& edge, Vector2d start, Vector2d end) {
        const auto* line = std::get_if<Line2d>(&edge);
        return line && (line->start - start).magnitude() < 1e-12 && (line->end - end).magnitude() < 1e-12;
    }

    /// An OpenType SVG table of one document covering glyphs `first` to `last`.
    std::vector<unsigned char> svgTable(const std::string& document, unsigned first, unsigned last) {
        std::vector<unsigned char> out;
        const auto put = [&](std::uint32_t value, int bytes) {
            for (int i = bytes - 1; i >= 0; --i) {
                out.push_back(static_cast<unsigned char>(value >> (8 * i)));
            }
        };
        put(0, 2);   // version
        put(10, 4);  // the document list follows the header
        put(0, 4);
        put(1, 2);
        put(first, 2);
        put(last, 2);
        put(14, 4);  // from the start of the list
        put(static_cast<std::uint32_t>(document.size()), 4);
        out.insert(out.end(), document.begin(), document.end());
        return out;
    }

}  // namespace

TEST_CASE("svg: path data") {
    // Absolute and relative lines, with implied commands and terse numbers.
    const auto lines = svg::parsePath("M1,2 L3 4 h2 v-1 l-1-1.5.0.5");
    REQUIRE(lines);
    REQUIRE(lines->size() == 1u);
    const auto& edges = lines->front().edges;
    REQUIRE(edges.size() == 5u);
    CHECK(isLine(edges[0], {1, 2}, {3, 4}));
    CHECK(isLine(edges[1], {3, 4}, {5, 4}));
    CHECK(isLine(edges[2], {5, 4}, {5, 3}));
    CHECK(isLine(edges[3], {5, 3}, {4, 1.5}));
    CHECK(isLine(edges[4], {4, 1.5}, {4, 2}));  // "-1.5.0.5" is -1.5, .0 and .5

    // A moveto's further pairs are lines; Z closes back to the start.
    const auto closed = svg::parsePath("m0 0 10 0 0 10z");
    REQUIRE(closed);
    REQUIRE(closed->front().edges.size() == 3u);
    CHECK(isLine(closed->front().edges[2], {10, 10}, {0, 0}));
    CHECK(closed->front().closed());

    // Curves: smooth cubics reflect the last control point, and quadratics
    // are raised to cubics.
    const auto curves = svg::parsePath("M0 0 C0 1 1 1 1 0 S2 -1 2 0 Q3 3 4 0");
    REQUIRE(curves);
    const auto& c = curves->front().edges;
    REQUIRE(c.size() == 3u);
    const auto& smooth = std::get<Bezier2d>(c[1]);
    CHECK((smooth.control1 - Vector2d{1, -1}).magnitude() < 1e-12);
    const auto& quadratic = std::get<Bezier2d>(c[2]);
    CHECK((quadratic.control1 - Vector2d{8.0 / 3.0, 2}).magnitude() < 1e-12);
    CHECK((quadratic.control2 - Vector2d{10.0 / 3.0, 2}).magnitude() < 1e-12);

    // Dots, subpaths, and what is not read.
    const auto dots = svg::parsePath("M1 1L1 1 M2 2Z M5 5");
    REQUIRE(dots);
    REQUIRE(dots->size() == 2u);
    CHECK(isLine(dots->at(0).edges.front(), {1, 1}, {1, 1}));
    CHECK(isLine(dots->at(1).edges.front(), {2, 2}, {2, 2}));
    CHECK(!svg::parsePath("M0 0 A1 1 0 0 1 2 0"));
    CHECK(!svg::parsePath("M0 0 L1"));
    CHECK(!svg::parsePath("0 0"));
}

TEST_CASE("svg: centre lines in an SVG table") {
    const std::string stroked =
        "<?xml version=\"1.0\"?><svg xmlns=\"http://www.w3.org/2000/svg\"><!-- glyph three -->"
        "<g id=\"glyph3\" fill=\"none\" stroke=\"black\" style=\"stroke-width: 20\"><path d=\"M0 0L0 -100\"/></g></svg>";
    const auto lines = svg::centreLines(svgTable(stroked, 3, 3), 3);
    REQUIRE(lines);
    CHECK(lines->width == 20.0);
    REQUIRE(lines->paths.size() == 1u);
    CHECK(isLine(lines->paths.front().edges.front(), {0, 0}, {0, 100}));  // y up
    CHECK(!svg::centreLines(svgTable(stroked, 3, 3), 4));
    CHECK(!svg::centreLines(svgTable(stroked, 2, 4), 2));  // no element is glyph2

    // Filled paths, transforms and mixed widths are not centre lines.
    CHECK(!svg::centreLines(svgTable("<svg><g id=\"glyph1\" stroke=\"black\"><path d=\"M0 0L1 1\"/></g></svg>", 1, 1), 1));
    CHECK(!svg::centreLines(
        svgTable("<svg><g id=\"glyph1\" fill=\"none\" stroke=\"black\" transform=\"scale(2)\"><path d=\"M0 0L1 1\"/></g></svg>", 1, 1), 1));
    CHECK(!svg::centreLines(svgTable("<svg><g id=\"glyph1\" fill=\"none\" stroke=\"black\"><path d=\"M0 0L1 1\"/>"
                                     "<path stroke-width=\"2\" d=\"M0 0L1 1\"/></g></svg>",
                                     1, 1),
                            1));
    CHECK(!svg::centreLines(svgTable("<svg><g id=\"glyph1\" fill=\"none\" stroke=\"black\"><circle r=\"1\"/></g></svg>", 1, 1), 1));
    CHECK(!svg::centreLines(std::vector<unsigned char>{0, 0, 0}, 1));
}

#if QICAD_TEST_FONTS

TEST_CASE("the default font's glyphs are stroked at the text's thickness") {
    Text text;
    text.text = "l!";
    text.font.height = 1.0;
    const auto natural = text.brep({}, false);
    REQUIRE_OK(natural);
    text.font.thickness = 0.1;
    const auto thin = text.brep({}, false);
    text.font.thickness = 0.3;
    const auto thick = text.brep({}, false);
    REQUIRE_OK(thin);
    REQUIRE_OK(thick);
    CHECK(thin->closed(1e-9));
    CHECK(thin->signedArea() > 0.0);
    CHECK(thick->signedArea() > thin->signedArea() * 2.0);
    // The design draws its strokes 0.08 of the em wide, 0.111 of the size
    // (its cap height, 720 units, being the size).
    CHECK(natural->signedArea() > thin->signedArea());
    CHECK(natural->signedArea() < thick->signedArea());

    // A stroke widens the glyphs but leaves the measured box alone.
    const auto box = text.measure({}, false);
    text.font.thickness = 0.1;
    REQUIRE_OK(box);
    CHECK(text.measure({}, false)->box == box->box);

    // Polygons are the same strokes, flattened.
    const auto polygons = text.polygons({}, false);
    REQUIRE_OK(polygons);
    double area = 0.0;
    for (const auto& polygon : *polygons) {
        area += polygon.signedArea();
    }
    CHECK(std::abs(area - thin->simplified().signedArea()) < 0.01 * thin->simplified().signedArea());
}

TEST_CASE("the default font strokes every printable character to a closed outline") {
    // Some glyphs' centre lines bend tighter than half the stroke, as where
    // the font closes a path with a hook, or draws a dot back and forth.
    // They're stroked at the font's own width and at a usual board text
    // thickness.  At that thickness the fast floating point these tests are
    // built with can leave a sliver of a piece, a little longer than the
    // unions' tolerance, unjoined, so it's closed within ten times that, as
    // the test of stroking text's speed takes it.
    struct Pen {
        std::optional<double> thickness;
        double gap;
    };
    for (const auto [thickness, gap] : {Pen{std::nullopt, 1e-9}, Pen{0.15, 1e-8}}) {
        for (char c = '!'; c <= '~'; ++c) {
            Text text;
            text.text = std::string(1, c);
            text.font.height = 1.0;
            text.font.thickness = thickness;
            const auto shape = text.brep({}, false);
            REQUIRE_OK(shape);
            if (!shape->closed(gap) || !(shape->signedArea() > 0.0)) {
                test::fail(__FILE__, __LINE__,
                           "the outline of " + text.text + (thickness ? " 0.15 thick" : " at the font's width") + " is not closed around a positive area");
            }
        }
    }
}

#endif

#if QICAD_TEST_FONTS

namespace {

    /// Text in the test face, its em 1 mm, hung from the origin by its top left.
    Text marked(const std::string& shown) {
        Text text;
        text.text = shown;
        text.font = testFont(1.0);
        text.justification = Justification{HorizontalJustification::Left, VerticalJustification::Top};
        return text;
    }

    /// The box of each outline glyph of `text`, in its own frame.
    std::vector<Box2d> glyphBoxes(const Text& text) {
        std::vector<Box2d> out;
        const auto glyphs = qicad::detail::textGlyphs(text, {fontDirectory}, false);
        REQUIRE_OK(glyphs);
        for (const auto& glyph : *glyphs) {
            const auto box = glyph.boundingBox();
            out.push_back({box.min(), box.max()});
        }
        return out;
    }

}  // namespace

TEST_CASE("markup: scripts are smaller, raised or lowered, in an outline face") {
    // The baseline is the size, 1 / 1.4, below the top; A's box is 0.05 to 0.55 across and 0.7 high, its advance 0.6.
    const double baseline = baselineBelow(1.0, VerticalJustification::Top);
    const auto plain = glyphBoxes(marked("A"));
    REQUIRE(plain.size() == 1u);
    CHECK(near(plain[0], {0.05, baseline - 0.7}, {0.55, baseline}));
    // A superscript A at 0.64 the size, from the pen at 0.6, its baseline 0.288 em up.
    const auto raised = glyphBoxes(marked("A^{A}"));
    REQUIRE(raised.size() == 2u);
    CHECK(near(raised[1], {0.6 + 0.05 * 0.64, baseline - 0.288 - 0.7 * 0.64}, {0.6 + 0.55 * 0.64, baseline - 0.288}));
    // Its advance shrinks too.
    CHECK(near(marked("A^{A}").measure({fontDirectory}, false)->box.size().x(), 0.6 + 0.6 * 0.64));
    // A subscript's baseline is 0.16 em down.
    const auto lowered = glyphBoxes(marked("A_{A}"));
    REQUIRE(lowered.size() == 2u);
    CHECK(near(lowered[1], {0.6 + 0.05 * 0.64, baseline + 0.16 - 0.7 * 0.64}, {0.6 + 0.55 * 0.64, baseline + 0.16}));
    // Nested, the size does not shrink again, and a subscript within a superscript is a subscript.
    const auto nested = glyphBoxes(marked("A^{A_{A}}"));
    REQUIRE(nested.size() == 3u);
    CHECK(near(nested[2], {0.6 + 0.6 * 0.64 + 0.05 * 0.64, baseline + 0.16 - 0.7 * 0.64}, {0.6 + 0.6 * 0.64 + 0.55 * 0.64, baseline + 0.16}));
}

TEST_CASE("markup: what is not a whole group is shown as it is") {
    for (const std::string shown : {"A^A", "A^{B", "A}B", "A~B", "_{A", "A{B}"}) {
        Text literal = marked(shown);
        literal.markup = false;
        const auto as = marked(shown).measure({fontDirectory}, false);
        const auto is = literal.measure({fontDirectory}, false);
        REQUIRE_OK(as);
        REQUIRE_OK(is);
        CHECK(near(as->box.size().x(), is->box.size().x()));
    }
    // But for a whole group, which is.
    CHECK(near(marked("~{AB}").measure({fontDirectory}, false)->box.size().x(), 1.3));
}

TEST_CASE("markup: an overbar is a round-ended stroke of the text's pen over its run") {
    // At a size of 1 / 1.4 mm, 1.23 times it above the baseline (the size down), a tenth of it in from each
    // end of AB (1.3 across), 0.1 mm wide with round ends.
    Text text = marked("~{AB}");
    text.font.thickness = 0.1;
    const auto shape = text.brep({fontDirectory}, false);
    REQUIRE_OK(shape);
    const double size = 1.0 / 1.4;
    const double baseline = baselineBelow(1.0, VerticalJustification::Top);
    const auto box = shape->boundingBox();
    CHECK(near(box.min().x(), 0.1 * size - 0.05));
    CHECK(near(box.max().x(), 1.3 - 0.1 * size + 0.05));
    CHECK(near(box.min().y(), baseline - 1.23 * size - 0.05));
    // It is not one of the outline glyphs.
    CHECK(glyphBoxes(text).size() == 2u);
    // Over the run alone.
    Text partly = marked("A~{B}");
    partly.font.thickness = 0.1;
    CHECK(near(partly.brep({fontDirectory}, false)->boundingBox().min().x(), 0.05));
    const auto bar = partly.brep({fontDirectory}, false)->boundingBox();
    CHECK(near(bar.min().y(), baseline - 1.23 * size - 0.05));
}

TEST_CASE("markup: the stroke font's scripts are 0.8 its size") {
    Text text;
    text.text = "A";
    text.font.height = 1.0;
    const double one = text.measure({}, false)->box.size().x();
    text.text = "A^{A}";
    CHECK(near(text.measure({}, false)->box.size().x(), one * 1.8));
    text.text = "A_{A}";
    CHECK(near(text.measure({}, false)->box.size().x(), one * 1.8));
}

#endif
