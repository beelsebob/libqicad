/// @file
/// Bounding boxes of board, schematic and worksheet items, and the outlines
/// of their text.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <initializer_list>
#include <map>
#include <numbers>
#include <format>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/Copper.hpp"
#include "Detail/DimensionText.hpp"
#include "Detail/DrillTotals.hpp"
#include "Detail/FootprintVariables.hpp"
#include "Detail/Barcodes.hpp"
#include "Detail/FramedText.hpp"
#include "Detail/ImageResolution.hpp"
#include "Detail/Pads.hpp"
#include "Detail/Unrecognized.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/BarcodeItem.hpp"
#include "QiCad/Board/DrillItems.hpp"
#include "QiCad/Board/FootprintInstanceItem.hpp"
#include "QiCad/Board/GridItem.hpp"
#include "QiCad/Board/ImageItem.hpp"
#include "QiCad/Board/Item.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Board/PadItem.hpp"
#include "QiCad/Board/ReferencePointItem.hpp"
#include "QiCad/Board/Setup.hpp"
#include "QiCad/Board/ShapeItem.hpp"
#include "QiCad/Board/StackupTableItem.hpp"
#include "QiCad/Board/TableItem.hpp"
#include "QiCad/Board/TargetItem.hpp"
#include "QiCad/Board/TextItem.hpp"
#include "QiCad/Board/TrackItems.hpp"
#include "QiCad/Board/ZoneItem.hpp"
#include "QiCad/Common.hpp"
#include "QiCad/Drawing.hpp"
#include "QiCad/Environment.hpp"
#include "QiCad/Geometry/Angle.hpp"
#include "QiCad/Geometry/Arc.hpp"
#include "QiCad/Geometry/BRep.hpp"
#include "QiCad/Geometry/Bezier.hpp"
#include "QiCad/Geometry/Box.hpp"
#include "QiCad/Geometry/Circle.hpp"
#include "QiCad/Geometry/Ellipse.hpp"
#include "QiCad/Geometry/EllipseArc.hpp"
#include "QiCad/Geometry/Line.hpp"
#include "QiCad/Geometry/OrientedBox.hpp"
#include "QiCad/Geometry/Polygon.hpp"
#include "QiCad/Geometry/RigidTransform.hpp"
#include "QiCad/Geometry/RoundBox.hpp"
#include "QiCad/Geometry/Transform.hpp"
#include "QiCad/Indirect.hpp"
#include "QiCad/Item.hpp"
#include "QiCad/Schematic/ConnectivityItems.hpp"
#include "QiCad/Schematic/ImageItem.hpp"
#include "QiCad/Schematic/RuleAreaItem.hpp"
#include "QiCad/Schematic/ShapeItem.hpp"
#include "QiCad/Schematic/SheetItem.hpp"
#include "QiCad/Schematic/SymbolInstanceItem.hpp"
#include "QiCad/Schematic/TableItem.hpp"
#include "QiCad/Schematic/TextItem.hpp"
#include "QiCad/Worksheet/Coordinate.hpp"
#include "QiCad/Worksheet/GeometryItem.hpp"
#include "QiCad/Worksheet/ItemBase.hpp"
#include "QiCad/Worksheet/Setup.hpp"
#include "QiCad/Worksheet/TextItem.hpp"

namespace qicad {

    namespace {

        namespace fs = std::filesystem;
        using geo::Box2d;
        using geo::OrientedBox2d;

        /// A box grown to take in points and boxes, empty until the first.
        class Bounds {
        public:
            void add(const Point2d& point) {
                if (!_box) {
                    _box = Box2d{point, point};
                    return;
                }
                for (std::size_t i = 0; i < 2; ++i) {
                    _box->start[i] = std::min(_box->start[i], point[i]);
                    _box->end[i] = std::max(_box->end[i], point[i]);
                }
            }

            void add(const Box2d& box) {
                add(box.min());
                add(box.max());
            }

            void add(const OrientedBox2d& box) {
                for (std::size_t index = 0; index < OrientedBox2d::cornerCount; ++index) {
                    add(box.corner(index));
                }
            }

            /// Adds `box`, or passes on its error.
            template <class Box>
            [[nodiscard]] Result<void> add(const Result<Box>& box) {
                if (!box) {
                    return std::unexpected(box.error());
                }
                add(*box);
                return {};
            }

            /// The box, with start the smaller corner, or the empty box at
            /// `fallback` when nothing was added.
            [[nodiscard]] Box2d box(const Point2d& fallback = {}) const { return _box.value_or(Box2d{fallback, fallback}); }

            [[nodiscard]] bool empty() const noexcept { return !_box; }

        private:
            std::optional<Box2d> _box;
        };

        /// `box` ordered and widened by `margin` on every side.
        Box2d widened(const Box2d& box, double margin) {
            return {box.min() - margin, box.max() + margin};
        }

        /// `box` widened by `margin` on every side, measured in its own frame
        /// (the same as after placing it, when its matrix neither scales nor
        /// shears).
        OrientedBox2d widened(const OrientedBox2d& box, double margin) {
            return {widened(box.box, margin), box.matrix};
        }

        /// The axis-aligned box around `box`, or its error.
        Result<Box2d> aligned(const Result<OrientedBox2d>& box) {
            return box.transform([](const OrientedBox2d& b) { return b.boundingBox(); });
        }

        double halfWidth(const std::optional<Stroke>& stroke) {
            return stroke && stroke->width ? std::max(*stroke->width, 0.0) / 2.0 : 0.0;
        }

        /// The square of side `size` centred on `center`.
        Box2d square(const Point2d& center, double size) {
            return {center - size / 2.0, center + size / 2.0};
        }

        /// The angle of `angle` brought into [0, 2pi).
        double normalised(double angle) {
            constexpr double turn = 2.0 * std::numbers::pi;
            angle = std::fmod(angle, turn);
            return angle < 0.0 ? angle + turn : angle;
        }

        /// The circular arc from `start` through `mid` to `end`: its ends, and
        /// each axis extreme of its circle that it passes.  Three points on a
        /// line bound the segment through them.
        void addArc(Bounds& bounds, const Point2d& start, const Point2d& mid, const Point2d& end) {
            bounds.add(start);
            bounds.add(mid);
            bounds.add(end);
            const Vector2d b = mid - start;
            const Vector2d c = end - start;
            const double d = 2.0 * (b.x() * c.y() - b.y() * c.x());
            if (d == 0.0) {
                return;
            }
            const double bb = b.x() * b.x() + b.y() * b.y();
            const double cc = c.x() * c.x() + c.y() * c.y();
            const Point2d center = start + Vector2d{(c.y() * bb - b.y() * cc) / d, (b.x() * cc - c.x() * bb) / d};
            const double radius = (start - center).magnitude();
            const auto angleOf = [&](const Point2d& p) {
                return std::atan2(p.y() - center.y(), p.x() - center.x());
            };
            const double a0 = angleOf(start);
            const double sweep = normalised(angleOf(end) - a0);
            const bool increasing = normalised(angleOf(mid) - a0) <= sweep;
            for (int quarter = 0; quarter < 4; ++quarter) {
                const double theta = quarter * std::numbers::pi / 2.0;
                const bool passes = increasing ? normalised(theta - a0) <= sweep : normalised(a0 - theta) <= 2.0 * std::numbers::pi - sweep;
                if (passes) {
                    bounds.add(center + Vector2d{std::cos(theta), std::sin(theta)} * radius);
                }
            }
        }

        /// The points and arcs of a `pts` list.
        void addPath(Bounds& bounds, const std::vector<PathElement>& path) {
            for (const auto& element : path) {
                if (const auto* point = qicad::getIf<Point2d>(&element)) {
                    bounds.add(*point);
                } else if (const auto* arc = qicad::getIf<PathArc>(&element)) {
                    addArc(bounds, arc->start, arc->mid, arc->end);
                }
            }
        }

        /// An image of `bytes` centred on `center`, scaled by `scale`.
        Result<Box2d> imageBox(std::span<const unsigned char> bytes, const Point2d& center, double scale) {
            const auto resolution = detail::imageResolution(bytes, true);
            if (!resolution) {
                return std::unexpected(Error{ErrorCode::InvalidValue, "the image data cannot be decoded"});
            }
            const double millimetresPerPixel = 25.4 / static_cast<double>(detail::imagePpi(resolution).corrected) * scale;
            const Vector2d half = Vector2d{static_cast<double>(resolution->width), static_cast<double>(resolution->height)} * (millimetresPerPixel / 2.0);
            return Box2d{center - half, center + half};
        }

        /// An image of base64 `chunks`, as for imageBox().
        Result<Box2d> imageBox(const StringList& chunks, const Point2d& center, double scale) {
            std::string text;
            for (const auto& chunk : chunks) {
                text += chunk;
            }
            const auto bytes = detail::decodeBase64(text);
            if (!bytes) {
                return std::unexpected(Error{ErrorCode::InvalidValue, "the image data is not base64"});
            }
            return imageBox(*bytes, center, scale);
        }

        /// Half the stroke of a table's external border, or nothing without one.
        template <class Table>
        double tableMargin(const Table& table) {
            return table.border && table.border->external.value_or(true) ? halfWidth(table.border->stroke) : 0.0;
        }

        /// A table's cells, widened by half its external border's stroke.
        template <class Table>
        Result<Box2d> tableBox(const Table& table, const Environment& environment) {
            Bounds bounds;
            for (const auto& cell : table.cells) {
                if (auto added = bounds.add(cell.boundingBox(environment)); !added) {
                    return std::unexpected(added.error());
                }
            }
            return bounds.empty() ? bounds.box() : widened(bounds.box(), tableMargin(table));
        }

        /// Text in its own frame and the placement that sets that frame on the
        /// document.
        struct PlacedText {
            qicad::Text text;
            geo::RigidTransform placement;

            /// The box the text fills, placed (see qicad::Text::measure).
            [[nodiscard]] Result<OrientedBox2d> measure(const std::vector<fs::path>& fontPaths, bool useSystemFonts) const {
                return text.measure(fontPaths, useSystemFonts).transform([&](const OrientedBox2d& box) { return box.transformed(placement.matrix()); });
            }

            /// The box the text fills and its glyphs reach, placed: a glyph's
            /// stroke can run past its advance, out of the box measure() gives.
            [[nodiscard]] Result<Box2d> drawnBox(const std::vector<fs::path>& fontPaths, bool useSystemFonts) const {
                Bounds bounds;
                if (auto added = bounds.add(measure(fontPaths, useSystemFonts)); !added) {
                    return std::unexpected(added.error());
                }
                const auto shape = brep(fontPaths, useSystemFonts);
                if (!shape) {
                    return std::unexpected(shape.error());
                }
                if (!shape->loops.empty()) {
                    bounds.add(shape->boundingBox());
                }
                return bounds.box();
            }

            /// The outlines of the text's glyphs as one shape, placed (see
            /// qicad::Text::brep).
            [[nodiscard]] Result<geo::BRep2d> brep(const std::vector<fs::path>& fontPaths, bool useSystemFonts) const {
                return text.brep(fontPaths, useSystemFonts).transform([&](const geo::BRep2d& shape) { return shape.transformed(placement.matrix()); });
            }

