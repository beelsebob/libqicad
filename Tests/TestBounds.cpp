#include <cmath>
#include <filesystem>
#include <string>

#include "Detail/ImageResolution.hpp"

#include "KiCad/KiCad.hpp"
#include "TestFramework.hpp"

using kicad::Point2d;
using kicad::Vector2d;
using kicad::geometry::Angled;
using kicad::geometry::Box2d;
using kicad::geometry::RigidTransform;

namespace {

    // A 30 by 60 pixel greyscale PNG recording no resolution, so 300 pixels
    // per inch: 2.54 by 5.08 mm at scale 1.
    const std::string png = "iVBORw0KGgoAAAANSUhEUgAAAB4AAAA8CAAAAABUP1VDAAAAF0lEQVR4nGNgGAWjYBSMglEwCkYBOQAAB0QAARjup/oAAAAASUVORK5CYII=";

    bool near(double a, double b) {
        return std::abs(a - b) < 1e-9;
    }

    bool near(const Box2d& box, double x0, double y0, double x1, double y1) {
        return near(box.start.x(), x0) && near(box.start.y(), y0) && near(box.end.x(), x1) && near(box.end.y(), y1);
    }

    kicad::Stroke strokeOf(double width) {
        kicad::Stroke stroke;
        stroke.width = width;
        return stroke;
    }

}  // namespace

TEST_CASE("Board graphics bound their shape and half the stroke") {
    kicad::board::Graphic line;
    line.start = Point2d{4.0, 1.0};
    line.end = Point2d{0.0, 3.0};
    line.stroke = strokeOf(0.2);
    CHECK(near(line.boundingBox(), -0.1, 0.9, 4.1, 3.1));

    kicad::board::Graphic circle;
    circle.shape = kicad::board::GraphicShape::Circle;
    circle.center = Point2d{1.0, 1.0};
    circle.end = Point2d{4.0, 5.0};
    CHECK(near(circle.boundingBox(), -4.0, -4.0, 6.0, 6.0));
}

TEST_CASE("Arcs take in the axis extremes they pass") {
    // The upper half of the unit circle (y down), from (1,0) through (0,-1) to (-1,0).
    kicad::board::Graphic arc;
    arc.shape = kicad::board::GraphicShape::Arc;
    arc.start = Point2d{1.0, 0.0};
    arc.mid = Point2d{0.0, -1.0};
    arc.end = Point2d{-1.0, 0.0};
    CHECK(near(arc.boundingBox(), -1.0, -1.0, 1.0, 0.0));

    // The other way round, through (0,1).
    arc.mid = Point2d{0.0, 1.0};
    CHECK(near(arc.boundingBox(), -1.0, 0.0, 1.0, 1.0));

    // A quarter arc passes no extreme but its ends.
    kicad::board::TrackArc track{.start = {1.0, 0.0}, .mid = {std::sqrt(0.5), std::sqrt(0.5)}, .end = {0.0, 1.0}, .width = 0.0};
    CHECK(near(track.boundingBox(), 0.0, 0.0, 1.0, 1.0));
}

TEST_CASE("Bezier curves are bounded by their extremes, not their control points") {
    kicad::schematic::Graphic curve;
    curve.shape = kicad::schematic::Shape::Bezier;
    curve.points = {Point2d{0.0, 0.0}, Point2d{0.0, 4.0}, Point2d{4.0, 4.0}, Point2d{4.0, 0.0}};
    CHECK(near(curve.boundingBox(), 0.0, 0.0, 4.0, 3.0));
}

TEST_CASE("Ellipses are bounded by their turned radii") {
    kicad::schematic::Graphic ellipse;
    ellipse.shape = kicad::schematic::Shape::Ellipse;
    ellipse.center = Point2d{0.0, 0.0};
    ellipse.majorRadius = 3.0;
    ellipse.minorRadius = 1.0;
    ellipse.rotationAngle = Angled::degrees(90.0);
    CHECK(near(ellipse.boundingBox(), -1.0, -3.0, 1.0, 3.0));
}

