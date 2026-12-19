/// @file
/// The bounding boxes of items, and what a point hits.
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>

#include "Detail/ImageResolution.hpp"
#include "Detail/Shapes.hpp"

#include "QiCad/Board.hpp"
#include "QiCad/Board/DimensionItem.hpp"
#include "QiCad/Board/BarcodeItem.hpp"
#include "QiCad/Board/DrillItems.hpp"
#include "QiCad/Board/Footprint.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Board/GridItem.hpp"
#include "QiCad/Board/ImageItem.hpp"
#include "QiCad/Board/PadItem.hpp"
#include "QiCad/Board/ShapeItem.hpp"
#include "QiCad/Board/TableItem.hpp"
#include "QiCad/Board/TargetItem.hpp"
#include "QiCad/Board/TextItem.hpp"
#include "QiCad/Board/TrackItems.hpp"
#include "QiCad/Board/ZoneItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Geometry/Angle.hpp"
#include "QiCad/Geometry/Bezier.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/Circle.hpp"
#include "QiCad/Geometry/Ellipse.hpp"
#include "QiCad/Geometry/EllipseArc.hpp"
#include "QiCad/Geometry/RigidTransform.hpp"
#include "QiCad/Geometry/SimilarityTransform.hpp"
#include "QiCad/Geometry/RoundBox.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "QiCad/Item.hpp"
#include "QiCad/Schematic/ConnectivityItems.hpp"
#include "QiCad/Schematic/ImageItem.hpp"
#include "QiCad/Schematic/ShapeItem.hpp"
#include "QiCad/Schematic/SheetItem.hpp"
#include "QiCad/Schematic/TableItem.hpp"
#include "QiCad/Schematic/TextItem.hpp"
#include "QiCad/Worksheet/Coordinate.hpp"
#include "QiCad/Worksheet/GeometryItem.hpp"
#include "QiCad/Worksheet/Setup.hpp"
#include "QiCad/Worksheet/TextItem.hpp"
#include "TestFramework.hpp"

using qicad::Point2d;
using qicad::Vector2d;
using qicad::geo::Angled;
using qicad::geo::Box2d;
using qicad::geo::RigidTransform;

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

    bool near(const qicad::Result<Box2d>& box, double x0, double y0, double x1, double y1) {
        return box && near(*box, x0, y0, x1, y1);
    }

    const qicad::Environment environment;

    qicad::Stroke strokeOf(double width) {
        qicad::Stroke stroke;
        stroke.width = width;
        return stroke;
    }

}  // namespace

TEST_CASE("Board graphics bound their shape and half the stroke") {
    qicad::board::ShapeItem line;
    line.shape = qicad::geo::Line2d{{4.0, 1.0}, {0.0, 3.0}};
    line.stroke = strokeOf(0.2);
    CHECK(near(line.boundingBox(environment), -0.1, 0.9, 4.1, 3.1));

    qicad::board::ShapeItem circle;
    circle.shape = qicad::geo::Circle2d{{1.0, 1.0}, 5.0};
    CHECK(near(circle.boundingBox(environment), -4.0, -4.0, 6.0, 6.0));
}

TEST_CASE("Arcs take in the axis extremes they pass") {
    // The upper half of the unit circle (y down), from (1,0) through (0,-1) to (-1,0).
    qicad::board::ShapeItem arc;
    arc.shape = *qicad::detail::arcThrough({1.0, 0.0}, {0.0, -1.0}, {-1.0, 0.0});
    CHECK(near(arc.boundingBox(environment), -1.0, -1.0, 1.0, 0.0));

    // The other way round, through (0,1).
    arc.shape = *qicad::detail::arcThrough({1.0, 0.0}, {0.0, 1.0}, {-1.0, 0.0});
    CHECK(near(arc.boundingBox(environment), -1.0, 0.0, 1.0, 1.0));

    // A quarter arc passes no extreme but its ends.
    const Point2d mid{std::sqrt(0.5), std::sqrt(0.5)};
    qicad::board::TrackArcItem track(RigidTransform{mid}, *qicad::detail::arcThrough(Point2d{1.0, 0.0} - mid, Point2d{}, Point2d{0.0, 1.0} - mid));
    track.width = 0.0;
    CHECK(near(track.boundingBox(environment), 0.0, 0.0, 1.0, 1.0));
}

TEST_CASE("Bezier curves are bounded by their extremes, not their control points") {
    qicad::schematic::ShapeItem curve;
    curve.shape = qicad::geo::Bezier2d{{0.0, 0.0}, {0.0, 4.0}, {4.0, 4.0}, {4.0, 0.0}};
    CHECK(near(curve.boundingBox(environment), 0.0, 0.0, 4.0, 3.0));
}

TEST_CASE("Ellipses are bounded by their turned radii") {
    qicad::schematic::ShapeItem ellipse;
    ellipse.shape = qicad::geo::Ellipse2d{{0.0, 0.0}, {3.0, 1.0}, Angled::degrees(90.0)};
    CHECK(near(ellipse.boundingBox(environment), -1.0, -3.0, 1.0, 3.0));
}