            /// The outlines of the text's glyphs, placed (see qicad::Text::polygons).
            [[nodiscard]] Result<std::vector<geo::Polygon2d>> polygons(const std::vector<fs::path>& fontPaths, bool useSystemFonts) const {
                return text.polygons(fontPaths, useSystemFonts).transform([&](std::vector<geo::Polygon2d> polygons) {
                    const Matrix3x3d matrix = placement.matrix();
                    for (auto& polygon : polygons) {
                        polygon.transform(matrix);
                    }
                    return polygons;
                });
            }
        };

        /// A board text box's frame in board coordinates: its corner points,
        /// or its start (its position) and `end`.
        template <class Cell>
        std::vector<PathElement> framePath(const Cell& cell) {
            if (!cell.points.empty()) {
                return cell.points;
            }
            const Point2d start = cell.position().position;
            return {start, cell.end.value_or(start)};
        }

        /// A board text box's frame in its own coordinates: the box around its
        /// frame turned back about its position.
        template <class Cell>
        Box2d localFrameBox(const Cell& cell) {
            const Matrix3x3d inverse = cell.position().inverseMatrix();
            std::vector<PathElement> local = framePath(cell);
            for (auto& element : local) {
                if (auto* point = qicad::getIf<Point2d>(&element)) {
                    *point = geo::transformPoint(inverse, *point);
                } else if (auto* arc = qicad::getIf<PathArc>(&element)) {
                    *arc = PathArc{geo::transformPoint(inverse, arc->start), geo::transformPoint(inverse, arc->mid),
                                   geo::transformPoint(inverse, arc->end)};
                }
            }
            Bounds bounds;
            addPath(bounds, local);
            return bounds.box();
        }

        /// A box of `size` from `placement`'s position, turned about it.
        OrientedBox2d placedBox(const geo::RigidTransform& placement, const Vector2d& size) {
            return Box2d{{}, size}.transformed(placement.matrix());
        }

        /// Whether `point` lies in the usable rectangle of a worksheet page.
        bool onUsablePage(const Point2d& point, const worksheet::Setup& setup, const Vector2d& page) {
            return point.x() >= setup.leftMargin && point.x() <= page.x() - setup.rightMargin && point.y() >= setup.topMargin &&
                   point.y() <= page.y() - setup.bottomMargin;
        }

        std::int64_t copies(const worksheet::ItemBase& item) {
            return std::clamp<std::int64_t>(item.repeat.value_or(1), 1, 100);
        }

        /// `text` set inside a frame: `frame` is the frame in the axes of
        /// `placement` (before it is moved and turned), `margins` inset it,
        /// and the text is placed at the inset frame's edge or middle that its
        /// justification names (an absent axis is centred), turned with the
        /// frame.  A mirrored justification runs the text from the opposite
        /// side, so it still reads into the frame.
        PlacedText framedText(const qicad::Text& text, const Box2d& frame, const geo::RigidTransform& placement, const std::optional<Margins>& margins) {
            const Margins inset = margins.value_or(Margins{});
            Point2d low = frame.min() + Vector2d{inset.left, inset.top};
            Point2d high = frame.max() - Vector2d{inset.right, inset.bottom};
            for (std::size_t i = 0; i < 2; ++i) {
                if (low[i] > high[i]) {
                    low[i] = high[i] = (low[i] + high[i]) / 2.0;
                }
            }
            const Justification justification = text.justification.value_or(Justification{});
            HorizontalJustification horizontal = justification.horizontal;
            if (justification.mirror && horizontal != HorizontalJustification::Center) {
                horizontal = horizontal == HorizontalJustification::Left ? HorizontalJustification::Right : HorizontalJustification::Left;
            }
            Point2d local = (low + high) / 2.0;
            if (horizontal == HorizontalJustification::Left) {
                local[0] = low.x();
            } else if (horizontal == HorizontalJustification::Right) {
                local[0] = high.x();
            }
            if (justification.vertical == VerticalJustification::Top) {
                local[1] = low.y();
            } else if (justification.vertical == VerticalJustification::Bottom) {
                local[1] = high.y();
            }
            return {text, geo::RigidTransform{geo::transformPoint(placement.matrix(), local), placement.angle}};
        }

        /// Worksheet text as drawn on a page of size `page` laid out by
        /// `setup`: one placed copy for each repeat that is drawn, with the
        /// setup text size and left, vertically centred justification
        /// standing in for those it lacks.
        std::vector<PlacedText> drawnCopies(const worksheet::TextItem& item, const worksheet::Setup& setup, const Vector2d& page) {
            PlacedText placed{item.text, item.placement};
            // A drawing sheet's text is not markup-bearing: it is shown as it is.
            placed.text.markup = false;
            placed.text.font.height = placed.text.font.height.value_or(setup.textSize.y());
            placed.text.font.width = placed.text.font.width.value_or(setup.textSize.x());
            placed.text.justification = placed.text.justification.value_or(Justification{HorizontalJustification::Left, VerticalJustification::Center});
            std::vector<PlacedText> out;
            for (std::int64_t copy = 0; copy < copies(item); ++copy) {
                const Point2d position = item.placement.position;
                placed.placement.position = worksheet::resolveCoordinate(worksheet::Coordinate{position.x(), position.y(), item.anchor}, setup, page, copy,
                                                                         item.incrementX.value_or(0.0), item.incrementY.value_or(0.0));
                if (copy > 0 && !onUsablePage(placed.placement.position, setup, page)) {
                    continue;
                }
                out.push_back(placed);
            }
            return out;
        }

        /// The outlines of every text in `texts` (see qicad::Text::polygons).
        Result<std::vector<geo::Polygon2d>> outlines(const std::vector<PlacedText>& texts, const std::vector<fs::path>& fontPaths, bool useSystemFonts) {
            std::vector<geo::Polygon2d> out;
            for (const auto& text : texts) {
                auto polygons = text.polygons(fontPaths, useSystemFonts);
                if (!polygons) {
                    return std::unexpected(polygons.error());
                }
                out.insert(out.end(), std::make_move_iterator(polygons->begin()), std::make_move_iterator(polygons->end()));
            }
            return out;
        }

        // Hit testing.  A point hits a stroke when it lies within half the
        // stroke's width of the line (ends rounded), and hits an area when it
        // lies inside; items whose shape is not traced exactly here are hit
        // anywhere in their bounding box.

        /// Whether `point` lies within `reach` of the segment from `a` to `b`.
        bool nearSegment(const Point2d& point, const Point2d& a, const Point2d& b, double reach) {
            const Vector2d d = b - a;
            const double length2 = d.x() * d.x() + d.y() * d.y();
            double t = 0.0;
            if (length2 > 0.0) {
                const Vector2d v = point - a;
                t = std::clamp((v.x() * d.x() + v.y() * d.y()) / length2, 0.0, 1.0);
            }
            return (point - (a + d * t)).magnitude() <= reach;
        }

        /// Whether `point` lies within `reach` of the circular arc from `start`
        /// through `mid` to `end` (the segment through them when they are on a line).
        bool nearArc(const Point2d& point, const Point2d& start, const Point2d& mid, const Point2d& end, double reach) {
            if ((point - start).magnitude() <= reach || (point - end).magnitude() <= reach) {
                return true;
            }
            const Vector2d b = mid - start;
            const Vector2d c = end - start;
            const double d = 2.0 * (b.x() * c.y() - b.y() * c.x());
            if (d == 0.0) {
                return nearSegment(point, start, end, reach) || nearSegment(point, start, mid, reach);
            }
            const double bb = b.x() * b.x() + b.y() * b.y();
            const double cc = c.x() * c.x() + c.y() * c.y();
            const Point2d center = start + Vector2d{(c.y() * bb - b.y() * cc) / d, (b.x() * cc - c.x() * bb) / d};
            const double radius = (start - center).magnitude();
            if (std::abs((point - center).magnitude() - radius) > reach) {
                return false;
            }
            const auto angleOf = [&](const Point2d& p) {
                return std::atan2(p.y() - center.y(), p.x() - center.x());
            };
            const double a0 = angleOf(start);
            const double sweep = normalised(angleOf(end) - a0);
            const bool increasing = normalised(angleOf(mid) - a0) <= sweep;
            const double theta = angleOf(point);
            return increasing ? normalised(theta - a0) <= sweep : normalised(a0 - theta) <= 2.0 * std::numbers::pi - sweep;
        }

        /// Whether `point` lies within `reach` of the lines and arcs of a `pts`
        /// list, joined back to its start when `closed`.
        bool nearPath(const Point2d& point, const std::vector<PathElement>& path, double reach, bool closed) {
            std::optional<Point2d> first;
            std::optional<Point2d> last;
            const auto join = [&](const Point2d& next) {
                const bool hit = last && nearSegment(point, *last, next, reach);
                if (!first) {
                    first = next;
                }
                return hit;
            };
            for (const auto& element : path) {
                if (const auto* p = qicad::getIf<Point2d>(&element)) {
                    if (join(*p) || (!last && (point - *p).magnitude() <= reach)) {
                        return true;
                    }
                    last = *p;
                } else if (const auto* arc = qicad::getIf<PathArc>(&element)) {
                    if (join(arc->start) || nearArc(point, arc->start, arc->mid, arc->end, reach)) {
                        return true;
                    }
                    last = arc->end;
                }
            }
            return closed && first && last && nearSegment(point, *last, *first, reach);
        }

        /// Whether `point` lies inside the closed outline through the points
        /// of a `pts` list (arcs taken as chords), by the even-odd rule.
        bool insidePath(const Point2d& point, const std::vector<PathElement>& path) {
            std::vector<Point2d> corners;
            for (const auto& element : path) {
                if (const auto* p = qicad::getIf<Point2d>(&element)) {
                    corners.push_back(*p);
                } else if (const auto* arc = qicad::getIf<PathArc>(&element)) {
                    corners.insert(corners.end(), {arc->start, arc->mid, arc->end});
                }
            }
            bool inside = false;
            for (std::size_t i = 0, j = corners.size() - 1; i < corners.size(); j = i++) {
                const Point2d& a = corners[i];
                const Point2d& b = corners[j];
                if ((a.y() > point.y()) != (b.y() > point.y()) && point.x() < (b.x() - a.x()) * (point.y() - a.y()) / (b.y() - a.y()) + a.x()) {
                    inside = !inside;
                }
            }
            return inside;
        }

        /// Whether `point` lies within `reach` of the circular `arc`.
        bool nearCircularArc(const Point2d& point, const geo::Arc2d& arc, double reach) {
            return nearArc(point, arc.startPoint(), arc.midPoint(), arc.endPoint(), reach);
        }