TEST_CASE("Elliptical arcs are bounded by the parametric sweep") {
    kicad::board::Graphic arc;
    arc.shape = kicad::board::GraphicShape::EllipseArc;
    arc.center = Point2d{0.0, 0.0};
    arc.majorRadius = 2.0;
    arc.minorRadius = 1.0;
    arc.rotationAngle = Angled::degrees(0.0);
    // From the major axis to the minor axis: the quarter (2,0) to (0,1).
    arc.startAngle = Angled::degrees(0.0);
    arc.endAngle = Angled::degrees(90.0);
    CHECK(near(arc.boundingBox(), 0.0, 0.0, 2.0, 1.0));

    // 270 through 90, wrapping: the right half.
    arc.startAngle = Angled::degrees(270.0);
    CHECK(near(arc.boundingBox(), 0.0, -1.0, 2.0, 1.0));

    // 0 through 360 is the whole ellipse, here turned a quarter.
    arc.startAngle = Angled::degrees(0.0);
    arc.endAngle = Angled::degrees(360.0);
    arc.rotationAngle = Angled::degrees(90.0);
    CHECK(near(arc.boundingBox(), -1.0, -2.0, 1.0, 2.0));

    // Turned 45 degrees, the quarter from (sqrt2, sqrt2) to (-sqrt.5, sqrt.5) passes the bottom.
    arc.rotationAngle = Angled::degrees(45.0);
    arc.endAngle = Angled::degrees(90.0);
    const Box2d box = arc.boundingBox();
    CHECK(near(box.start.x(), -std::sqrt(0.5)));
    CHECK(near(box.end.x(), std::sqrt(2.0)));
    CHECK(near(box.end.y(), std::sqrt(2.5)));
}

TEST_CASE("Images are centred on their position at their resolution") {
    kicad::board::Image image;
    image.at = Point2d{10.0, 10.0};
    image.scale = 0.5;
    image.data = {png.substr(0, 40), png.substr(40)};
    const auto box = image.boundingBox();
    REQUIRE_OK(box);
    CHECK(near(*box, 9.365, 8.73, 10.635, 11.27));

    kicad::schematic::Image placed;
    placed.data = {png};
    const auto placedBox = placed.boundingBox();
    REQUIRE_OK(placedBox);
    CHECK(near(*placedBox, -1.27, -2.54, 1.27, 2.54));

    placed.data = {"not base64!"};
    CHECK(!placed.boundingBox());
    placed.data = {"AAAA"};
    CHECK(!placed.boundingBox());

    kicad::worksheet::GeometryItem bitmap;
    bitmap.anchor = kicad::worksheet::Anchor::LeftTop;
    const auto bytes = kicad::detail::decodeBase64(png);
    REQUIRE(bytes.has_value());
    bitmap.geometry = kicad::Bitmap{.position = Vector2d{10.0, 10.0}, .scale = 1.0, .data = {bytes->begin(), bytes->end()}};
    const auto bitmapBox = bitmap.boundingBox(kicad::worksheet::Setup{}, {297.0, 210.0});
    REQUIRE_OK(bitmapBox);
    CHECK(near(*bitmapBox, 18.73, 17.46, 21.27, 22.54));
}

TEST_CASE("Tracks, vias, targets and zones") {
    kicad::board::Segment segment{.start = {0.0, 0.0}, .end = {10.0, 0.0}, .width = 1.0};
    CHECK(near(segment.boundingBox(), -0.5, -0.5, 10.5, 0.5));

    kicad::board::Via via;
    via.at = {2.0, 2.0};
    via.size = 0.8;
    CHECK(near(via.boundingBox(), 1.6, 1.6, 2.4, 2.4));

    kicad::board::Target target;
    target.at = Point2d{0.0, 0.0};
    target.size = 2.0;
    target.width = 0.2;
    CHECK(near(target.boundingBox(), -1.1, -1.1, 1.1, 1.1));

    kicad::board::Zone zone;
    zone.polygons.push_back({.points = {Point2d{1.0, 1.0}, Point2d{5.0, 2.0}, Point2d{3.0, 7.0}}});
    CHECK(near(zone.boundingBox(), 1.0, 1.0, 5.0, 7.0));
}

TEST_CASE("Pads are bounded as placed") {
    kicad::board::Pad pad;
    pad.size = Vector2d{2.0, 1.0};
    pad.at = RigidTransform{{10.0, 10.0}, Angled::degrees(90.0)};
    CHECK(near(pad.boundingBox(), 9.5, 9.0, 10.5, 11.0));

    pad.shape = kicad::board::PadShape::Trapezoid;
    pad.at = RigidTransform{{0.0, 0.0}, std::nullopt};
    pad.rectangleDelta = Point2d{0.0, 0.4};
    CHECK(near(pad.boundingBox(), -1.0, -0.7, 1.0, 0.7));
}