TEST_CASE("Elliptical arcs are bounded by the parametric sweep") {
    qicad::board::ShapeItem arc;
    const auto ellipseArc = [](double rotation, double start, double sweep) {
        return qicad::geo::EllipseArc2d{{0.0, 0.0}, {2.0, 1.0}, Angled::degrees(rotation), Angled::degrees(start), Angled::degrees(sweep)};
    };
    // From the major axis to the minor axis: the quarter (2,0) to (0,1).
    arc.shape = ellipseArc(0.0, 0.0, 90.0);
    CHECK(near(arc.boundingBox(environment), 0.0, 0.0, 2.0, 1.0));

    // 270 through 90, wrapping: the right half.
    arc.shape = ellipseArc(0.0, 270.0, 180.0);
    CHECK(near(arc.boundingBox(environment), 0.0, -1.0, 2.0, 1.0));

    // 0 through 360 is the whole ellipse, here turned a quarter.
    arc.shape = ellipseArc(90.0, 0.0, 360.0);
    CHECK(near(arc.boundingBox(environment), -1.0, -2.0, 1.0, 2.0));

    // Turned 45 degrees, the quarter from (sqrt2, sqrt2) to (-sqrt.5, sqrt.5) passes the bottom.
    arc.shape = ellipseArc(45.0, 0.0, 90.0);
    const Box2d box = arc.boundingBox(environment).value();
    CHECK(near(box.start.x(), -std::sqrt(0.5)));
    CHECK(near(box.end.x(), std::sqrt(2.0)));
    CHECK(near(box.end.y(), std::sqrt(2.5)));
}

TEST_CASE("Images are centred on their position at their resolution") {
    qicad::board::ImageItem image(RigidTransform{{10.0, 10.0}});
    image.scale = 0.5;
    image.data = {png.substr(0, 40), png.substr(40)};
    const auto box = image.boundingBox(environment);
    REQUIRE_OK(box);
    CHECK(near(*box, 9.365, 8.73, 10.635, 11.27));

    qicad::schematic::ImageItem placed;
    placed.data = {png};
    const auto placedBox = placed.boundingBox(environment);
    REQUIRE_OK(placedBox);
    CHECK(near(*placedBox, -1.27, -2.54, 1.27, 2.54));

    placed.data = {"not base64!"};
    CHECK(!placed.boundingBox(environment));
    placed.data = {"AAAA"};
    CHECK(!placed.boundingBox(environment));

    qicad::worksheet::GeometryItem bitmap;
    bitmap.anchor = qicad::worksheet::Anchor::LeftTop;
    const auto bytes = qicad::detail::decodeBase64(png);
    REQUIRE(bytes.has_value());
    bitmap.geometry = qicad::Bitmap{.position = Vector2d{10.0, 10.0}, .scale = 1.0, .data = {bytes->begin(), bytes->end()}};
    const auto bitmapBox = bitmap.boundingBox(qicad::worksheet::Setup{}, {297.0, 210.0});
    REQUIRE_OK(bitmapBox);
    CHECK(near(*bitmapBox, 18.73, 17.46, 21.27, 22.54));
}

TEST_CASE("Tracks, vias, targets and zones") {
    qicad::board::SegmentItem segment;
    segment.end = {10.0, 0.0};
    segment.width = 1.0;
    CHECK(near(segment.boundingBox(environment), -0.5, -0.5, 10.5, 0.5));

    qicad::board::ViaItem via(RigidTransform{{2.0, 2.0}});
    via.size = 0.8;
    CHECK(near(via.boundingBox(environment), 1.6, 1.6, 2.4, 2.4));

    qicad::board::TargetItem target;
    target.size = 2.0;
    target.width = 0.2;
    CHECK(near(target.boundingBox(environment), -1.1, -1.1, 1.1, 1.1));

    qicad::board::ZoneItem zone;
    zone.polygons.push_back({.shape = {{{{qicad::geo::Line2d{{1.0, 1.0}, {5.0, 2.0}}, qicad::geo::Line2d{{5.0, 2.0}, {3.0, 7.0}}}}}}});
    CHECK(near(zone.boundingBox(environment), 1.0, 1.0, 5.0, 7.0));
}

TEST_CASE("Pads are bounded as placed") {
    qicad::board::PadItem pad;
    pad.size = Vector2d{2.0, 1.0};
    pad.setPosition(RigidTransform{{10.0, 10.0}, Angled::degrees(90.0)});
    CHECK(near(pad.boundingBox(environment), 9.5, 9.0, 10.5, 11.0));

    pad.shape = qicad::board::PadShape::Trapezoid;
    pad.setPosition(RigidTransform{{0.0, 0.0}});
    pad.rectangleDelta = Point2d{0.0, 0.4};
    CHECK(near(pad.boundingBox(environment), -1.2, -0.5, 1.2, 0.5));

    pad.shape = qicad::board::PadShape::Circle;
    CHECK(near(pad.boundingBox(environment), -1.0, -1.0, 1.0, 1.0));
}

TEST_CASE("Pad bounding boxes cover every point the pad is hit at") {
    qicad::board::PadItem pad;
    pad.size = Vector2d{2.0, 1.0};
    pad.padstack = qicad::board::Padstack{};

    qicad::board::PadstackLayer offset;
    offset.offset = Point2d{5.0, 0.0};
    pad.padstack->layers = {offset};
    CHECK(pad.hitTest(environment, {5.9, 0.4, 1.0}));
    CHECK(near(pad.boundingBox(environment), -1.0, -0.5, 6.0, 0.5));

    qicad::board::PadstackLayer trapezoid;
    trapezoid.shape = qicad::board::PadShape::Trapezoid;
    trapezoid.rectangleDelta = Point2d{0.0, 1.0};
    pad.padstack->layers = {trapezoid};
    CHECK(pad.hitTest(environment, {1.4, -0.45, 1.0}));
    CHECK(near(pad.boundingBox(environment), -1.5, -0.5, 1.5, 0.5));
}