        /// The distance from `point` to the curve `at(t)` for t from `from` to
        /// `to`: the nearest of evenly spaced samples, then narrowed down
        /// between that sample's neighbours.
        template <class At>
        double distanceToCurve(const Point2d& point, At at, double from, double to) {
            constexpr int samples = 64;
            const double step = (to - from) / samples;
            const auto distance = [&](double t) {
                return (at(t) - point).magnitude();
            };
            int nearest = 0;
            for (int i = 1; i <= samples; ++i) {
                if (distance(from + i * step) < distance(from + nearest * step)) {
                    nearest = i;
                }
            }
            double low = from + std::max(nearest - 1, 0) * step;
            double high = from + std::min(nearest + 1, samples) * step;
            for (int i = 0; i < 60; ++i) {
                const double a = low + (high - low) / 3.0;
                const double b = high - (high - low) / 3.0;
                if (distance(a) < distance(b)) {
                    high = b;
                } else {
                    low = a;
                }
            }
            return std::min(distance((low + high) / 2.0), distance(from + nearest * step));
        }

        bool nearEllipseArc(const Point2d& point, const geo::EllipseArc2d& arc, double reach) {
            const double from = arc.start.radians();
            return distanceToCurve(point, [&](double t) { return arc.pointAt(geo::Angled::radians(t)); }, from, from + arc.sweep.radians()) <= reach;
        }

        bool nearBezier(const Point2d& point, const geo::Bezier2d& curve, double reach) {
            return distanceToCurve(point, [&](double t) { return curve.pointAt(t); }, 0.0, 1.0) <= reach;
        }

        /// Whether `point` lies on or inside `ellipse`.
        bool insideEllipse(const Point2d& point, const geo::Ellipse2d& ellipse) {
            const Vector2d offset = point - ellipse.center;
            const double c = ellipse.rotation.cos();
            const double s = ellipse.rotation.sin();
            const double along = offset.x() * c + offset.y() * s;
            const double across = offset.y() * c - offset.x() * s;
            const double a = ellipse.radii.x();
            const double b = ellipse.radii.y();
            return along * along * b * b + across * across * a * a <= a * a * b * b;
        }

        /// Whether `point` lies on the same side of the line through `start`
        /// and `end` as `side`, or on that line: the part of a filled arc its
        /// chord closes off.
        bool besideChord(const Point2d& point, const Point2d& start, const Point2d& end, const Point2d& side) {
            const auto cross = [&](const Point2d& p) {
                return (end - start).x() * (p - start).y() - (end - start).y() * (p - start).x();
            };
            return cross(point) * cross(side) >= 0.0;
        }

        /// Whether `point` lies within `reach` of an edge of `shape`, each loop
        /// joined back to its start when `closed`.
        bool nearEdges(const Point2d& point, const geo::BRep2d& shape, double reach, bool closed = false) {
            for (const auto& loop : shape.loops) {
                for (const auto& edge : loop.edges) {
                    const bool hit = qicad::visit(
                        [&](const auto& e) {
                            using T = std::decay_t<decltype(e)>;
                            if constexpr (std::is_same_v<T, geo::Line2d>) {
                                return nearSegment(point, e.start, e.end, reach);
                            } else if constexpr (std::is_same_v<T, geo::Arc2d>) {
                                return nearCircularArc(point, e, reach);
                            } else if constexpr (std::is_same_v<T, geo::EllipseArc2d>) {
                                return nearEllipseArc(point, e, reach);
                            } else if constexpr (std::is_same_v<T, geo::OffsetCurve2d>) {
                                return (geo::BRep2d::pointAlong(edge, geo::BRep2d::placeNearest(edge, point)) - point).magnitude() <= reach;
                            } else {
                                return nearBezier(point, e, reach);
                            }
                        },
                        edge);
                    if (hit) {
                        return true;
                    }
                }
                if (closed && !loop.edges.empty() &&
                    nearSegment(point, geo::BRep2d::endPoint(loop.edges.back()), geo::BRep2d::startPoint(loop.edges.front()), reach)) {
                    return true;
                }
            }
            return false;
        }

        /// Whether `point` lies inside `shape`, each loop closed, by the
        /// even-odd rule.  Lines are followed exactly and curved edges through
        /// evenly spaced points along them.
        bool insideEdges(const Point2d& point, const geo::BRep2d& shape) {
            constexpr int samples = 64;
            bool inside = false;
            for (const auto& loop : shape.loops) {
                std::vector<Point2d> corners;
                for (const auto& edge : loop.edges) {
                    qicad::visit(
                        [&](const auto& e) {
                            using T = std::decay_t<decltype(e)>;
                            if constexpr (std::is_same_v<T, geo::Line2d>) {
                                corners.push_back(e.start);
                            } else if constexpr (std::is_same_v<T, geo::Bezier2d> || std::is_same_v<T, geo::OffsetCurve2d>) {
                                for (int i = 0; i < samples; ++i) {
                                    corners.push_back(e.pointAt(static_cast<double>(i) / samples));
                                }
                            } else {
                                for (int i = 0; i < samples; ++i) {
                                    corners.push_back(e.pointAt(e.start + e.sweep * (static_cast<double>(i) / samples)));
                                }
                            }
                        },
                        edge);
                }
                // A loop left open is closed back to its start.
                if (!loop.edges.empty() && !loop.closed()) {
                    corners.push_back(geo::BRep2d::endPoint(loop.edges.back()));
                }
                for (std::size_t i = 0, j = corners.size() - 1; i < corners.size(); j = i++) {
                    const Point2d& a = corners[i];
                    const Point2d& b = corners[j];
                    if ((a.y() > point.y()) != (b.y() > point.y()) && point.x() < (b.x() - a.x()) * (point.y() - a.y()) / (b.y() - a.y()) + a.x()) {
                        inside = !inside;
                    }
                }
            }
            return inside;
        }

        /// Whether `point` lies within `reach` of the outline of `shape`, or
        /// anywhere inside it when `filled`.  A filled arc or elliptical arc
        /// is the part of its circle or ellipse its chord closes off, and a
        /// filled path is closed back to its start.
        template <class Shape>
        bool hitsShape(const Point2d& point, const Shape& shape, double reach, bool filled) {
            return qicad::visit(
                [&](const auto& s) {
                    using T = std::decay_t<decltype(s)>;
                    if constexpr (std::is_same_v<T, geo::Line2d>) {
                        return nearSegment(point, s.start, s.end, reach);
                    } else if constexpr (std::is_same_v<T, geo::BRep2d>) {
                        return (filled && insideEdges(point, s)) || nearEdges(point, s, reach, filled);
                    } else if constexpr (std::is_same_v<T, geo::Arc2d>) {
                        return (filled && (point - s.center).magnitude() <= s.radius && besideChord(point, s.startPoint(), s.endPoint(), s.midPoint())) ||
                               nearCircularArc(point, s, reach);
                    } else if constexpr (std::is_same_v<T, geo::Circle2d>) {
                        const double distance = (point - s.center).magnitude();
                        return (filled && distance <= s.radius) || std::abs(distance - s.radius) <= reach;
                    } else if constexpr (std::is_same_v<T, geo::Box2d>) {
                        const Point2d low = s.min();
                        const Point2d high = s.max();
                        const Point2d corners[] = {low, {high.x(), low.y()}, high, {low.x(), high.y()}};
                        return (filled && s.contains(point)) ||
                               std::ranges::any_of(std::views::iota(0, 4), [&](int i) { return nearSegment(point, corners[i], corners[(i + 1) % 4], reach); });
                    } else if constexpr (std::is_same_v<T, geo::RoundBox2d>) {
                        return (filled && s.contains(point)) || nearEdges(point, s.brep(), reach);
                    } else if constexpr (std::is_same_v<T, geo::Bezier2d>) {
                        return nearBezier(point, s, reach);
                    } else if constexpr (std::is_same_v<T, geo::Ellipse2d>) {
                        const geo::EllipseArc2d whole{s.center, s.radii, s.rotation, {}, geo::Angled::degrees(360.0)};
                        return (filled && insideEllipse(point, s)) || nearEllipseArc(point, whole, reach);
                    } else {
                        return (filled && insideEllipse(point, s.ellipse()) &&
                                besideChord(point, s.startPoint(), s.endPoint(), s.pointAt(s.start + s.sweep / 2.0))) ||
                               nearEllipseArc(point, s, reach);
                    }
                },
                shape);
        }

        /// `point` taken back through `matrix`, into the frame it places, or
        /// nothing when the matrix flattens the plane and has no inverse.
        std::optional<Point2d> localPoint(const Matrix3x3d& matrix, const Point2d& point) {
            const auto inverse = matrix.inverse();
            if (!inverse) {
                return std::nullopt;
            }
            return geo::transformPoint(*inverse, point);
        }

        /// The closed outline through `corners`.
        geo::BRep2d closedOutline(std::initializer_list<Point2d> corners) {
            geo::BRep2d::Loop loop;
            for (auto a = corners.begin(); a != corners.end(); ++a) {
                loop.edges.emplace_back(geo::Line2d{*a, a + 1 == corners.end() ? *corners.begin() : *(a + 1)});
            }
            return geo::BRep2d{{loop}};
        }

        /// The frame a sheet pin's prototype shape is drawn in, in the pin's
        /// own frame: scaled by its text height (see SchematicStyles::sheetPins).
        Matrix3x3d sheetPinFrame(const schematic::SheetPin& pin) {
            return geo::scaleMatrix<2>(pin.text.font.height.value_or(0.0));
        }

        /// The prototype graphics of `pin`'s shape, or none.
        const std::vector<schematic::ShapeItem>* sheetPinPrototypes(const schematic::SheetPin& pin, const Environment& environment) {
            const auto found = environment.stylesheet->schematic.sheetPins.find(pin.shape);
            return found == environment.stylesheet->schematic.sheetPins.end() ? nullptr : &found->second;
        }

        using detail::PadOutline;

        /// Whether `point`, in the pad's own frame, lies on `pad`.
        ///
        /// The format describes these members' layout but not their meaning,
        /// so these are this library's readings: a rounded rectangle's corners
        /// are rounded to `roundrectRratio` times its smaller side; a chamfer
        /// cuts each corner named by `chamfer` back `chamferRatio` times the
        /// smaller side along both edges; a trapezoid's side at -y is
        /// `rectangleDelta.y()` wider than `size.x()` and its side at +y that
        /// much narrower, and its side at -x is `rectangleDelta.x()` taller
        /// than `size.y()` and its side at +x that much shorter; and a custom
        /// pad is its primitives and its anchor (see detail::PadAnchor).
        bool onPad(const Point2d& point, const PadOutline& pad, const Environment& environment) {
            const Vector2d p = point - pad.offset;
            const Vector2d half = pad.size / 2.0;
            const double smaller = std::min(pad.size.x(), pad.size.y());
            const Box2d box{half * -1.0, half};
            switch (pad.shape) {
                case board::PadShape::Circle:
                    return p.magnitude() <= half.x();
                case board::PadShape::Oval:
                    return geo::RoundBox2d{box, smaller / 2.0}.contains(p);
                case board::PadShape::Trapezoid: {
                    const Vector2d d = pad.rectangleDelta / 2.0;
                    const auto outline = closedOutline(
                        {{-half.x() - d.y(), -half.y() - d.x()},
                         {half.x() + d.y(), -half.y() + d.x()},
                         {half.x() - d.y(), half.y() - d.x()},
                         {-half.x() + d.y(), half.y() + d.x()}});
                    return insideEdges(p, outline) || nearEdges(p, outline, 0.0, true);
                }
                case board::PadShape::Custom:
                    return (pad.anchor == detail::PadAnchor::Circle ? p.magnitude() <= half.x() : box.contains(p)) ||
                           std::ranges::any_of(*pad.primitives, [&](const auto& primitive) {
                               const auto* graphic = qicad::getIf<board::ShapeItem>(&primitive);
                               return graphic && graphic->hitTest(environment, Point3d(Point2d(p), 1.0));
                           });
                case board::PadShape::Rectangle:
                case board::PadShape::RoundRectangle:
                    break;
            }
            const double radius = pad.shape == board::PadShape::RoundRectangle ? std::clamp(pad.roundrectRratio, 0.0, 0.5) * smaller : 0.0;
            if (!geo::RoundBox2d{box, radius}.contains(p)) {
                return false;
            }
            const double cut = std::clamp(pad.chamferRatio, 0.0, 0.5) * smaller;
            const auto cutAway = [&](bool chamfered, double sx, double sy) {
                return chamfered && cut > 0.0 && sx * p.x() + sy * p.y() > half.x() + half.y() - cut;
            };
            // y grows downward, so the top corners are at -y.
            return !(cutAway(pad.chamfer.topLeft, -1, -1) || cutAway(pad.chamfer.topRight, 1, -1) || cutAway(pad.chamfer.bottomLeft, -1, 1) ||
                     cutAway(pad.chamfer.bottomRight, 1, 1));
        }