TEST_CASE("Footprint instances bound their contents moved by the transform") {
    kicad::board::Pad pad;
    pad.size = Vector2d{2.0, 1.0};
    pad.at = RigidTransform{{3.0, 0.0}, std::nullopt};
    kicad::board::FootprintInstance instance;
    instance.footprint.setItems({pad});
    instance.transform = kicad::board::FootprintTransform{.translate = {100.0, 50.0}, .rotate = Angled::degrees(90.0)};
    const auto box = instance.boundingBox({}, false);
    REQUIRE_OK(box);
    CHECK(near(*box, 99.5, 52.0, 100.5, 54.0));

    kicad::board::FootprintInstance empty;
    empty.transform = kicad::board::FootprintTransform{.translate = {1.0, 2.0}};
    const auto emptyBox = empty.boundingBox({}, false);
    REQUIRE_OK(emptyBox);
    CHECK(near(*emptyBox, 1.0, 2.0, 1.0, 2.0));
}

TEST_CASE("Board text boxes and tables bound their frames") {
    kicad::board::TextBoxItem box;
    box.text.placement.position = {5.0, 5.0};
    box.end = Point2d{1.0, 2.0};
    CHECK(near(box.boundingBox(), 1.0, 2.0, 5.0, 5.0));
    box.stroke = strokeOf(0.2);
    CHECK(near(box.boundingBox(), 0.9, 1.9, 5.1, 5.1));
    box.border = false;
    CHECK(near(box.boundingBox(), 1.0, 2.0, 5.0, 5.0));

    kicad::board::Table table;
    CHECK(near(table.boundingBox(), 0.0, 0.0, 0.0, 0.0));
    kicad::board::TableCell cell;
    cell.text.placement.position = {0.0, 0.0};
    cell.end = Point2d{2.0, 1.0};
    table.cells.push_back(cell);
    cell.text.placement.position = {2.0, 0.0};
    cell.end = Point2d{5.0, 1.0};
    table.cells.push_back(cell);
    CHECK(near(table.boundingBox(), 0.0, 0.0, 5.0, 1.0));
    table.border = kicad::TableBorder{.external = true, .stroke = strokeOf(0.4)};
    CHECK(near(table.boundingBox(), -0.2, -0.2, 5.2, 1.2));
    table.border->external = false;
    CHECK(near(table.boundingBox(), 0.0, 0.0, 5.0, 1.0));
}

TEST_CASE("Schematic boxes, sheets and connectivity") {
    kicad::schematic::TextBoxItem box;
    box.text.placement = RigidTransform{{10.0, 10.0}, Angled::degrees(90.0)};
    box.size = {4.0, 2.0};
    CHECK(near(box.boundingBox(), 8.0, 10.0, 10.0, 14.0));
    box.stroke = strokeOf(0.2);
    CHECK(near(box.boundingBox(), 7.9, 9.9, 10.1, 14.1));

    kicad::schematic::Sheet sheet;
    sheet.at.position = {1.0, 1.0};
    sheet.size = {10.0, 5.0};
    CHECK(near(sheet.boundingBox(), 1.0, 1.0, 11.0, 6.0));

    kicad::schematic::Wire wire;
    wire.points = {Point2d{0.0, 0.0}, Point2d{5.0, 0.0}};
    CHECK(near(wire.boundingBox(), 0.0, 0.0, 5.0, 0.0));

    kicad::schematic::Junction junction;
    junction.at.position = {1.0, 1.0};
    junction.diameter = 1.0;
    CHECK(near(junction.boundingBox(), 0.5, 0.5, 1.5, 1.5));

    kicad::schematic::BusEntry entry;
    entry.at.position = {5.0, 5.0};
    entry.size = Point2d{2.54, -2.54};
    CHECK(near(entry.boundingBox(), 5.0, 2.46, 7.54, 5.0));
}

TEST_CASE("Worksheet geometry resolves anchors and drawn repeats") {
    kicad::worksheet::Setup setup;  // 10 mm margins
    const Vector2d page{297.0, 210.0};

    kicad::worksheet::GeometryItem rect;
    rect.geometry = kicad::Rectangle{.box = {{0.0, 0.0}, {50.0, 20.0}}, .lineWidth = 0.0};
    // Both corners from the bottom-right: (287,200) and (237,180).
    const auto rectBox = rect.boundingBox(setup, page);
    REQUIRE_OK(rectBox);
    CHECK(near(*rectBox, 237.0, 180.0, 287.0, 200.0));

    kicad::worksheet::GeometryItem line;
    line.anchor = kicad::worksheet::Anchor::LeftTop;
    line.endAnchor = kicad::worksheet::Anchor::LeftTop;
    line.geometry = kicad::Line{.line = {{0.0, 0.0}, {10.0, 0.0}}, .lineWidth = 0.0};
    line.repeat = 3;
    line.incrementY = 100.0;
    // Copies at y 10 and 110; the third (210) is off the usable page.
    const auto lineBox = line.boundingBox(setup, page);
    REQUIRE_OK(lineBox);
    CHECK(near(*lineBox, 10.0, 10.0, 20.0, 110.0));
}