TEST_CASE("Footprint instances bound their contents moved by the transform") {
    qicad::board::PadItem pad;
    pad.size = Vector2d{2.0, 1.0};
    pad.setPosition(RigidTransform{{3.0, 0.0}});
    qicad::board::FootprintInstanceItem instance;
    instance.footprint.items = {pad};
    instance.setTransform(qicad::geo::SimilarityTransform{{100.0, 50.0}, Angled::degrees(90.0)});
    const auto box = instance.boundingBox(qicad::Environment{.useSystemFonts = false});
    REQUIRE_OK(box);
    CHECK(near(*box, 99.5, 46.0, 100.5, 48.0));

    qicad::board::FootprintInstanceItem empty;
    empty.setTransform(qicad::geo::SimilarityTransform{{1.0, 2.0}});
    const auto emptyBox = empty.boundingBox(qicad::Environment{.useSystemFonts = false});
    REQUIRE_OK(emptyBox);
    CHECK(near(*emptyBox, 1.0, 2.0, 1.0, 2.0));
}

TEST_CASE("Board text boxes and tables bound their frames") {
    qicad::board::TextBoxItem box;
    box.setPosition(RigidTransform{{5.0, 5.0}});
    box.end = Point2d{1.0, 2.0};
    CHECK(near(box.boundingBox(environment), 1.0, 2.0, 5.0, 5.0));
    box.stroke = strokeOf(0.2);
    CHECK(near(box.boundingBox(environment), 0.9, 1.9, 5.1, 5.1));
    box.border = false;
    CHECK(near(box.boundingBox(environment), 1.0, 2.0, 5.0, 5.0));

    qicad::board::TableItem table;
    CHECK(near(table.boundingBox(environment), 0.0, 0.0, 0.0, 0.0));
    qicad::board::TableCell cell;
    cell.setPosition(RigidTransform{{0.0, 0.0}});
    cell.end = Point2d{2.0, 1.0};
    table.cells.push_back(cell);
    cell.setPosition(RigidTransform{{2.0, 0.0}});
    cell.end = Point2d{5.0, 1.0};
    table.cells.push_back(cell);
    CHECK(near(table.boundingBox(environment), 0.0, 0.0, 5.0, 1.0));
    table.border = qicad::TableBorder{.external = true, .stroke = strokeOf(0.4)};
    CHECK(near(table.boundingBox(environment), -0.2, -0.2, 5.2, 1.2));
    table.border->external = false;
    CHECK(near(table.boundingBox(environment), 0.0, 0.0, 5.0, 1.0));
}

TEST_CASE("Schematic boxes, sheets and connectivity") {
    qicad::schematic::TextBoxItem box;
    box.setPosition(RigidTransform{{10.0, 10.0}, Angled::degrees(90.0)});
    box.size = {4.0, 2.0};
    CHECK(near(box.boundingBox(environment), 10.0, 6.0, 12.0, 10.0));
    box.stroke = strokeOf(0.2);
    CHECK(near(box.boundingBox(environment), 9.9, 5.9, 12.1, 10.1));

    qicad::schematic::SheetItem sheet;
    sheet.setPosition(RigidTransform{{1.0, 1.0}});
    sheet.size = {10.0, 5.0};
    CHECK(near(sheet.boundingBox(environment), 1.0, 1.0, 11.0, 6.0));

    qicad::schematic::WireItem wire;
    wire.points = {Point2d{0.0, 0.0}, Point2d{5.0, 0.0}};
    CHECK(near(wire.boundingBox(environment), 0.0, 0.0, 5.0, 0.0));

    qicad::schematic::JunctionItem junction;
    junction.setPosition(RigidTransform{{1.0, 1.0}});
    junction.diameter = 1.0;
    CHECK(near(junction.boundingBox(environment), 0.5, 0.5, 1.5, 1.5));

    qicad::schematic::BusEntryItem entry;
    entry.setPosition(RigidTransform{{5.0, 5.0}});
    entry.size = Point2d{2.54, -2.54};
    CHECK(near(entry.boundingBox(environment), 5.0, 2.46, 7.54, 5.0));
}

TEST_CASE("Worksheet geometry resolves anchors and drawn repeats") {
    qicad::worksheet::Setup setup;  // 10 mm margins
    const Vector2d page{297.0, 210.0};

    qicad::worksheet::GeometryItem rect;
    rect.geometry = qicad::Rectangle{.box = {{0.0, 0.0}, {50.0, 20.0}}, .lineWidth = 0.0};
    // Both corners from the bottom-right: (287,200) and (237,180).
    const auto rectBox = rect.boundingBox(setup, page);
    REQUIRE_OK(rectBox);
    CHECK(near(*rectBox, 237.0, 180.0, 287.0, 200.0));

    qicad::worksheet::GeometryItem line;
    line.anchor = qicad::worksheet::Anchor::LeftTop;
    line.endAnchor = qicad::worksheet::Anchor::LeftTop;
    line.geometry = qicad::Line{.line = {{0.0, 0.0}, {10.0, 0.0}}, .lineWidth = 0.0};
    line.repeat = 3;
    line.incrementY = 100.0;
    // Copies at y 10 and 110; the third (210) is off the usable page.
    const auto lineBox = line.boundingBox(setup, page);
    REQUIRE_OK(lineBox);
    CHECK(near(*lineBox, 10.0, 10.0, 20.0, 110.0));
}

#if QICAD_TEST_FONTS