        using detail::layerOutline;
        using detail::padOutline;

        /// The box, in the pad's own frame, around every point onPad() finds
        /// on `pad`.
        Result<Box2d> padOutlineBox(const PadOutline& pad, const Environment& environment) {
            Vector2d half = pad.size / 2.0;
            if (pad.shape == board::PadShape::Circle) {
                half = Vector2d{half.x(), half.x()};
            } else if (pad.shape == board::PadShape::Trapezoid) {
                half += Vector2d{std::abs(pad.rectangleDelta.y()), std::abs(pad.rectangleDelta.x())} / 2.0;
            }
            Bounds bounds;
            bounds.add(Box2d{pad.offset - half, pad.offset + half});
            if (pad.shape == board::PadShape::Custom) {
                for (const auto& primitive : *pad.primitives) {
                    if (const auto* graphic = qicad::getIf<board::ShapeItem>(&primitive)) {
                        const auto box = graphic->boundingBox(environment);
                        if (!box) {
                            return box;
                        }
                        bounds.add(Box2d{box->start + pad.offset, box->end + pad.offset});
                    }
                }
            }
            return bounds.box();
        }

        /// Whether `point` lies in `box` (never, when there is none).
        bool inBox(const Result<Box2d>& box, const Point2d& point) {
            return box && box->contains(point);
        }

        /// The plane point named by homogeneous hit-test coordinates; one at
        /// infinity (w = 0) is left infinite, so lies on nothing.
        Point2d planar(const Point3d& point) {
            return point.first<2>() / point.z();
        }

    }  // namespace

    detail::FramedText detail::framedText(const qicad::Text& text, const geo::Box2d& frame, const geo::RigidTransform& placement,
                                          const std::optional<Margins>& margins) {
        PlacedText placed = qicad::framedText(text, frame, placement, margins);
        return {std::move(placed.text), placed.placement};
    }

    // --- Board ------------------------------------------------------------------
    //
    // A positioned item gives its box and hit test in its own frame, which
    // PositionedItem places on the board.

    Result<Box2d> board::ShapeItem::_localBoundingBox(const Environment&) const {
        const Box2d box = qicad::visit([](const auto& s) { return Box2d{s.boundingBox()}; }, shape);
        return widened(box, halfWidth(stroke));
    }

    Result<Box2d> board::ShapeItem::boundingBox(const Environment& environment) const {
        if (const auto* circle = qicad::getIf<geo::Circle2d>(&shape)) {
            const Point2d center = geo::transformPoint(position().matrix(), circle->center);
            return widened(geo::Circle2d{center, circle->radius}.boundingBox(), halfWidth(stroke));
        }
        return PlacedItem::boundingBox(environment);
    }

    namespace {

        /// `text` as shown on `layer` (see detail::shownText()), `LAYER`
        /// that layer.
        qicad::Text shownOn(qicad::Text text, const std::string& layer, const Environment& environment) {
            text.text = detail::shownText(text.text, environment, {{"LAYER", layer}});
            return text;
        }

    }  // namespace

    Result<Box2d> board::TextItem::_localBoundingBox(const Environment& environment) const {
        return PlacedText{shownOn(text, layer(), environment), {}}.drawnBox(environment.fontPaths, environment.useSystemFonts);
    }

    Result<std::vector<geo::Polygon2d>> board::TextItem::polygons(const Environment& environment) const {
        return PlacedText{shownOn(text, layer(), environment), position()}.polygons(environment.fontPaths, environment.useSystemFonts);
    }

    Result<geo::BRep2d> board::TextItem::brep(const Environment& environment) const {
        return PlacedText{shownOn(text, layer(), environment), position()}.brep(environment.fontPaths, environment.useSystemFonts);
    }

    Result<Box2d> board::TextBoxItem::_localBoundingBox(const Environment&) const {
        return widened(localFrameBox(*this), border.value_or(true) ? halfWidth(stroke) : 0.0);
    }

    Result<std::vector<geo::Polygon2d>> board::TextBoxItem::polygons(const Environment& environment) const {
        return framedText(shownOn(text, layer(), environment), localFrameBox(*this), position(), margins).polygons(environment.fontPaths, environment.useSystemFonts);
    }

    detail::FramedText detail::textBoxText(const board::TextBoxItem& box, const Environment& environment) {
        PlacedText placed = qicad::framedText(shownOn(box.text, box.layer(), environment), localFrameBox(box), box.position(), box.margins);
        return {std::move(placed.text), placed.placement};
    }

    Result<geo::BRep2d> board::TextBoxItem::brep(const Environment& environment) const {
        return framedText(shownOn(text, layer(), environment), localFrameBox(*this), position(), margins).brep(environment.fontPaths, environment.useSystemFonts);
    }

    Result<Box2d> board::TableCell::_localBoundingBox(const Environment&) const {
        return localFrameBox(*this);
    }

    Result<Box2d> board::TableItem::boundingBox(const Environment& environment) const {
        return tableBox(*this, environment);
    }

    Result<OrientedBox2d> board::TableItem::orientedBoundingBox(const Environment& environment) const {
        return boundingBox(environment).transform([](const Box2d& box) { return box.transformed(Matrix3x3d::identity()); });
    }

    Result<Box2d> board::ImageItem::_localBoundingBox(const Environment&) const {
        return imageBox(data, Point2d{}, scale.value_or(1.0));
    }

    Result<Box2d> board::TargetItem::_localBoundingBox(const Environment&) const {
        return widened(square(Point2d{}, size.value_or(0.0)), std::max(width.value_or(0.0), 0.0) / 2.0);
    }

    namespace {

        /// A barcode's artwork boxes in its own frame (see
        /// BarcodeItem::_localBoundingBox()): its symbol and its text's box,
        /// or, knocked out, the one box around both, widened.  Text that
        /// cannot be laid out is estimated by a band.
        std::vector<Box2d> barcodeFrame(const board::BarcodeItem& stored, const Environment& environment) {
            board::BarcodeItem b = stored;
            if (b.text) {
                b.text = detail::shownText(*b.text, environment, {{"LAYER", b.layer()}});
            }
            const auto text = detail::barcodeText(b, environment);
            std::optional<Box2d> textBox;
            if (text && *text) {
                textBox = (*text)->boundingBox();
            }
            const detail::BarcodeLayout layout = detail::barcodeLayout(b, textBox);
            if (b.knockout.value_or(false)) {
                return {layout.knockout};
            }
            std::vector<Box2d> boxes{layout.symbol};
            if (layout.text) {
                boxes.push_back(*layout.text);
            }
            return boxes;
        }

        /// A polar grid's sweep in degrees, at most a full turn.
        double gridSweep(const board::GridItem& g) {
            return std::clamp(g.extent.value_or(Vector2d{}).y(), 0.0, 360.0);
        }

    }  // namespace

    Result<Box2d> board::BarcodeItem::_localBoundingBox(const Environment& environment) const {
        Bounds bounds;
        for (const auto& box : barcodeFrame(*this, environment)) {
            bounds.add(box);
        }
        return bounds.box();
    }

    Result<Box2d> board::DrillMapItem::_localBoundingBox(const Environment&) const {
        return std::unexpected(Error{ErrorCode::InvalidArgument, "a drill map's extent depends on its board: use Board::drillMapBoundingBox()"});
    }

    /// The grid is turned about its position by its own `angle`.
    Result<Box2d> board::GridItem::_localBoundingBox(const Environment&) const {
        const Vector2d reach = extent.value_or(Vector2d{});
        const Angled turn = angle.value_or(Angled{});
        if (kind == GridKind::Cartesian) {
            return Box2d{Point2d{-reach.x(), -reach.y()}, Point2d{reach.x(), reach.y()}}.transformed(geo::placementRotationMatrix(turn)).boundingBox();
        }
        // The apex, both ends of the sweep, and each axis direction it crosses.
        const double radius = std::max(reach.x(), 0.0);
        const double start = turn.degrees();
        const double sweep = gridSweep(*this);
        Bounds bounds;
        bounds.add(Point2d{});
        const auto toward = [&](double degrees) {
            bounds.add(geo::transformPoint(geo::placementRotationMatrix(Angled::degrees(degrees)), Point2d{radius, 0.0}));
        };
        toward(start);
        toward(start + sweep);
        for (double axis = std::ceil(start / 90.0) * 90.0; axis < start + sweep; axis += 90.0) {
            toward(axis);
        }
        return bounds.box();
    }

    Result<Box2d> board::SegmentItem::_localBoundingBox(const Environment&) const {
        return widened(Box2d{Point2d{}, end}, std::max(width.value_or(0.0), 0.0) / 2.0);
    }

    Result<Box2d> board::TrackArcItem::_localBoundingBox(const Environment&) const {
        return widened(arc.boundingBox(), std::max(width.value_or(0.0), 0.0) / 2.0);
    }

    std::optional<double> board::ViaItem::diameter(const std::string& layer) const {
        if (!padstack) {
            return size;
        }
        std::string name = layer;
        if (padstack->mode == PadstackMode::FrontInnerBack && name != "F.Cu" && name != "B.Cu") {
            name = "Inner";
        }
        // A layer with no record, in either mode, takes the front diameter.
        const auto found = std::ranges::find(padstack->layers, name, &ViaPadstackLayer::name);
        if (found != padstack->layers.end()) {
            return found->diameter;
        }
        if (name != "F.Cu") {
            return diameter("F.Cu");
        }
        return size;
    }

    std::optional<double> board::ViaItem::largestDiameter() const {
        std::optional<double> largest = diameter("F.Cu");
        if (padstack) {
            for (const auto& layer : padstack->layers) {
                largest = std::max(largest.value_or(layer.diameter), layer.diameter);
            }
        }
        return largest;
    }

    Result<Box2d> board::ViaItem::_localBoundingBox(const Environment&) const {
        return square(Point2d{}, largestDiameter().value_or(0.0));
    }