#if KICAD_RW_TEST_FONTS

TEST_CASE("Text items measure their text") {
    const std::filesystem::path fonts = std::filesystem::path(KICAD_RW_TEST_DATA_DIR) / "fonts";
    kicad::schematic::TextItem label;
    label.text.text = "AB";
    label.text.placement.position = {10.0, 20.0};
    label.text.font.face = "KiCad RW Test";
    label.text.font.height = 2.0;
    const auto box = label.boundingBox({fonts}, false);
    REQUIRE_OK(box);
    CHECK(near(*box, 8.7, 19.0, 11.3, 21.0));

    // Worksheet text takes the setup size and left justification.
    kicad::worksheet::TextItem title;
    title.text.text = "AB";
    title.text.font.face = "KiCad RW Test";
    title.anchor = kicad::worksheet::Anchor::LeftTop;
    kicad::worksheet::Setup setup;
    setup.textSize = {2.0, 2.0};
    const auto titleBox = title.boundingBox(setup, {297.0, 210.0}, {fonts}, false);
    REQUIRE_OK(titleBox);
    CHECK(near(*titleBox, 10.0, 9.0, 12.6, 11.0));
}

TEST_CASE("Text items outline their text") {
    const std::filesystem::path fonts = std::filesystem::path(KICAD_RW_TEST_DATA_DIR) / "fonts";
    kicad::Text text;
    text.text = "A";
    text.font.face = "KiCad RW Test";
    text.font.height = 2.0;
    text.justification = kicad::Justification{kicad::HorizontalJustification::Left, kicad::VerticalJustification::Top};

    kicad::board::TextItem label;
    label.text = text;
    label.text.placement.position = {10.0, 20.0};
    const auto labelOutline = label.polygons({fonts}, false);
    REQUIRE_OK(labelOutline);
    REQUIRE(labelOutline->size() == 1u);
    // A's box runs 0.1 to 1.1 across and is 1.4 high on a baseline 1.6 below the top.
    CHECK(near((*labelOutline)[0].boundingBox(), 10.1, 20.2, 11.1, 21.6));

    // A schematic box sets the text inside its margins, turned with it.
    kicad::schematic::TextBoxItem schematicBox;
    schematicBox.text = text;
    schematicBox.text.placement = RigidTransform{{10.0, 20.0}, Angled::degrees(90.0)};
    schematicBox.size = {10.0, 5.0};
    schematicBox.margins = kicad::Margins{1.0, 0.5, 1.0, 0.5};
    const auto schematicOutline = schematicBox.polygons({fonts}, false);
    REQUIRE_OK(schematicOutline);
    REQUIRE(schematicOutline->size() == 1u);
    // The same text placed by hand at the inset corner, (1, 0.5) in the box's axes.
    kicad::Text inset = schematicBox.text;
    inset.placement.position = kicad::geometry::transformPoint(schematicBox.text.placement.matrix(), Point2d{1.0, 0.5});
    const auto insetOutline = inset.polygons({fonts}, false);
    REQUIRE_OK(insetOutline);
    CHECK((*schematicOutline)[0] == (*insetOutline)[0]);

    // A board box justified bottom-right sets the text in that corner.
    kicad::board::TextBoxItem boardBox;
    boardBox.text = text;
    boardBox.text.justification = kicad::Justification{kicad::HorizontalJustification::Right, kicad::VerticalJustification::Bottom};
    boardBox.text.placement.position = {0.0, 0.0};
    boardBox.end = Point2d{10.0, 5.0};
    const auto boardOutline = boardBox.polygons({fonts}, false);
    REQUIRE_OK(boardOutline);
    REQUIRE(boardOutline->size() == 1u);
    // The descender (0.4) sits above the bottom; A ends 0.1 short of its 1.2 advance.
    CHECK(near((*boardOutline)[0].boundingBox(), 8.9, 3.2, 9.9, 4.6));

    // Worksheet text outlines each drawn copy.
    kicad::worksheet::TextItem title;
    title.text.text = "A";
    title.text.font.face = "KiCad RW Test";
    title.anchor = kicad::worksheet::Anchor::LeftTop;
    title.repeat = 2;
    title.incrementX = 5.0;
    kicad::worksheet::Setup setup;
    setup.textSize = {2.0, 2.0};
    const auto titleOutline = title.polygons(setup, {297.0, 210.0}, {fonts}, false);
    REQUIRE_OK(titleOutline);
    CHECK(titleOutline->size() == 2u);
}

#endif