TEST_CASE("Text items measure their text") {
    const std::filesystem::path fonts = std::filesystem::path(QICAD_TEST_DATA_DIR) / "fonts";
    qicad::schematic::TextItem label;
    label.text.text = "AB";
    label.setPosition(RigidTransform{{10.0, 20.0}});
    label.text.font.face = "QiCad Test";
    label.text.font.height = 2.0 / 1.4;  // an em of 2 mm, as the test face is reckoned
    const auto box = label.boundingBox(qicad::Environment{{fonts}, false});
    REQUIRE_OK(box);
    // Centred, the baseline is the size less half of 1.17 times it (in whole nanometres) below the
    // position, and the box runs from the ascender (1.6) over it to the descender (0.4) under it.
    const auto size = static_cast<std::int64_t>(std::llround(2.0 / 1.4 * 1e6));
    const double centred = static_cast<double>(size - static_cast<std::int64_t>(1.17 * static_cast<double>(size)) / 2) / 1e6;
    const double top = 20.0 + centred - 1.6;
    CHECK(near(*box, 8.7, top, 11.3, top + 2.0));

    // Worksheet text takes the setup size and left justification.
    qicad::worksheet::TextItem title;
    title.text.text = "AB";
    title.text.font.face = "QiCad Test";
    title.anchor = qicad::worksheet::Anchor::LeftTop;
    qicad::worksheet::Setup setup;
    setup.textSize = {2.0 / 1.4, 2.0 / 1.4};
    const auto titleBox = title.boundingBox(setup, {297.0, 210.0}, {fonts}, false);
    REQUIRE_OK(titleBox);
    const double titleTop = 10.0 + centred - 1.6;
    CHECK(near(*titleBox, 10.0, titleTop, 12.6, titleTop + 2.0));
}

TEST_CASE("Text items outline their text") {
    const std::filesystem::path fonts = std::filesystem::path(QICAD_TEST_DATA_DIR) / "fonts";
    qicad::Text text;
    text.text = "A";
    text.font.face = "QiCad Test";
    text.font.height = 2.0 / 1.4;  // an em of 2 mm, as the test face is reckoned
    text.justification = qicad::Justification{qicad::HorizontalJustification::Left, qicad::VerticalJustification::Top};

    qicad::board::TextItem label;
    label.text = text;
    label.setPosition(RigidTransform{{10.0, 20.0}});
    const auto labelOutline = label.polygons(qicad::Environment{{fonts}, false});
    REQUIRE_OK(labelOutline);
    REQUIRE(labelOutline->size() == 1u);
    // A's box runs 0.1 to 1.1 across and is 1.4 high on a baseline the size below the position.
    const double baseline = 20.0 + static_cast<double>(std::llround(2.0 / 1.4 * 1e6)) / 1e6;
    CHECK(near((*labelOutline)[0].boundingBox(), 10.1, baseline - 1.4, 11.1, baseline));

    // A schematic box sets the text inside its margins, turned with it.
    qicad::schematic::TextBoxItem schematicBox;
    schematicBox.text = text;
    schematicBox.setPosition(RigidTransform{{10.0, 20.0}, Angled::degrees(90.0)});
    schematicBox.size = {10.0, 5.0};
    schematicBox.margins = qicad::Margins{1.0, 0.5, 1.0, 0.5};
    const auto schematicOutline = schematicBox.polygons(qicad::Environment{{fonts}, false});
    REQUIRE_OK(schematicOutline);
    REQUIRE(schematicOutline->size() == 1u);
    // The same text placed by hand at the inset corner, (1, 0.5) in the box's axes.
    const RigidTransform inset{qicad::geo::transformPoint(schematicBox.position().matrix(), Point2d{1.0, 0.5}), schematicBox.position().angle};
    const auto insetOutline = schematicBox.text.polygons({fonts}, false);
    REQUIRE_OK(insetOutline);
    CHECK((*schematicOutline)[0] == (*insetOutline)[0].transformed(inset.matrix()));

    // A board box justified bottom-right sets the text in that corner.
    qicad::board::TextBoxItem boardBox;
    boardBox.text = text;
    boardBox.text.justification = qicad::Justification{qicad::HorizontalJustification::Right, qicad::VerticalJustification::Bottom};
    boardBox.setPosition(RigidTransform{{0.0, 0.0}});
    boardBox.end = Point2d{10.0, 5.0};
    const auto boardOutline = boardBox.polygons(qicad::Environment{{fonts}, false});
    REQUIRE_OK(boardOutline);
    REQUIRE(boardOutline->size() == 1u);
    // Justified bottom, the baseline is 0.17 times the size (in whole nanometres) above the
    // bottom; A ends 0.1 short of its 1.2 advance.
    const auto boxSize = static_cast<std::int64_t>(std::llround(2.0 / 1.4 * 1e6));
    const double boxBaseline = 5.0 + static_cast<double>(boxSize - static_cast<std::int64_t>(1.17 * static_cast<double>(boxSize))) / 1e6;
    CHECK(near((*boardOutline)[0].boundingBox(), 8.9, boxBaseline - 1.4, 9.9, boxBaseline));

    // Worksheet text outlines each drawn copy.
    qicad::worksheet::TextItem title;
    title.text.text = "A";
    title.text.font.face = "QiCad Test";
    title.anchor = qicad::worksheet::Anchor::LeftTop;
    title.repeat = 2;
    title.incrementX = 5.0;
    qicad::worksheet::Setup setup;
    setup.textSize = {2.0 / 1.4, 2.0 / 1.4};
    const auto titleOutline = title.polygons(setup, {297.0, 210.0}, {fonts}, false);
    REQUIRE_OK(titleOutline);
    CHECK(titleOutline->size() == 2u);
}

#endif