    Result<Box2d> board::ReferencePointItem::_localBoundingBox(const Environment&) const {
        return square(Point2d{}, size.value_or(0.0));
    }

    Result<Box2d> board::ZoneItem::_localBoundingBox(const Environment&) const {
        Bounds bounds;
        for (const auto& polygon : polygons) {
            if (std::ranges::any_of(polygon.shape.loops, [](const auto& loop) { return !loop.edges.empty(); })) {
                bounds.add(polygon.shape.boundingBox());
            }
        }
        return bounds.box();
    }

    Result<Box2d> board::PadItem::_localBoundingBox(const Environment& environment) const {
        // The same outlines _localHitTest() looks in.
        const PadOutline own = padOutline(*this);
        Bounds local;
        if (auto added = local.add(padOutlineBox(own, environment)); !added) {
            return std::unexpected(added.error());
        }
        if (padstack) {
            for (const auto& layer : padstack->layers) {
                if (auto added = local.add(padOutlineBox(layerOutline(layer, own), environment)); !added) {
                    return std::unexpected(added.error());
                }
            }
        }
        return local.box();
    }

    Result<Box2d> board::FootprintInstanceItem::_localBoundingBox(const Environment& stored) const {
        const std::optional<Environment> scoped = detail::footprintScope(*this, stored);
        const Environment& environment = scoped ? *scoped : stored;
        Bounds local;
        const auto addText = [&](const TextAttributes& attributes, const geo::RigidTransform& position) -> Result<void> {
            const qicad::Text text = shownOn(attributes.text, attributes.layer.value_or(layer()), environment);
            if (text.hidden.value_or(false)) {
                return {};
            }
            auto box = PlacedText{text, drawnPlacement(attributes, position, transform().angle)}.drawnBox(environment.fontPaths, environment.useSystemFonts);
            if (!box) {
                // Which text, as the footprint holds it.
                const auto size = [](const std::optional<double>& value) { return value ? std::format("{}", *value) : std::string("none"); };
                return std::unexpected(Error{box.error().code, std::format("the text \"{}\" on {} (size {} by {}): {}", attributes.text.text,
                                                                           attributes.layer.value_or(layer()), size(attributes.text.font.height),
                                                                           size(attributes.text.font.width), box.error().message)});
            }
            return local.add(std::move(box));
        };
        for (const auto& item : footprint.items) {
            Result<void> added;
            qicad::visit(
                [&](const auto& child) {
                    using Child = std::decay_t<decltype(child)>;
                    if constexpr (std::is_same_v<Child, FootprintProperty>) {
                        if (child.drawn()) {
                            added = addText(child.attributes, child.position);
                        }
                    } else if constexpr (std::is_same_v<Child, FootprintText>) {
                        added = addText(child.attributes, child.position);
                    } else if constexpr (std::is_same_v<Child, ShapeItem> || std::is_same_v<Child, TextBoxItem> || std::is_same_v<Child, TableItem> ||
                                         std::is_same_v<Child, PadItem> || std::is_same_v<Child, ZoneItem> || std::is_same_v<Child, ReferencePointItem> ||
                                         std::is_same_v<Child, BarcodeItem>) {
                        added = local.add(child.boundingBox(environment));
                    }
                },
                item);
            if (!added) {
                return std::unexpected(added.error());
            }
        }
        if (local.empty()) {
            return Box2d{};
        }
        return local.box().transformed(geo::scaleMatrix(scale)).boundingBox();
    }

    std::optional<std::optional<Box2d>> detail::footprintTextBox(const board::TextAttributes& attributes, const geo::RigidTransform& position,
                                                                 const board::FootprintInstanceItem& footprint, const Environment& environment) {
        const qicad::Text text = shownOn(attributes.text, attributes.layer.value_or(footprint.layer()), environment);
        if (text.hidden.value_or(false)) {
            return std::nullopt;
        }
        Bounds local;
        if (auto added = local.add(PlacedText{text, board::drawnPlacement(attributes, position, footprint.transform().angle)}.drawnBox(environment.fontPaths, environment.useSystemFonts)); !added) {
            return std::optional<Box2d>{};
        }
        return std::optional<Box2d>(local.empty() ? Box2d{} : local.box());
    }

    // --- Board items with no position of their own ------------------------------

    Result<Box2d> board::DimensionItem::boundingBox(const Environment& environment) const {
        Bounds bounds;
        addPath(bounds, points);
        // The text as drawn: its value, prefix and suffix, where its
        // construction puts it.
        if (const auto drawn = detail::drawnDimensionText(*this)) {
            if (auto added = bounds.add(drawn->boundingBox(environment)); !added) {
                return std::unexpected(added.error());
            }
        }
        return bounds.box();
    }

    Result<OrientedBox2d> board::DimensionItem::orientedBoundingBox(const Environment& environment) const {
        return boundingBox(environment).transform([](const Box2d& box) { return box.transformed(Matrix3x3d::identity()); });
    }

    bool board::DimensionItem::hitTest(const Environment& environment, const Point3d& point) const {
        return inBox(boundingBox(environment), planar(point));
    }

    Result<Box2d> board::ConstraintItem::boundingBox(const Environment&) const {
        return Box2d{};
    }

    Result<OrientedBox2d> board::ConstraintItem::orientedBoundingBox(const Environment&) const {
        return Box2d{}.transformed(Matrix3x3d::identity());
    }

    bool board::ConstraintItem::hitTest(const Environment&, const Point3d&) const {
        return false;
    }

    // --- Schematic --------------------------------------------------------------

    Result<Box2d> schematic::ShapeItem::_localBoundingBox(const Environment&) const {
        const Box2d box = qicad::visit([](const auto& s) { return Box2d{s.boundingBox()}; }, shape);
        return widened(box, halfWidth(stroke));
    }

    Result<Box2d> schematic::TextItem::_localBoundingBox(const Environment& environment) const {
        return aligned(text.measure(environment.fontPaths, environment.useSystemFonts));
    }

    Result<std::vector<geo::Polygon2d>> schematic::TextItem::polygons(const Environment& environment) const {
        return PlacedText{text, position()}.polygons(environment.fontPaths, environment.useSystemFonts);
    }

    Result<Box2d> schematic::TextBoxItem::_localBoundingBox(const Environment&) const {
        return widened(Box2d{{}, size}, halfWidth(stroke));
    }

    Result<std::vector<geo::Polygon2d>> schematic::TextBoxItem::polygons(const Environment& environment) const {
        return framedText(text, Box2d{{}, size}, position(), margins).polygons(environment.fontPaths, environment.useSystemFonts);
    }

    Result<Box2d> schematic::WireItem::boundingBox(const Environment&) const {
        Bounds bounds;
        addPath(bounds, points);
        return widened(bounds.box(), halfWidth(stroke));
    }

    Result<OrientedBox2d> schematic::WireItem::orientedBoundingBox(const Environment& environment) const {
        return boundingBox(environment).transform([](const Box2d& box) { return box.transformed(Matrix3x3d::identity()); });
    }

    Result<Box2d> schematic::JunctionItem::_localBoundingBox(const Environment&) const {
        return square(Point2d{}, std::max(diameter.value_or(0.0), 0.0));
    }

    Result<Box2d> schematic::NoConnectItem::_localBoundingBox(const Environment& environment) const {
        Bounds local;
        for (const auto& prototype : environment.stylesheet->schematic.noConnect) {
            if (auto added = local.add(prototype.boundingBox(environment)); !added) {
                return std::unexpected(added.error());
            }
        }
        return local.box();
    }

    Result<Box2d> schematic::BusEntryItem::_localBoundingBox(const Environment&) const {
        return widened(Box2d{Point2d{}, size.value_or(Point2d{})}, halfWidth(stroke));
    }

    Result<Box2d> schematic::ImageItem::_localBoundingBox(const Environment&) const {
        return imageBox(data, Point2d{}, scale.value_or(1.0));
    }

    schematic::RuleAreaFlags schematic::RuleAreaItem::flags(std::string_view project, std::string_view sheetPath,
                                                            std::optional<std::string_view> variant) const {
        RuleAreaFlags out{excludeFromSimulation.value_or(false), inBom.value_or(true), onBoard.value_or(true), dnp.value_or(false)};
        if (!variant || variant->empty()) {
            return out;
        }
        for (const auto& owner : instances) {
            if (owner.name != project) {
                continue;
            }
            for (const auto& use : owner.paths) {
                if (use.path != sheetPath) {
                    continue;
                }
                for (const auto& each : use.variants) {
                    if (each.name == *variant) {
                        out.excludeFromSimulation = each.excludeFromSimulation.value_or(out.excludeFromSimulation);
                        out.inBom = each.inBom.value_or(out.inBom);
                        out.dnp = each.dnp.value_or(out.dnp);
                    }
                }
            }
        }
        return out;
    }

    Result<Box2d> schematic::RuleAreaItem::boundingBox(const Environment& environment) const {
        return boundary.boundingBox(environment);
    }

    Result<OrientedBox2d> schematic::RuleAreaItem::orientedBoundingBox(const Environment& environment) const {
        return boundingBox(environment).transform([](const Box2d& box) { return box.transformed(Matrix3x3d::identity()); });
    }

    Result<Box2d> schematic::SheetPin::_localBoundingBox(const Environment& environment) const {
        Bounds bounds;
        if (auto added = bounds.add(text.measure(environment.fontPaths, environment.useSystemFonts)); !added) {
            return std::unexpected(added.error());
        }
        if (const auto* prototypes = sheetPinPrototypes(*this, environment)) {
            const Matrix3x3d frame = sheetPinFrame(*this);
            for (const auto& prototype : *prototypes) {
                const auto box = prototype.boundingBox(environment);
                if (!box) {
                    return box;
                }
                bounds.add(box->transformed(frame));
            }
        }
        return bounds.box();
    }

    Result<Box2d> schematic::SheetItem::_localBoundingBox(const Environment&) const {
        return widened(Box2d{{}, size}, halfWidth(stroke));
    }

    Result<Box2d> schematic::SymbolInstanceItem::_localBoundingBox(const Environment&) const {
        return std::unexpected(Error{ErrorCode::InvalidArgument, "a placed symbol's artwork is in its definition, which the item does not hold"});
    }

    Result<Box2d> schematic::TableCell::_localBoundingBox(const Environment&) const {
        return Box2d{{}, size};
    }

    Result<Box2d> schematic::TableItem::boundingBox(const Environment& environment) const {
        return tableBox(*this, environment);
    }

    Result<OrientedBox2d> schematic::TableItem::orientedBoundingBox(const Environment& environment) const {
        return boundingBox(environment).transform([](const Box2d& box) { return box.transformed(Matrix3x3d::identity()); });
    }

    // --- Hit testing ------------------------------------------------------------

    bool board::ShapeItem::_localHitTest(const Environment&, const Point3d& point) const {
        const bool filled = fill && fill->type && *fill->type != FillType::None;
        return hitsShape(planar(point), shape, halfWidth(stroke), filled);
    }

    bool board::TextItem::_localHitTest(const Environment& environment, const Point3d& point) const {
        const auto box = shownOn(text, layer(), environment).measure(environment.fontPaths, environment.useSystemFonts);
        return box && box->contains(planar(point));
    }