TEST_CASE("Strokes are hit within half their width") {
    qicad::board::SegmentItem segment;
    segment.end = {10.0, 0.0};
    segment.width = 1.0;
    CHECK(segment.hitTest(environment, {5.0, 0.4, 1.0}));
    CHECK(segment.hitTest(environment, {10.4, 0.0, 1.0}));
    CHECK(!segment.hitTest(environment, {5.0, 0.6, 1.0}));

    // The upper half of the unit circle (y down).
    const Point2d top{0.0, -1.0};
    qicad::board::TrackArcItem arc(RigidTransform{top}, *qicad::detail::arcThrough(Point2d{1.0, 0.0} - top, Point2d{}, Point2d{-1.0, 0.0} - top));
    arc.width = 0.2;
    CHECK(arc.hitTest(environment, {0.0, -1.05, 1.0}));
    CHECK(!arc.hitTest(environment, {0.0, 1.0, 1.0}));
    CHECK(!arc.hitTest(environment, {0.0, 0.0, 1.0}));

    qicad::schematic::WireItem wire;
    wire.points = {Point2d{0.0, 0.0}, Point2d{5.0, 0.0}, Point2d{5.0, 5.0}};
    CHECK(wire.hitTest(environment, {5.0, 2.0, 1.0}));
    CHECK(!wire.hitTest(environment, {2.0, 2.0, 1.0}));
}

TEST_CASE("Graphics are hit on their outline, and inside when filled") {
    qicad::schematic::ShapeItem circle;
    circle.shape = qicad::geo::Circle2d{{0.0, 0.0}, 2.0};
    circle.stroke = strokeOf(0.2);
    CHECK(circle.hitTest(environment, {0.0, 2.05, 1.0}));
    CHECK(!circle.hitTest(environment, {0.0, 0.0, 1.0}));
    CHECK(!circle.hitTest(environment, {1.9, 1.9, 1.0}));
    circle.fill = qicad::schematic::Fill{.type = qicad::schematic::FillType::Background};
    CHECK(circle.hitTest(environment, {0.0, 0.0, 1.0}));

    qicad::schematic::ShapeItem box;
    box.shape = qicad::geo::Box2d{{0.0, 0.0}, {4.0, 2.0}};
    box.stroke = strokeOf(0.2);
    CHECK(box.hitTest(environment, {4.05, 1.0, 1.0}));
    CHECK(!box.hitTest(environment, {2.0, 1.0, 1.0}));

    qicad::schematic::ShapeItem rounded;
    rounded.shape = qicad::geo::RoundBox2d{{{0.0, 0.0}, {4.0, 4.0}}, 1.0};
    rounded.stroke = strokeOf(0.2);
    CHECK(rounded.hitTest(environment, {1.0 - std::sqrt(0.5), 1.0 - std::sqrt(0.5), 1.0}));
    CHECK(!rounded.hitTest(environment, {0.0, 0.0, 1.0}));

    // The curve passes (2, 3) at its middle, well inside its control points.
    qicad::schematic::ShapeItem curve;
    curve.shape = qicad::geo::Bezier2d{{0.0, 0.0}, {0.0, 4.0}, {4.0, 4.0}, {4.0, 0.0}};
    curve.stroke = strokeOf(0.2);
    CHECK(curve.hitTest(environment, {2.0, 3.05, 1.0}));
    CHECK(!curve.hitTest(environment, {2.0, 2.0, 1.0}));

    qicad::schematic::ShapeItem ellipse;
    ellipse.shape = qicad::geo::Ellipse2d{{0.0, 0.0}, {3.0, 1.0}, Angled::degrees(90.0)};
    ellipse.stroke = strokeOf(0.2);
    CHECK(ellipse.hitTest(environment, {0.0, 3.05, 1.0}));
    CHECK(ellipse.hitTest(environment, {1.05, 0.0, 1.0}));
    CHECK(!ellipse.hitTest(environment, {0.9, 2.5, 1.0}));
    CHECK(!ellipse.hitTest(environment, {0.0, 0.0, 1.0}));
    ellipse.fill = qicad::schematic::Fill{.type = qicad::schematic::FillType::Outline};
    CHECK(ellipse.hitTest(environment, {0.0, 2.0, 1.0}));
    CHECK(!ellipse.hitTest(environment, {0.9, 2.5, 1.0}));

    // A filled quarter arc covers the part of its circle beyond the chord.
    qicad::schematic::ShapeItem arc;
    arc.shape = qicad::geo::EllipseArc2d{{0.0, 0.0}, {2.0, 1.0}, {}, Angled::degrees(0.0), Angled::degrees(90.0)};
    arc.stroke = strokeOf(0.2);
    CHECK(arc.hitTest(environment, {std::sqrt(2.0), std::sqrt(0.5), 1.0}));
    CHECK(!arc.hitTest(environment, {-2.0, 0.0, 1.0}));
    arc.fill = qicad::schematic::Fill{.type = qicad::schematic::FillType::Background};
    CHECK(arc.hitTest(environment, {1.2, 0.6, 1.0}));
    CHECK(!arc.hitTest(environment, {0.5, 0.2, 1.0}));

    qicad::board::ShapeItem boardCircle;
    boardCircle.shape = qicad::geo::Circle2d{{1.0, 1.0}, 5.0};
    boardCircle.stroke = strokeOf(0.2);
    CHECK(boardCircle.hitTest(environment, {6.0, 1.0, 1.0}));
    CHECK(!boardCircle.hitTest(environment, {1.0, 1.0, 1.0}));
    boardCircle.fill = qicad::board::Fill{.type = qicad::board::FillType::Solid};
    CHECK(boardCircle.hitTest(environment, {1.0, 1.0, 1.0}));
}

TEST_CASE("No-connect flags are hit in the box of the stylesheet's cross") {
    qicad::schematic::NoConnectItem flag;
    flag.setPosition(RigidTransform{{10.0, 10.0}});
    const auto box = flag.boundingBox(environment);
    REQUIRE_OK(box);
    CHECK(box->contains({10.6, 10.6}));
    CHECK(flag.hitTest(environment, {10.5, 9.6, 1.0}));
    CHECK(!flag.hitTest(environment, {11.0, 10.0, 1.0}));

    qicad::Environment plain;
    plain.stylesheet.edit().schematic.noConnect.clear();
    CHECK(!flag.hitTest(plain, {10.5, 9.6, 1.0}));
}

TEST_CASE("Sheet pins are hit inside their stylesheet shape") {
    // No fonts, so the text has no box and only the shape is hit.
    const qicad::Environment noFonts{.useSystemFonts = false};
    qicad::schematic::SheetPin pin;
    pin.setPosition(RigidTransform{{5.0, 5.0}, Angled::degrees(180.0)});
    pin.text.font.height = 2.0;
    pin.shape = qicad::schematic::LabelShape::Passive;
    // The square spans x from 0 to 2 along the text, which runs toward -x.
    CHECK(pin.hitTest(noFonts, {4.0, 5.5, 1.0}));
    CHECK(!pin.hitTest(noFonts, {6.0, 5.0, 1.0}));
    CHECK(!pin.hitTest(noFonts, {4.0, 6.5, 1.0}));

    // An input arrow's tip is at the position, so its corners beside the tip are not hit.
    pin.shape = qicad::schematic::LabelShape::Input;
    CHECK(pin.hitTest(noFonts, {3.5, 5.0, 1.0}));
    CHECK(!pin.hitTest(noFonts, {4.8, 5.9, 1.0}));
}

TEST_CASE("Pads are hit in their shape, turned with them") {
    qicad::board::PadItem pad;
    pad.size = Vector2d{4.0, 2.0};
    pad.setPosition(RigidTransform{{10.0, 0.0}, Angled::degrees(90.0)});
    CHECK(pad.hitTest(environment, {10.0, 1.9, 1.0}));
    CHECK(!pad.hitTest(environment, {11.9, 0.0, 1.0}));

    pad.setPosition(RigidTransform{{0.0, 0.0}});
    pad.shape = qicad::board::PadShape::Oval;
    CHECK(pad.hitTest(environment, {1.5, 0.0, 1.0}));
    CHECK(!pad.hitTest(environment, {1.9, 0.9, 1.0}));

    pad.shape = qicad::board::PadShape::Circle;
    CHECK(pad.hitTest(environment, {0.0, 1.9, 1.0}));
    CHECK(!pad.hitTest(environment, {1.5, 1.5, 1.0}));

    pad.shape = qicad::board::PadShape::RoundRectangle;
    pad.roundrectRratio = 0.25;
    CHECK(pad.hitTest(environment, {1.9, 0.0, 1.0}));
    CHECK(!pad.hitTest(environment, {1.95, 0.95, 1.0}));

    pad.shape = qicad::board::PadShape::Rectangle;
    pad.chamferRatio = 0.25;
    pad.chamfer = qicad::board::ChamferCorners{.topRight = true};
    CHECK(pad.hitTest(environment, {1.9, 0.9, 1.0}));
    CHECK(!pad.hitTest(environment, {1.9, -0.9, 1.0}));

    pad.shape = qicad::board::PadShape::Trapezoid;
    pad.chamfer.reset();
    pad.rectangleDelta = Point2d{0.0, 1.0};
    CHECK(pad.hitTest(environment, {2.4, -0.95, 1.0}));
    CHECK(!pad.hitTest(environment, {1.9, 0.95, 1.0}));
}

TEST_CASE("Footprint instances are hit on their children") {
    qicad::board::PadItem pad;
    pad.size = Vector2d{2.0, 1.0};
    pad.setPosition(RigidTransform{{3.0, 0.0}});
    qicad::board::FootprintInstanceItem instance;
    instance.footprint.items = {pad};
    instance.setTransform(qicad::geo::SimilarityTransform{{100.0, 50.0}, Angled::degrees(90.0)});
    CHECK(instance.hitTest(environment, {100.0, 47.0, 1.0}));
    CHECK(!instance.hitTest(environment, {100.0, 50.0, 1.0}));
}

TEST_CASE("Targets are hit on their strokes") {
    qicad::board::TargetItem target;
    target.setPosition(RigidTransform{{1.0, 1.0}});
    target.size = 4.0;
    target.width = 0.2;
    CHECK(target.hitTest(environment, {2.5, 1.05, 1.0}));
    CHECK(!target.hitTest(environment, {2.5, 2.5, 1.0}));
    target.shape = qicad::board::TargetShape::X;
    CHECK(target.hitTest(environment, {2.5, 2.5, 1.0}));
    CHECK(!target.hitTest(environment, {2.5, 1.05, 1.0}));
}

TEST_CASE("Turned images and text boxes are hit in their turned box") {
    qicad::schematic::ImageItem image;
    image.data = {png};
    image.setPosition(RigidTransform{{0.0, 0.0}, Angled::degrees(90.0)});
    CHECK(image.hitTest(environment, {2.0, 0.0, 1.0}));
    CHECK(!image.hitTest(environment, {0.0, 2.0, 1.0}));
    const auto box = image.boundingBox(environment);
    REQUIRE_OK(box);
    CHECK(near(*box, -2.54, -1.27, 2.54, 1.27));

    qicad::schematic::TextBoxItem textBox;
    textBox.setPosition(RigidTransform{{0.0, 0.0}, Angled::degrees(45.0)});
    textBox.size = {4.0, 1.0};
    CHECK(textBox.hitTest(environment, {2.2, -1.8, 1.0}));
    CHECK(!textBox.hitTest(environment, {2.0, 0.0, 1.0}));

    qicad::board::TextBoxItem boardBox;
    boardBox.points = {Point2d{0.0, 0.0}, Point2d{2.0, 2.0}, Point2d{1.0, 3.0}, Point2d{-1.0, 1.0}};
    CHECK(boardBox.hitTest(environment, {0.5, 1.5, 1.0}));
    CHECK(!boardBox.hitTest(environment, {1.8, 0.4, 1.0}));
}