    bool board::TextBoxItem::_localHitTest(const Environment& environment, const Point3d& point) const {
        if (points.empty()) {
            return inBox(_localBoundingBox(environment), planar(point));
        }
        // A turned box is held as its corners, in board coordinates.
        const Point2d onBoard = geo::transformPoint(position().matrix(), planar(point));
        const double reach = border.value_or(true) ? halfWidth(stroke) : 0.0;
        return insidePath(onBoard, points) || nearPath(onBoard, points, reach, true);
    }

    bool board::TableCell::_localHitTest(const Environment&, const Point3d& point) const {
        if (points.empty()) {
            return localFrameBox(*this).contains(planar(point));
        }
        // A turned cell is held as its corners, in board coordinates.
        const Point2d onBoard = geo::transformPoint(position().matrix(), planar(point));
        return insidePath(onBoard, points) || nearPath(onBoard, points, 0.0, true);
    }

    bool board::TableItem::hitTest(const Environment& environment, const Point3d& point) const {
        const double margin = tableMargin(*this);
        const Point2d p = planar(point);
        return std::ranges::any_of(cells, [&](const TableCell& cell) {
            if (cell.points.empty()) {
                return widened(localFrameBox(cell), margin).transformed(cell.position().matrix()).contains(p);
            }
            return cell.hitTest(environment, point) || nearPath(p, cell.points, margin, true);
        });
    }

    bool board::ImageItem::_localHitTest(const Environment& environment, const Point3d& point) const {
        return inBox(_localBoundingBox(environment), planar(point));
    }

    bool board::TargetItem::_localHitTest(const Environment&, const Point3d& point) const {
        // The format names the target's shape but does not draw it; this
        // library takes it as two strokes across the square of side `size`,
        // through the middles of its sides for `plus` and its corners for `x`.
        const Point2d p = planar(point);
        const double half = size.value_or(0.0) / 2.0;
        const double reach = std::max(width.value_or(0.0), 0.0) / 2.0;
        if (shape == TargetShape::Plus) {
            return nearSegment(p, {-half, 0.0}, {half, 0.0}, reach) || nearSegment(p, {0.0, -half}, {0.0, half}, reach);
        }
        return nearSegment(p, {-half, -half}, {half, half}, reach) || nearSegment(p, {-half, half}, {half, -half}, reach);
    }

    bool board::BarcodeItem::_localHitTest(const Environment& environment, const Point3d& point) const {
        return std::ranges::any_of(barcodeFrame(*this, environment), [&](const Box2d& box) { return box.contains(planar(point)); });
    }

    bool board::DrillMapItem::_localHitTest(const Environment&, const Point3d&) const {
        return false;
    }

    bool board::GridItem::_localHitTest(const Environment&, const Point3d& point) const {
        const Point2d local = geo::transformPoint(geo::placementRotationMatrix(-angle.value_or(Angled{})), planar(point));
        const Vector2d reach = extent.value_or(Vector2d{});
        if (kind == GridKind::Cartesian) {
            return std::abs(local.x()) <= reach.x() && std::abs(local.y()) <= reach.y();
        }
        if (local.magnitude() > reach.x()) {
            return false;
        }
        // Positive angles turn x away from y.
        double degrees = std::atan2(-local.y(), local.x()) * 180.0 / std::numbers::pi;
        if (degrees < 0.0) {
            degrees += 360.0;
        }
        return degrees <= gridSweep(*this) || local == Point2d{};
    }

    bool board::SegmentItem::_localHitTest(const Environment&, const Point3d& point) const {
        return nearSegment(planar(point), Point2d{}, end, std::max(width.value_or(0.0), 0.0) / 2.0);
    }

    bool board::TrackArcItem::_localHitTest(const Environment&, const Point3d& point) const {
        return nearCircularArc(planar(point), arc, std::max(width.value_or(0.0), 0.0) / 2.0);
    }

    bool board::ViaItem::_localHitTest(const Environment&, const Point3d& point) const {
        return planar(point).magnitude() <= std::max(largestDiameter().value_or(0.0), 0.0) / 2.0;
    }

    bool board::ReferencePointItem::_localHitTest(const Environment& environment, const Point3d& point) const {
        return inBox(_localBoundingBox(environment), planar(point));
    }

    bool board::ZoneItem::_localHitTest(const Environment&, const Point3d& point) const {
        const Point2d p = planar(point);
        return std::ranges::any_of(polygons, [&](const auto& polygon) { return insideEdges(p, polygon.shape) || nearEdges(p, polygon.shape, 0.0, true); });
    }

    bool board::PadItem::_localHitTest(const Environment& environment, const Point3d& point) const {
        const Point2d local = planar(point);
        const PadOutline own = padOutline(*this);
        if (onPad(local, own, environment)) {
            return true;
        }
        return padstack &&
               std::ranges::any_of(padstack->layers, [&](const PadstackLayer& layer) { return onPad(local, layerOutline(layer, own), environment); });
    }

    bool board::FootprintInstanceItem::_localHitTest(const Environment& stored, const Point3d& point) const {
        const auto unscale = geo::scaleMatrix(scale).inverse();
        if (!unscale) {
            return false;
        }
        const Point3d local = *unscale * point;
        const Point2d unscaled = planar(local);
        const std::optional<Environment> scoped = detail::footprintScope(*this, stored);
        const Environment& environment = scoped ? *scoped : stored;
        const auto textHit = [&](const TextAttributes& attributes, const geo::RigidTransform& position) {
            const qicad::Text text = shownOn(attributes.text, attributes.layer.value_or(layer()), environment);
            if (text.hidden.value_or(false)) {
                return false;
            }
            const auto box = PlacedText{text, drawnPlacement(attributes, position, transform().angle)}.measure(environment.fontPaths, environment.useSystemFonts);
            return box && box->contains(unscaled);
        };
        return std::ranges::any_of(footprint.items, [&](const FootprintItem& item) {
            return qicad::visit(
                [&](const auto& child) {
                    using Child = std::decay_t<decltype(child)>;
                    if constexpr (std::is_same_v<Child, FootprintProperty>) {
                        return child.drawn() && textHit(child.attributes, child.position);
                    } else if constexpr (std::is_same_v<Child, FootprintText>) {
                        return textHit(child.attributes, child.position);
                    } else if constexpr (std::is_base_of_v<qicad::Item, Child>) {
                        return child.hitTest(environment, local);
                    } else {
                        return false;
                    }
                },
                item);
        });
    }

    bool schematic::ShapeItem::_localHitTest(const Environment&, const Point3d& point) const {
        return hitsShape(planar(point), shape, halfWidth(stroke), fill && fill->type && *fill->type != FillType::None);
    }

    bool schematic::TextItem::_localHitTest(const Environment& environment, const Point3d& point) const {
        const auto box = text.measure(environment.fontPaths, environment.useSystemFonts);
        return box && box->contains(planar(point));
    }

    bool schematic::TextBoxItem::_localHitTest(const Environment&, const Point3d& point) const {
        return widened(Box2d{{}, size}, halfWidth(stroke)).contains(planar(point));
    }

    bool schematic::WireItem::hitTest(const Environment&, const Point3d& point) const {
        return nearPath(planar(point), points, halfWidth(stroke), false);
    }

    bool schematic::JunctionItem::_localHitTest(const Environment&, const Point3d& point) const {
        return planar(point).magnitude() <= std::max(diameter.value_or(0.0), 0.0) / 2.0;
    }

    bool schematic::NoConnectItem::_localHitTest(const Environment& environment, const Point3d& point) const {
        return inBox(_localBoundingBox(environment), planar(point));
    }

    bool schematic::BusEntryItem::_localHitTest(const Environment&, const Point3d& point) const {
        return nearSegment(planar(point), Point2d{}, size.value_or(Point2d{}), halfWidth(stroke));
    }

    bool schematic::ImageItem::_localHitTest(const Environment& environment, const Point3d& point) const {
        return inBox(_localBoundingBox(environment), planar(point));
    }

    bool schematic::RuleAreaItem::hitTest(const Environment&, const Point3d& point) const {
        const auto* path = qicad::getIf<geo::BRep2d>(&boundary.shape);
        const auto local = localPoint(boundary.position().matrix(), planar(point));
        return path && local && (insideEdges(*local, *path) || nearEdges(*local, *path, halfWidth(boundary.stroke), true));
    }

    bool schematic::SheetPin::_localHitTest(const Environment& environment, const Point3d& point) const {
        const Point2d p = planar(point);
        if (const auto box = text.measure(environment.fontPaths, environment.useSystemFonts); box && box->contains(p)) {
            return true;
        }
        const auto* prototypes = sheetPinPrototypes(*this, environment);
        const auto local = localPoint(sheetPinFrame(*this), p);
        return prototypes && local && std::ranges::any_of(*prototypes, [&](const ShapeItem& prototype) {
                   return hitsShape(*local, prototype.shape, halfWidth(prototype.stroke), true);
               });
    }

    bool schematic::SheetItem::_localHitTest(const Environment&, const Point3d& point) const {
        return widened(Box2d{{}, size}, halfWidth(stroke)).contains(planar(point));
    }

    bool schematic::SymbolInstanceItem::_localHitTest(const Environment&, const Point3d&) const {
        return false;
    }

    bool schematic::TableCell::_localHitTest(const Environment&, const Point3d& point) const {
        return Box2d{{}, size}.contains(planar(point));
    }

    bool schematic::TableItem::hitTest(const Environment&, const Point3d& point) const {
        const double margin = tableMargin(*this);
        return std::ranges::any_of(cells, [&](const TableCell& cell) {
            return widened(placedBox(cell.position(), cell.size), margin).contains(planar(point));
        });
    }

    // --- Worksheet --------------------------------------------------------------

    Result<Box2d> worksheet::GeometryItem::boundingBox(const Setup& setup, const Vector2d& page) const {
        const auto resolve = [&](const Point2d& point, Anchor corner, std::int64_t copy) {
            return resolveCoordinate(Coordinate{point.x(), point.y(), corner}, setup, page, copy, incrementX.value_or(0.0), incrementY.value_or(0.0));
        };
        // A bitmap's box about the origin, decoded once for every copy.
        Box2d bitmap;
        if (const auto* shape = qicad::getIf<Bitmap>(&geometry)) {
            const auto box = imageBox(shape->data, Point2d{}, shape->scale.value_or(1.0));
            if (!box) {
                return std::unexpected(box.error());
            }
            bitmap = *box;
        }
        Bounds bounds;
        for (std::int64_t copy = 0; copy < copies(*this); ++copy) {
            Bounds item;
            std::vector<Point2d> positions;
            qicad::visit(
                [&](const auto& shape) {
                    using Shape = std::decay_t<decltype(shape)>;
                    if constexpr (std::is_same_v<Shape, Line> || std::is_same_v<Shape, Rectangle>) {
                        const auto& ends = [&]() -> const auto& {
                            if constexpr (std::is_same_v<Shape, Line>) {
                                return shape.line;
                            } else {
                                return shape.box;
                            }
                        }();
                        positions = {resolve(ends.start, anchor, copy), resolve(ends.end, endAnchor, copy)};
                        const double width = std::max(shape.lineWidth.value_or(setup.lineWidth), 0.0);
                        item.add(widened(Box2d{positions[0], positions[1]}, width / 2.0));
                    } else if constexpr (std::is_same_v<Shape, Polygon>) {
                        const geo::RigidTransform placement = shape.placement.value_or(geo::RigidTransform{});
                        const geo::RigidTransform placed{resolve(placement.position, anchor, copy), placement.angle};
                        positions = {placed.position};
                        Bounds contours;
                        for (const auto& contour : shape.contours) {
                            for (const auto& point : contour.points) {
                                contours.add(geo::transformPoint(placed.matrix(), point));
                            }
                        }
                        if (!contours.empty()) {
                            item.add(widened(contours.box(), std::max(shape.lineWidth.value_or(0.0), 0.0) / 2.0));
                        } else {
                            item.add(placed.position);
                        }
                    } else {
                        positions = {resolve(shape.position.value_or(Point2d{}), anchor, copy)};
                        item.add(Box2d{bitmap.start + positions[0], bitmap.end + positions[0]});
                    }
                },
                geometry);
            const bool drawn = copy == 0 || std::ranges::all_of(positions, [&](const Point2d& p) { return onUsablePage(p, setup, page); });
            if (!drawn) {
                continue;
            }
            bounds.add(item.box());
        }
        return bounds.box();
    }

    Result<Box2d> worksheet::TextItem::boundingBox(const Setup& setup, const Vector2d& page, const std::vector<fs::path>& fontPaths,
                                                   bool useSystemFonts) const {
        Bounds bounds;
        for (const auto& placed : drawnCopies(*this, setup, page)) {
            const auto box = placed.measure(fontPaths, useSystemFonts);
            if (!box) {
                return std::unexpected(box.error());
            }
            bounds.add(*box);
        }
        return bounds.box();
    }

    Result<std::vector<geo::Polygon2d>> worksheet::TextItem::polygons(const Setup& setup, const Vector2d& page, const std::vector<fs::path>& fontPaths,
                                                                           bool useSystemFonts) const {
        return outlines(drawnCopies(*this, setup, page), fontPaths, useSystemFonts);
    }

    // --- Drill maps ---------------------------------------------------------------

    namespace {

        std::int64_t nanometres(double mm) {
            return std::llround(mm * 1e6);
        }

        /// The copper ordinal of a layer in a drill-symbol key: F.Cu 0, InN.Cu N
        /// and B.Cu 31.
        std::int64_t copperOrdinal(const std::optional<std::string>& layer) {
            if (layer == "F.Cu") {
                return 0;
            }
            if (layer == "B.Cu") {
                return 31;
            }
            if (!layer || !layer->starts_with("In") || !layer->ends_with(".Cu")) {
                return 0;
            }
            return std::strtoll(layer->c_str() + 2, nullptr, 10);
        }

        /// A hole a drill map can mark, in board coordinates before its offset.
        struct DrillHole {
            Point2d at;
            /// The hole's own frame and its width and height, for a slot.
            std::optional<std::pair<Matrix3x3d, Vector2d>> slot;
            board::DrillMapSpan span;
            double diameter = 0.0;  ///< The smallest drill dimension.
            bool plated = true;
            int operation = 0;  ///< Primary, secondary (backdrill) or tertiary.
            int function = 0;   ///< The `|a` code of a drill-symbol key.
            /// The effective protection flags of a drill-symbol key.
            std::string protection = "00000000";
            const board::PadItem* pad = nullptr;
            /// A via's primary drill, whose post-machining is in its key.
            const board::ViaItem* via = nullptr;
        };

        /// `(drill_symbol_profile ...)`, as far as marks are drawn from it.
        struct SymbolProfile {
            std::vector<std::string> groupBy{"size", "slot", "plating", "span", "operation", "post_machining"};
            std::string defaultMarks = "shapes_then_letters";
            double width = 0.15;
            bool freeze = true;
            std::vector<std::pair<std::string, std::string>> assignments;  ///< Key, then mark text.
        };

        SymbolProfile symbolProfile(const board::Content& board) {
            SymbolProfile profile;
            if (!board.setup) {
                return profile;
            }
            const auto atoms = [](const sexpr::List& l) {
                std::vector<std::string> out;
                for (const auto& a : l.args) {
                    if (a.isAtom()) {
                        out.push_back(a.atom().value);
                    }
                }
                return out;
            };
            for (const auto& kept : board.setup->extra) {
                const auto& node = detail::nodeOf(kept);
                if (!node.isList() || node.list().head != "drill_symbol_profile") {
                    continue;
                }
                for (const auto& n : node.list().args) {
                    if (!n.isList()) {
                        continue;
                    }
                    const auto& member = n.list();
                    const auto values = atoms(member);
                    if (member.head == "group_by") {
                        profile.groupBy = values;
                    } else if (member.head == "default_marks" && values.size() == 1) {
                        profile.defaultMarks = values[0];
                    } else if (member.head == "width" && values.size() == 1) {
                        profile.width = std::strtod(values[0].c_str(), nullptr);
                    } else if (member.head == "freeze_assignments" && values.size() == 1) {
                        profile.freeze = values[0] == "yes";
                    } else if (member.head == "assignment") {
                        std::string key;
                        std::string mark;
                        for (const auto& part : member.args) {
                            if (part.isList() && part.list().head == "key" && !atoms(part.list()).empty()) {
                                key = atoms(part.list())[0];
                            } else if (part.isList() && part.list().head == "mark") {
                                for (const auto& word : atoms(part.list())) {
                                    mark += (mark.empty() ? "" : " ") + word;
                                }
                            }
                        }
                        profile.assignments.emplace_back(std::move(key), std::move(mark));
                    }
                }
            }
            return profile;
        }

        /// One side's post-machining in a drill-symbol key: mode, size and
        /// depth in nanometres, and angle in tenths of a degree.
        std::string machiningTuple(const std::optional<board::PostMachining>& m) {
            if (!m) {
                return "1:0:0:0";
            }
            const int mode = m->kind == board::PostMachiningKind::Counterbore ? 2 : 3;
            return std::to_string(mode) + ":" + std::to_string(nanometres(m->size.value_or(0.0))) + ":" + std::to_string(nanometres(m->depth.value_or(0.0))) +
                   ":" + std::to_string(std::llround(m->angle.value_or(Angled{}).degrees() * 10.0));
        }

        /// The stable group identity of a hole under `profile`.
        std::string symbolKey(const DrillHole& hole, const SymbolProfile& profile) {
            static constexpr std::array<std::string_view, 8> order = {"size",      "slot",          "plating",    "span",
                                                                      "operation", "hole_function", "protection", "post_machining"};
            std::string key = "v1";
            for (const auto name : order) {
                if (std::ranges::find(profile.groupBy, name) == profile.groupBy.end()) {
                    continue;
                }
                if (name == "size") {
                    key += "|d" + std::to_string(nanometres(hole.diameter));
                } else if (name == "slot") {
                    key +=
                        hole.slot ? "|s" + std::to_string(nanometres(hole.slot->second.x())) + "x" + std::to_string(nanometres(hole.slot->second.y())) : "|s-";
                } else if (name == "plating") {
                    key += hole.plated ? "|p1" : "|p0";
                } else if (name == "span") {
                    key += "|L" + std::to_string(copperOrdinal(hole.span.startLayer)) + "-" + std::to_string(copperOrdinal(hole.span.endLayer));
                } else if (name == "operation") {
                    key += "|k" + std::to_string(hole.operation);
                } else if (name == "hole_function") {
                    key += "|a" + std::to_string(hole.function);
                } else if (name == "protection") {
                    key += "|r" + hole.protection;
                } else {
                    key += "|m" + machiningTuple(hole.pad ? hole.pad->frontPostMachining : hole.via ? hole.via->frontPostMachining : std::nullopt) + "/" +
                           machiningTuple(hole.pad ? hole.pad->backPostMachining : hole.via ? hole.via->backPostMachining : std::nullopt);
                }
            }
            return key;
        }

        /// The `n`th letter mark: A to Z, then AA, AB, ... ZZ, then `?`.
        std::string letters(std::size_t n) {
            if (n >= 26 + 26 * 26) {
                return "?";
            }
            if (n < 26) {
                return std::string(1, static_cast<char>('A' + n));
            }
            n -= 26;
            return std::string{static_cast<char>('A' + n / 26), static_cast<char>('A' + n % 26)};
        }

        /// Each group's mark, by key: `shape N`, `letter S` or `size_text`.
        std::map<std::string, std::string> assignMarks(const std::vector<DrillHole>& holes, const SymbolProfile& profile) {
            struct Group {
                std::string key;
                bool plated;
                std::int64_t diameter;
            };

            std::vector<Group> groups;
            for (const auto& hole : holes) {
                std::string key = symbolKey(hole, profile);
                if (std::ranges::none_of(groups, [&](const Group& g) { return g.key == key; })) {
                    groups.push_back(Group{std::move(key), hole.plated, nanometres(hole.diameter)});
                }
            }
            std::map<std::string, std::string> marks;
            std::set<std::string> reserved;
            if (profile.freeze) {
                for (const auto& [key, mark] : profile.assignments) {
                    if (std::ranges::any_of(groups, [&](const Group& g) { return g.key == key; })) {
                        marks.emplace(key, mark);
                        reserved.insert(mark);
                    }
                }
            }
            std::ranges::sort(
                groups, [](const Group& a, const Group& b) { return std::tuple(!a.plated, a.diameter, a.key) < std::tuple(!b.plated, b.diameter, b.key); });
            std::size_t next = 0;
            const auto candidate = [&](std::size_t n) -> std::string {
                if (profile.defaultMarks == "size_text") {
                    return "size_text";
                }
                if (profile.defaultMarks == "letters") {
                    return "letter " + letters(n);
                }
                if (n < 12) {
                    return "shape " + std::to_string(n);
                }
                return profile.defaultMarks == "shapes" ? "shape 0" : "letter " + letters(n - 12);
            };
            for (const auto& group : groups) {
                if (marks.contains(group.key)) {
                    continue;
                }
                std::string mark = candidate(next++);
                for (std::size_t tries = 0; reserved.contains(mark) && mark != "size_text" && mark != "shape 0" && tries < 1000; ++tries) {
                    mark = candidate(next++);
                }
                marks.emplace(group.key, std::move(mark));
            }
            return marks;
        }