TEST_CASE("Areas are hit inside, and other items in their bounding box") {
    qicad::board::ZoneItem zone;
    zone.polygons.push_back({.shape = {{{{qicad::geo::Line2d{{0.0, 0.0}, {4.0, 0.0}}, qicad::geo::Line2d{{4.0, 0.0}, {0.0, 4.0}}}}}}});
    CHECK(zone.hitTest(environment, {1.0, 1.0, 1.0}));
    CHECK(!zone.hitTest(environment, {3.0, 3.0, 1.0}));

    qicad::board::ViaItem via;
    via.setPosition(RigidTransform{{2.0, 2.0}});
    via.size = 0.8;
    CHECK(via.hitTest(environment, {2.3, 2.0, 1.0}));
    CHECK(!via.hitTest(environment, {2.35, 2.35, 1.0}));

    qicad::schematic::SheetItem sheet;
    sheet.setPosition(RigidTransform{{1.0, 1.0}});
    sheet.size = {10.0, 5.0};
    CHECK(sheet.hitTest(environment, {5.0, 3.0, 1.0}));
    CHECK(!sheet.hitTest(environment, {12.0, 3.0, 1.0}));

    // Turned off a quarter turn, the sheet is hit only where it lies, not across its bounding box.
    sheet.setPosition(RigidTransform{{0.0, 0.0}, Angled::degrees(45.0)});
    sheet.size = {2.0, 2.0};
    const auto turned = sheet.boundingBox(environment);
    REQUIRE_OK(turned);
    CHECK(turned->contains({0.0, 1.4}));
    CHECK(sheet.hitTest(environment, {1.4, 0.0, 1.0}));
    CHECK(!sheet.hitTest(environment, {0.0, 1.4, 1.0}));

    qicad::schematic::TableItem table;
    qicad::schematic::TableCell cell;
    cell.setPosition(RigidTransform{{0.0, 0.0}, Angled::degrees(45.0)});
    cell.size = {2.0, 2.0};
    table.cells = {cell};
    CHECK(cell.hitTest(environment, {1.4, 0.0, 1.0}));
    CHECK(!cell.hitTest(environment, {0.0, 1.4, 1.0}));
    CHECK(table.hitTest(environment, {1.4, 0.0, 1.0}));
    CHECK(!table.hitTest(environment, {0.0, 1.4, 1.0}));

    // Through the base class.
    const qicad::Item& item = via;
    CHECK(item.hitTest(environment, {2.0, 2.0, 1.0}));
}

TEST_CASE("bounds: barcodes and grid items") {
    qicad::board::BarcodeItem barcode;
    barcode.setPosition(RigidTransform{{10, 20}, qicad::Angled::degrees(90)});
    barcode.size = qicad::Vector2d{4, 2};
    auto box = barcode.boundingBox(environment);
    REQUIRE_OK(box);
    CHECK(near(box, 9, 18, 11, 22));
    CHECK(barcode.hitTest(environment, {10.5, 21.5, 1.0}));
    CHECK(!barcode.hitTest(environment, {11.5, 20, 1.0}));
    barcode.knockout = true;
    barcode.margins = qicad::Vector2d{1, 0.5};  // in the barcode's own frame
    box = barcode.boundingBox(environment);
    REQUIRE_OK(box);
    CHECK(near(box, 8.5, 17, 11.5, 23));
    CHECK(barcode.hitTest(environment, {11.25, 20, 1.0}));

    // Visible text hangs 1 mm below the symbol; knocked out, both are widened
    // by at least a tenth of the symbol's smaller side.
    qicad::board::BarcodeItem labelled;
    labelled.setPosition(RigidTransform{{0, 0}});
    labelled.size = qicad::Vector2d{4, 2};
    labelled.text = "AB";
    labelled.textHeight = 1.0;
#if QICAD_TEST_FONTS
    // The text is laid out in the default font: its glyphs' top is 1 mm below
    // the symbol, and in 1 mm text they are about 1 mm tall: centre lines
    // 640/720 of the size (FontR4's cap height is to the ink of its own
    // stroke) and the stroke.
    const auto shown = labelled.boundingBox(environment);
    REQUIRE_OK(shown);
    CHECK(near(shown->min().x(), -2) && near(shown->max().x(), 2) && near(shown->min().y(), -1));
    CHECK(shown->max().y() > 2.5);
    CHECK(shown->max().y() < 3.1);
    CHECK(!labelled.hitTest(environment, {0, 1.9, 1.0}));
    CHECK(labelled.hitTest(environment, {0, 2.3, 1.0}));
    labelled.hide = true;  // the text only
    CHECK(near(labelled.boundingBox(environment), -2, -1, 2, 1));
    labelled.hide = false;
    labelled.knockout = true;
    CHECK(near(labelled.boundingBox(environment), -2.2, -1.2, 2.2, shown->max().y() + 0.2));
    CHECK(labelled.hitTest(environment, {0, 1.5, 1.0}));
#endif

    qicad::board::DrillMapItem map;
    CHECK(!map.boundingBox(environment));
    CHECK(!map.hitTest(environment, {0, 0, 1.0}));

    qicad::board::GridItem grid;
    grid.setPosition(RigidTransform{{5, 5}});
    grid.extent = qicad::Vector2d{3, 1};
    box = grid.boundingBox(environment);
    REQUIRE_OK(box);
    CHECK(near(box, 2, 4, 8, 6));
    grid.angle = qicad::Angled::degrees(90);
    CHECK(grid.hitTest(environment, {5, 7.5, 1.0}));
    CHECK(!grid.hitTest(environment, {7.5, 5, 1.0}));

    // A quarter sector from angle zero, turned so it sweeps from -y to -x.
    qicad::board::GridItem polar;
    polar.kind = qicad::board::GridKind::Polar;
    polar.setPosition(RigidTransform{{0, 0}});
    polar.extent = qicad::Vector2d{2, 90};
    polar.angle = qicad::Angled::degrees(90);
    box = polar.boundingBox(environment);
    REQUIRE_OK(box);
    CHECK(near(box, -2, -2, 0, 0));
    CHECK(polar.hitTest(environment, {-1, -1, 1.0}));
    CHECK(!polar.hitTest(environment, {1, -1, 1.0}));
    CHECK(!polar.hitTest(environment, {-2, 2, 1.0}));
}