        /// Whether `p`, relative to the hole, lies on a shape mark of radius
        /// `r` stroked with half-width `pen`.
        bool onShape(int index, const Point2d& p, double r, double pen) {
            static constexpr std::array<std::string_view, 12> parts = {"x", "o", "+", "s", "d", "xo", "x+", "o+", "os", "od", "+s", "xo+"};
            const double q = std::round(r / 1.4142 * 1e6) / 1e6;
            const auto segments = [&](std::initializer_list<std::pair<Point2d, Point2d>> lines) {
                return std::ranges::any_of(lines, [&](const auto& line) { return nearSegment(p, line.first, line.second, pen); });
            };
            const auto part = [&](char c) {
                switch (c) {
                    case 'x':
                        return segments({{{-r, -r}, {r, r}}, {{-r, r}, {r, -r}}});
                    case 'o':
                        return std::abs(p.magnitude() - r) <= pen;
                    case '+':
                        return segments({{{-r, 0.0}, {r, 0.0}}, {{0.0, -r}, {0.0, r}}});
                    case 's':
                        return segments({{{-q, -q}, {q, -q}}, {{q, -q}, {q, q}}, {{q, q}, {-q, q}}, {{-q, q}, {-q, -q}}});
                    default:
                        return segments({{{0.0, r}, {r, 0.0}}, {{r, 0.0}, {0.0, -r}}, {{0.0, -r}, {-r, 0.0}}, {{-r, 0.0}, {0.0, r}}});
                }
            };
            const auto i = static_cast<std::size_t>(index);
            return i < parts.size() && std::ranges::any_of(parts[i], part);
        }

        /// The drill map's marks and outline (see Board::drillMapBoundingBox()).
        struct DrillMapArtwork {
            std::vector<DrillHole> holes;
            std::vector<std::string> marks;  ///< Each hole's.
            std::vector<board::ShapeItem> outline;
            double size = 0.0;
            double width = 0.0;
            bool guideCross = false;
            bool outlineSlots = false;
        };

        Matrix3x3d footprintMatrix(const board::FootprintInstanceItem& f) {
            return f.transform().matrix();
        }

        /// Every hole a drill map can mark: pad holes on the normal F.Cu to B.Cu
        /// span, each via on its own layers, and each via backdrill.
        std::vector<DrillHole> drillHoles(const board::Content& board) {
            // A via's effective protection, as the specification's eight flags.
            const auto protectionOf = [&](const board::ViaItem& via) {
                const board::ResolvedViaProtection p = detail::viaProtection(via, board.setup, board.version);
                std::string out;
                for (const bool flag : {p.filled, p.capped, p.coveredFront, p.coveredBack, p.pluggedFront, p.pluggedBack, p.tentedFront, p.tentedBack}) {
                    out += flag ? '1' : '0';
                }
                return out;
            };
            std::vector<DrillHole> holes;
            const board::DrillMapSpan normal{"F.Cu", "B.Cu", false, false};
            for (const auto& item : board.items) {
                if (const auto* via = qicad::getIf<board::ViaItem>(&item)) {
                    const board::ViaLayers layers = via->layers.value_or(board::ViaLayers{"F.Cu", "B.Cu"});
                    holes.push_back(DrillHole{
                        via->position().position, std::nullopt, board::DrillMapSpan{layers.start, layers.end, false, false}, via->drill.value_or(0.0), true, 0,
                        via->type == board::ViaType::Through ? 1 : 2, protectionOf(*via), nullptr, via});
                    if (via->backdrill) {
                        holes.push_back(DrillHole{
                            via->position().position, std::nullopt, board::DrillMapSpan{via->backdrill->startLayer, via->backdrill->endLayer, true, false},
                            via->backdrill->size.value_or(0.0), false, 1, 3, "00000000"});
                    }
                } else if (const auto* f = qicad::getIf<board::FootprintInstanceItem>(&item)) {
                    const Matrix3x3d matrix = footprintMatrix(*f);
                    for (const auto& child : f->footprint.items) {
                        const auto* pad = qicad::getIf<board::PadItem>(&child);
                        if (pad == nullptr || !pad->drill || (pad->type != board::PadType::ThroughHole && pad->type != board::PadType::NonPlatedThroughHole)) {
                            continue;
                        }
                        const Matrix3x3d frame = matrix * pad->position().matrix() *
                                                 geo::translationMatrix(pad->drill->offset.value_or(Point2d{}));
                        DrillHole hole{
                            geo::transformPoint(frame, Point2d{}),
                            std::nullopt,
                            normal,
                            pad->drill->diameter.value_or(0.0),
                            pad->type == board::PadType::ThroughHole,
                            0,
                            4,
                            "00000000",
                            pad};
                        if (pad->drill->oval) {
                            const Vector2d size{pad->drill->width.value_or(0.0), pad->drill->height.value_or(0.0)};
                            hole.slot = std::pair{frame, size};
                            hole.diameter = std::min(size.x(), size.y());
                        }
                        if (pad->type == board::PadType::NonPlatedThroughHole) {
                            hole.function = 7;
                        } else if (pad->property == board::PadProperty::Castellated) {
                            hole.function = 5;
                        } else if (pad->property == board::PadProperty::Pressfit) {
                            hole.function = 6;
                        } else if (pad->property == board::PadProperty::Mechanical) {
                            hole.function = 7;
                        }
                        holes.push_back(std::move(hole));
                    }
                }
            }
            return holes;
        }

        DrillMapArtwork drillMapArtwork(const board::Content& board, const board::DrillMapItem& map) {
            const SymbolProfile profile = symbolProfile(board);
            DrillMapArtwork art;
            art.size = std::max(map.size, 0.0);
            art.width = std::max(profile.width, 0.0);
            art.guideCross = map.guideCross.value_or(false);
            art.outlineSlots = map.outlineSlots.value_or(false);
            const std::vector<DrillHole> all = drillHoles(board);
            const auto marks = assignMarks(all, profile);
            const bool everything = !map.span.startLayer && !map.span.endLayer;
            for (const auto& hole : all) {
                if (everything || map.span == hole.span) {
                    art.holes.push_back(hole);
                    art.marks.push_back(marks.at(symbolKey(hole, profile)));
                }
            }
            // The outline is the Edge.Cuts shapes, stroked at the profile width.
            const auto outline = [&](board::ShapeItem g, const Matrix3x3d& matrix) {
                if (g.layer() != "Edge.Cuts") {
                    return;
                }
                // The outline is drawn in board coordinates.
                const Matrix3x3d placed = matrix * g.position().matrix();
                g.setPosition({});
                g.shape = qicad::visit(
                    [&](const auto& shape) -> board::GraphicShape {
                        using T = std::decay_t<decltype(shape)>;
                        if constexpr (std::is_same_v<T, Box2d> || std::is_same_v<T, geo::RoundBox2d>) {
                            return shape.brep().transformed(placed);
                        } else {
                            return shape.transformed(placed);
                        }
                    },
                    g.shape);
                g.stroke = Stroke{};
                g.stroke->width = art.width;
                g.fill.reset();
                art.outline.push_back(std::move(g));
            };
            for (const auto& item : board.items) {
                if (const auto* g = qicad::getIf<board::ShapeItem>(&item)) {
                    outline(*g, Matrix3x3d::identity());
                } else if (const auto* f = qicad::getIf<board::FootprintInstanceItem>(&item)) {
                    for (const auto& child : f->footprint.items) {
                        if (const auto* line = qicad::getIf<board::ShapeItem>(&child)) {
                            outline(*line, footprintMatrix(*f));
                        }
                    }
                }
            }
            return art;
        }

        /// A slot's stroked oval in its own frame: the segment between its
        /// round ends, and their radius.
        std::tuple<Point2d, Point2d, double> slotOval(const Vector2d& size) {
            const double radius = std::min(size.x(), size.y()) / 2.0;
            const Vector2d half = size.x() >= size.y() ? Vector2d{size.x() / 2.0 - radius, 0.0} : Vector2d{0.0, size.y() / 2.0 - radius};
            return {Point2d{} - half, Point2d{} + half, radius};
        }

        Result<const board::DrillMapItem*> drillMapOf(const Board& board, ItemId id) {
            const board::Item* item = board.find(id);
            const auto* map = item != nullptr ? qicad::getIf<board::DrillMapItem>(item) : nullptr;
            if (map == nullptr) {
                return std::unexpected(Error{ErrorCode::InvalidArgument, "the item is not a drill map on this board"});
            }
            return map;
        }

    }  // namespace

    detail::DrillTotals detail::drillTotals(const board::Content& board) {
        const SymbolProfile profile = symbolProfile(board);
        const std::vector<DrillHole> holes = drillHoles(board);
        std::set<std::string> keys;
        std::set<std::pair<double, double>> sites;
        for (const auto& hole : holes) {
            keys.insert(symbolKey(hole, profile));
            sites.emplace(hole.at.x(), hole.at.y());
        }
        return {holes.size(), sites.size(), keys.size()};
    }

    Result<Box2d> Board::drillMapBoundingBox(ItemId id, const Environment& environment) const {
        const auto map = drillMapOf(*this, id);
        if (!map) {
            return std::unexpected(map.error());
        }
        const Vector2d offset = (*map)->position().position;
        const DrillMapArtwork art = drillMapArtwork(content(), **map);
        const double reach = (art.guideCross ? art.size : art.size / 2.0) + art.width / 2.0;
        Bounds bounds;
        for (const auto& hole : art.holes) {
            bounds.add(square(hole.at + offset, 2.0 * reach));
            if (art.outlineSlots && hole.slot) {
                const auto& [frame, size] = *hole.slot;
                const Box2d oval{Point2d{-size.x() / 2.0, -size.y() / 2.0}, Point2d{size.x() / 2.0, size.y() / 2.0}};
                bounds.add(widened(oval, art.width / 2.0).transformed(geo::translationMatrix(offset) * frame));
            }
        }
        for (const auto& graphic : art.outline) {
            const auto box = graphic.boundingBox(environment);
            if (!box) {
                return std::unexpected(box.error());
            }
            bounds.add(box->transformed(geo::translationMatrix(offset)));
        }
        return bounds.box(Point2d{} + offset);
    }

    Result<bool> Board::drillMapHitTest(ItemId id, const Environment& environment, const Point2d& point) const {
        const auto map = drillMapOf(*this, id);
        if (!map) {
            return std::unexpected(map.error());
        }
        const Point2d unmoved = point - (*map)->position().position;
        const DrillMapArtwork art = drillMapArtwork(content(), **map);
        const double pen = art.width / 2.0;
        const double r = art.size / 2.0;
        for (std::size_t i = 0; i < art.holes.size(); ++i) {
            const DrillHole& hole = art.holes[i];
            const Point2d p = unmoved - hole.at;
            const std::string& mark = art.marks[i];
            if (mark.starts_with("shape ")) {
                if (onShape(std::atoi(mark.c_str() + 6), p, r, pen)) {
                    return true;
                }
            } else if (widened(square(Point2d{}, art.size), pen).contains(p)) {
                return true;  // text marks: their box, as the stroke font is not laid out
            }
            if (art.guideCross && (nearSegment(p, {-art.size, 0.0}, {art.size, 0.0}, pen) || nearSegment(p, {0.0, -art.size}, {0.0, art.size}, pen))) {
                return true;
            }
            if (art.outlineSlots && hole.slot) {
                const auto local = localPoint(hole.slot->first, unmoved);
                if (local) {
                    const auto [a, b, radius] = slotOval(hole.slot->second);
                    if (nearSegment(*local, a, b, radius + pen) && !nearSegment(*local, a, b, radius - pen)) {
                        return true;
                    }
                }
            }
        }
        const Point3d at(unmoved, 1.0);
        return std::ranges::any_of(art.outline, [&](const board::ShapeItem& g) { return g.hitTest(environment, at); });
    }

}  // namespace qicad