TEST_CASE("bounds and hit tests measure text as the environment's board shows it") {
    const std::string effects = "(effects (font (size 1 1)) (justify left top))";
    const auto parse = [&](const std::string& text, const std::string& field) {
        auto board = qicad::Board::parse(
            "(kicad_pcb (version 20260206) (layers (0 \"F.Cu\" signal) (5 \"F.SilkS\" user)) (title_block (rev \"LONGREVISIONLONGREVISION\"))\n"
            "  (gr_text \"" + text + "\" (at 0 0) (layer \"F.SilkS\") " + effects + ")\n"
            "  (footprint \"L:F\" (layer \"F.Cu\") (at 50 0)\n"
            "    (property \"Reference\" \"" + field + "\" (at 0 0) (layer \"F.SilkS\") " + effects + ")\n"
            "    (property \"Value\" \"ABCDEFGHIJKLMNOPQRST\" (at 0 0) (layer \"F.SilkS\") (hide yes) " + effects + ")))");
        REQUIRE_OK(board);
        return std::move(*board);
    };
    const auto expanded = parse("${REVISION}", "${VALUE}");
    const auto literal = parse("LONGREVISIONLONGREVISION", "ABCDEFGHIJKLMNOPQRST");
    qicad::Environment shown;
    shown.board = &expanded;
    const auto box = [](const qicad::Board& b, std::size_t i, const qicad::Environment& env) {
        const auto measured = i == 0 ? qicad::get<qicad::board::TextItemPtr>(b.items()[0])->boundingBox(env)
                                     : qicad::get<qicad::board::FootprintInstanceItemPtr>(b.items()[1])->boundingBox(env);
        REQUIRE_OK(measured);
        return *measured;
    };
    for (std::size_t i : {0U, 1U}) {
        const Box2d wanted = box(literal, i, qicad::Environment{});
        const Box2d got = box(expanded, i, shown);
        CHECK(near(got.start.x(), wanted.start.x()));
        CHECK(near(got.end.x(), wanted.end.x()));
        // Without a board the stored, shorter text is measured.
        CHECK(box(expanded, i, qicad::Environment{}).end.x() < wanted.end.x());
    }
    // Hit tests follow the shown text's extent.
    const auto& text = qicad::get<qicad::board::TextItemPtr>(expanded.items()[0]);
    const Box2d full = box(literal, 0, qicad::Environment{});
    const qicad::Point3d point{full.end.x() - 0.3, (full.start.y() + full.end.y()) / 2.0, 1.0};
    CHECK(text->hitTest(shown, point));
    CHECK(!text->hitTest(qicad::Environment{}, point));
}

TEST_CASE("a dimension's bounds hold its text as drawn") {
    const auto board = qicad::Board::parse(
        "(kicad_pcb (version 20260206) (layers (0 \"F.Cu\" signal) (40 \"Dwgs.User\" user)) (title_block (rev \"LONGREVISIONLONGREVISION\"))\n"
        "  (dimension (type aligned) (layer \"Dwgs.User\") (uuid \"d\") (pts (xy 0 0) (xy 10 0)) (height 2)\n"
        "    (gr_text \"1\" (at 5 -2) (layer \"Dwgs.User\") (effects (font (size 1 1))))\n"
        "    (format (prefix \"${REVISION} \") (suffix \" SUFFIXSUFFIX\") (units 3) (units_format 1) (precision 4) (suppress_zeroes yes))\n"
        "    (style (thickness 0.1) (arrow_length 1.27) (text_position_mode 0) (arrow_direction outward) (extension_height 0.58642)\n"
        "      (extension_offset 0.5) (keep_text_aligned yes))))");
    REQUIRE_OK(board);
    const auto& measuredDimension = qicad::get<qicad::board::DimensionItemPtr>(board->items()[0]);
    const auto width = [&](const qicad::Environment& env) {
        const auto measured = measuredDimension->boundingBox(env);
        REQUIRE_OK(measured);
        return measured->end.x() - measured->start.x();
    };
    qicad::Environment shown;
    shown.board = &*board;
    // Prefix, value and suffix, far wider than the stored "1" or the
    // measured span.
    CHECK(width(qicad::Environment{}) > 12.0);
    // With the board, the prefix's variable is expanded, and longer.
    CHECK(width(shown) > width(qicad::Environment{}) + 5.0);
}
