// Bounding boxes of board, schematic and worksheet items, and the outlines
// of their text.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <initializer_list>
#include <numbers>
#include <map>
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

#include "Detail/ImageResolution.hpp"
#include "Detail/Unrecognized.hpp"
#include "KiCad/Board.hpp"
#include "KiCad/Board/BarcodeItem.hpp"
#include "KiCad/Board/DrillItems.hpp"
#include "KiCad/Board/FootprintInstanceItem.hpp"
#include "KiCad/Board/GraphicItem.hpp"
#include "KiCad/Board/GridItem.hpp"
#include "KiCad/Board/ImageItem.hpp"
#include "KiCad/Board/Item.hpp"
#include "KiCad/Board/Items.hpp"
#include "KiCad/Board/Pad.hpp"
#include "KiCad/Board/ReferencePointItem.hpp"
#include "KiCad/Board/Setup.hpp"
#include "KiCad/Board/TableItem.hpp"
#include "KiCad/Board/TargetItem.hpp"
#include "KiCad/Board/TextItem.hpp"
#include "KiCad/Board/TrackItems.hpp"
#include "KiCad/Board/ZoneItem.hpp"
#include "KiCad/Common.hpp"
#include "KiCad/Drawing.hpp"
#include "KiCad/Environment.hpp"
#include "KiCad/Geometry/Angle.hpp"
#include "KiCad/Geometry/Arc.hpp"
#include "KiCad/Geometry/BRep.hpp"
#include "KiCad/Geometry/Bezier.hpp"
#include "KiCad/Geometry/Box.hpp"
#include "KiCad/Geometry/Circle.hpp"
#include "KiCad/Geometry/Ellipse.hpp"
#include "KiCad/Geometry/EllipseArc.hpp"
#include "KiCad/Geometry/Line.hpp"
#include "KiCad/Geometry/OrientedBox.hpp"
#include "KiCad/Geometry/Polygon.hpp"
#include "KiCad/Geometry/RigidTransform.hpp"
#include "KiCad/Geometry/RoundBox.hpp"
#include "KiCad/Geometry/Transform.hpp"
#include "KiCad/Indirect.hpp"
#include "KiCad/Item.hpp"
#include "KiCad/Schematic/ConnectivityItems.hpp"
#include "KiCad/Schematic/GraphicItem.hpp"
#include "KiCad/Schematic/ImageItem.hpp"
#include "KiCad/Schematic/RuleAreaItem.hpp"
#include "KiCad/Schematic/SheetItem.hpp"
#include "KiCad/Schematic/TableItem.hpp"
#include "KiCad/Schematic/TextItem.hpp"
#include "KiCad/Worksheet/Coordinate.hpp"
#include "KiCad/Worksheet/GeometryItem.hpp"
#include "KiCad/Worksheet/ItemBase.hpp"
#include "KiCad/Worksheet/Setup.hpp"
#include "KiCad/Worksheet/TextItem.hpp"

namespace kicad {

    namespace {

        namespace fs = std::filesystem;
        using geometry::Box2d;
        using geometry::OrientedBox2d;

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
        OrientedBox2d widened(const OrientedBox2d& box, double margin) { return {widened(box.box, margin), box.matrix}; }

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
            const auto angleOf = [&](const Point2d& p) { return std::atan2(p.y() - center.y(), p.x() - center.x()); };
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

        /// The cubic Bezier curve with control points `p`: its ends and each
        /// axis extreme between them.
        void addBezier(Bounds& bounds, const Point2d& p0, const Point2d& p1, const Point2d& p2, const Point2d& p3) {
            bounds.add(p0);
            bounds.add(p3);
            const auto at = [&](double t) {
                const double u = 1.0 - t;
                return p0 * (u * u * u) + p1 * (3.0 * u * u * t) + p2 * (3.0 * u * t * t) + p3 * (t * t * t);
            };
            for (std::size_t i = 0; i < 2; ++i) {
                // The derivative's roots: (a - 2b + c)t^2 + 2(b - a)t + a = 0.
                const double a = p1[i] - p0[i];
                const double b = p2[i] - p1[i];
                const double c = p3[i] - p2[i];
                const double qa = a - 2.0 * b + c;
                const double qb = 2.0 * (b - a);
                std::vector<double> roots;
                if (std::abs(qa) < 1e-12) {
                    if (qb != 0.0) {
                        roots.push_back(-a / qb);
                    }
                } else {
                    const double discriminant = qb * qb - 4.0 * qa * a;
                    if (discriminant >= 0.0) {
                        const double root = std::sqrt(discriminant);
                        roots.push_back((-qb + root) / (2.0 * qa));
                        roots.push_back((-qb - root) / (2.0 * qa));
                    }
                }
                for (const double t : roots) {
                    if (t > 0.0 && t < 1.0) {
                        bounds.add(at(t));
                    }
                }
            }
        }

        /// The ellipse about `center` with radii `major` and `minor`, its major
        /// axis turned by `rotation`, from parametric angle `start` to `end`
        /// (increasing, wrapping through 360 degrees), or whole without them.
        /// The point at parameter t is (major cos t, minor sin t), turned and
        /// moved to the centre: the arc's ends, and each parameter where x or y
        /// is extreme that the sweep passes.
        void addEllipse(Bounds& bounds, const Point2d& center, double major, double minor, const geometry::Angled& rotation,
                        std::optional<geometry::Angled> start = std::nullopt, std::optional<geometry::Angled> end = std::nullopt) {
            const double c = rotation.cos();
            const double s = rotation.sin();
            const auto at = [&](double t) {
                const double x = major * std::cos(t);
                const double y = minor * std::sin(t);
                return center + Vector2d{c * x - s * y, s * x + c * y};
            };
            constexpr double turn = 2.0 * std::numbers::pi;
            const double t0 = start ? start->radians() : 0.0;
            double sweep = turn;
            if (start && end) {
                sweep = normalised(end->radians() - t0);
                if (sweep == 0.0 && end->radians() != t0) {
                    sweep = turn;  // 0 through 360 degrees: the whole ellipse
                }
            }
            bounds.add(at(t0));
            bounds.add(at(t0 + sweep));
            // dx/dt = 0 where tan t = -(minor s) / (major c); dy/dt = 0 where tan t = (minor c) / (major s).
            const double tx = std::atan2(-minor * s, major * c);
            const double ty = std::atan2(minor * c, major * s);
            for (const double t : {tx, tx + std::numbers::pi, ty, ty + std::numbers::pi}) {
                if (normalised(t - t0) <= sweep) {
                    bounds.add(at(t));
                }
            }
        }

        /// The points and arcs of a `pts` list.
        void addPath(Bounds& bounds, const std::vector<PathElement>& path) {
            for (const auto& element : path) {
                if (const auto* point = kicad::getIf<Point2d>(&element)) {
                    bounds.add(*point);
                } else if (const auto* arc = kicad::getIf<PathArc>(&element)) {
                    addArc(bounds, arc->start, arc->mid, arc->end);
                }
            }
        }

        /// The `xy` points of a `pts` list, ignoring arcs and kept records.
        std::vector<Point2d> pathPoints(const std::vector<PathElement>& path) {
            std::vector<Point2d> out;
            for (const auto& element : path) {
                if (const auto* point = kicad::getIf<Point2d>(&element)) {
                    out.push_back(*point);
                }
            }
            return out;
        }

        /// A curve's four control points, or its path's own bound when it
        /// does not have exactly four.
        void addCurve(Bounds& bounds, const std::vector<PathElement>& path) {
            const auto points = pathPoints(path);
            if (points.size() == 4) {
                addBezier(bounds, points[0], points[1], points[2], points[3]);
            } else {
                addPath(bounds, path);
            }
        }

        /// The members an ellipse or elliptical arc shares between boards and
        /// schematics.
        template <class Shape>
        void addEllipse(Bounds& bounds, const Shape& shape, bool arc) {
            addEllipse(bounds, shape.center.value_or(Point2d{}), shape.majorRadius.value_or(0.0), shape.minorRadius.value_or(0.0),
                       shape.rotationAngle.value_or(geometry::Angled{}), arc ? shape.startAngle.value_or(geometry::Angled{}) : std::optional<geometry::Angled>{},
                       arc ? shape.endAngle.value_or(geometry::Angled{}) : std::optional<geometry::Angled>{});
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

        /// A text box's frame: its corner points, or from `start` to `end`.
        template <class Cell>
        Box2d frameBox(const Cell& cell) {
            Bounds bounds;
            addPath(bounds, cell.points);
            if (!bounds.empty()) {
                return bounds.box();
            }
            const Point2d start = cell.text.placement.position;
            bounds.add(start);
            bounds.add(cell.end.value_or(start));
            return bounds.box();
        }

        /// A box of `size` from `placement`'s position, turned about it.
        OrientedBox2d placedBox(const geometry::RigidTransform& placement, const Vector2d& size) {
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
        kicad::Text framedText(kicad::Text text, const Box2d& frame, const geometry::RigidTransform& placement, const std::optional<Margins>& margins) {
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
            text.placement = geometry::RigidTransform{geometry::transformPoint(placement.matrix(), local), placement.angle};
            return text;
        }

        /// Worksheet text as drawn on a page of size `page` laid out by
        /// `setup`: one placed copy for each repeat that is drawn, with the
        /// setup text size and left, vertically centred justification
        /// standing in for those it lacks.
        std::vector<kicad::Text> drawnCopies(const worksheet::TextItem& item, const worksheet::Setup& setup, const Vector2d& page) {
            kicad::Text placed = item.text;
            placed.font.height = placed.font.height.value_or(setup.textSize.y());
            placed.font.width = placed.font.width.value_or(setup.textSize.x());
            placed.justification = placed.justification.value_or(Justification{HorizontalJustification::Left, VerticalJustification::Center});
            std::vector<kicad::Text> out;
            for (std::int64_t copy = 0; copy < copies(item); ++copy) {
                const Point2d position = item.text.placement.position;
                placed.placement.position = worksheet::resolveCoordinate(worksheet::Coordinate{position.x(), position.y(), item.anchor}, setup, page, copy,
                                                              item.incrementX.value_or(0.0), item.incrementY.value_or(0.0));
                if (copy > 0 && !onUsablePage(placed.placement.position, setup, page)) {
                    continue;
                }
                out.push_back(placed);
            }
            return out;
        }

        /// The outlines of every text in `texts` (see kicad::Text::polygons).
        Result<std::vector<geometry::Polygon2d>> outlines(const std::vector<kicad::Text>& texts, const std::vector<fs::path>& fontPaths, bool useSystemFonts) {
            std::vector<geometry::Polygon2d> out;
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
            const auto angleOf = [&](const Point2d& p) { return std::atan2(p.y() - center.y(), p.x() - center.x()); };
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
                if (const auto* p = kicad::getIf<Point2d>(&element)) {
                    if (join(*p) || (!last && (point - *p).magnitude() <= reach)) {
                        return true;
                    }
                    last = *p;
                } else if (const auto* arc = kicad::getIf<PathArc>(&element)) {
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
                if (const auto* p = kicad::getIf<Point2d>(&element)) {
                    corners.push_back(*p);
                } else if (const auto* arc = kicad::getIf<PathArc>(&element)) {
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
        bool nearCircularArc(const Point2d& point, const geometry::Arc2d& arc, double reach) {
            return nearArc(point, arc.startPoint(), arc.midPoint(), arc.endPoint(), reach);
        }

        /// The distance from `point` to the curve `at(t)` for t from `from` to
        /// `to`: the nearest of evenly spaced samples, then narrowed down
        /// between that sample's neighbours.
        template <class At>
        double distanceToCurve(const Point2d& point, At at, double from, double to) {
            constexpr int samples = 64;
            const double step = (to - from) / samples;
            const auto distance = [&](double t) { return (at(t) - point).magnitude(); };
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

        bool nearEllipseArc(const Point2d& point, const geometry::EllipseArc2d& arc, double reach) {
            const double from = arc.start.radians();
            return distanceToCurve(point, [&](double t) { return arc.pointAt(geometry::Angled::radians(t)); }, from, from + arc.sweep.radians()) <= reach;
        }

        bool nearBezier(const Point2d& point, const geometry::Bezier2d& curve, double reach) {
            return distanceToCurve(point, [&](double t) { return curve.pointAt(t); }, 0.0, 1.0) <= reach;
        }

        /// Whether `point` lies on or inside `ellipse`.
        bool insideEllipse(const Point2d& point, const geometry::Ellipse2d& ellipse) {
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
            const auto cross = [&](const Point2d& p) { return (end - start).x() * (p - start).y() - (end - start).y() * (p - start).x(); };
            return cross(point) * cross(side) >= 0.0;
        }

        /// Whether `point` lies within `reach` of an edge of `shape`, each loop
        /// joined back to its start when `closed`.
        bool nearEdges(const Point2d& point, const geometry::BRep2d& shape, double reach, bool closed = false) {
            for (const auto& loop : shape.loops) {
                for (const auto& edge : loop.edges) {
                    const bool hit = kicad::visit(
                        [&](const auto& e) {
                            using T = std::decay_t<decltype(e)>;
                            if constexpr (std::is_same_v<T, geometry::Line2d>) {
                                return nearSegment(point, e.start, e.end, reach);
                            } else if constexpr (std::is_same_v<T, geometry::Arc2d>) {
                                return nearCircularArc(point, e, reach);
                            } else if constexpr (std::is_same_v<T, geometry::EllipseArc2d>) {
                                return nearEllipseArc(point, e, reach);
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
                    nearSegment(point, geometry::BRep2d::endPoint(loop.edges.back()), geometry::BRep2d::startPoint(loop.edges.front()), reach)) {
                    return true;
                }
            }
            return false;
        }

        /// Whether `point` lies inside `shape`, each loop closed, by the
        /// even-odd rule.  Lines are followed exactly and curved edges through
        /// evenly spaced points along them.
        bool insideEdges(const Point2d& point, const geometry::BRep2d& shape) {
            constexpr int samples = 64;
            bool inside = false;
            for (const auto& loop : shape.loops) {
                std::vector<Point2d> corners;
                for (const auto& edge : loop.edges) {
                    kicad::visit(
                        [&](const auto& e) {
                            using T = std::decay_t<decltype(e)>;
                            if constexpr (std::is_same_v<T, geometry::Line2d>) {
                                corners.push_back(e.start);
                            } else if constexpr (std::is_same_v<T, geometry::Bezier2d>) {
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
        bool hitsShape(const Point2d& point, const schematic::GraphicShape& shape, double reach, bool filled) {
            return kicad::visit(
                [&](const auto& s) {
                    using T = std::decay_t<decltype(s)>;
                    if constexpr (std::is_same_v<T, geometry::BRep2d>) {
                        return (filled && insideEdges(point, s)) || nearEdges(point, s, reach, filled);
                    } else if constexpr (std::is_same_v<T, geometry::Arc2d>) {
                        return (filled && (point - s.center).magnitude() <= s.radius && besideChord(point, s.startPoint(), s.endPoint(), s.midPoint())) ||
                               nearCircularArc(point, s, reach);
                    } else if constexpr (std::is_same_v<T, geometry::Circle2d>) {
                        const double distance = (point - s.center).magnitude();
                        return (filled && distance <= s.radius) || std::abs(distance - s.radius) <= reach;
                    } else if constexpr (std::is_same_v<T, geometry::Box2d>) {
                        const Point2d low = s.min();
                        const Point2d high = s.max();
                        const Point2d corners[] = {low, {high.x(), low.y()}, high, {low.x(), high.y()}};
                        return (filled && s.contains(point)) || std::ranges::any_of(std::views::iota(0, 4), [&](int i) {
                                   return nearSegment(point, corners[i], corners[(i + 1) % 4], reach);
                               });
                    } else if constexpr (std::is_same_v<T, geometry::RoundBox2d>) {
                        return (filled && s.contains(point)) || nearEdges(point, s.brep(), reach);
                    } else if constexpr (std::is_same_v<T, geometry::Bezier2d>) {
                        return nearBezier(point, s, reach);
                    } else if constexpr (std::is_same_v<T, geometry::Ellipse2d>) {
                        const geometry::EllipseArc2d whole{s.center, s.radii, s.rotation, {}, geometry::Angled::degrees(360.0)};
                        return (filled && insideEllipse(point, s)) || nearEllipseArc(point, whole, reach);
                    } else {
                        return (filled && insideEllipse(point, s.ellipse()) &&
                                besideChord(point, s.startPoint(), s.endPoint(), s.pointAt(s.start + s.sweep / 2.0))) ||
                               nearEllipseArc(point, s, reach);
                    }
                },
                shape);
        }

        /// The shape of a board graphic as the geometry a schematic graphic
        /// holds, taking a missing point as the origin, or nothing for a
        /// polygon, which is hit through its `pts`.
        std::optional<schematic::GraphicShape> boardShape(const board::GraphicItem& item) {
            const Point2d origin;
            const Point2d start = item.start.value_or(origin);
            const Point2d end = item.end.value_or(origin);
            switch (item.shape) {
                case board::GraphicShape::Line:
                    return geometry::BRep2d{{{{geometry::Line2d{start, end}}}}};
                case board::GraphicShape::Rectangle:
                    if (item.radius && *item.radius > 0.0) {
                        return geometry::RoundBox2d{{start, end}, *item.radius};
                    }
                    return Box2d{start, end};
                case board::GraphicShape::Circle: {
                    const Point2d center = item.center.value_or(origin);
                    return geometry::Circle2d{center, (item.end.value_or(center) - center).magnitude()};
                }
                case board::GraphicShape::Arc:
                case board::GraphicShape::Polygon:
                    return std::nullopt;
                case board::GraphicShape::Curve: {
                    const auto points = pathPoints(item.points);
                    if (points.size() != 4) {
                        return std::nullopt;
                    }
                    return geometry::Bezier2d{points[0], points[1], points[2], points[3]};
                }
                case board::GraphicShape::Ellipse:
                case board::GraphicShape::EllipseArc:
                    break;
            }
            const geometry::Ellipse2d ellipse{item.center.value_or(origin), {item.majorRadius.value_or(0.0), item.minorRadius.value_or(0.0)},
                                              item.rotationAngle.value_or(geometry::Angled{})};
            if (item.shape == board::GraphicShape::Ellipse) {
                return ellipse;
            }
            // As addEllipse() sweeps it: forward from start to end, the whole
            // ellipse when they differ by a whole number of turns.
            const geometry::Angled from = item.startAngle.value_or(geometry::Angled{});
            const geometry::Angled to = item.endAngle.value_or(geometry::Angled{});
            double sweep = normalised(to.radians() - from.radians());
            if (sweep == 0.0 && to.radians() != from.radians()) {
                sweep = 2.0 * std::numbers::pi;
            }
            return geometry::EllipseArc2d{ellipse.center, ellipse.radii, ellipse.rotation, from, geometry::Angled::radians(sweep)};
        }

        /// `point` taken back through `matrix`, into the frame it places, or
        /// nothing when the matrix flattens the plane and has no inverse.
        std::optional<Point2d> localPoint(const Matrix3x3d& matrix, const Point2d& point) {
            const auto inverse = matrix.inverse();
            if (!inverse) {
                return std::nullopt;
            }
            return geometry::transformPoint(*inverse, point);
        }

        /// The closed outline through `corners`.
        geometry::BRep2d closedOutline(std::initializer_list<Point2d> corners) {
            geometry::BRep2d::Loop loop;
            for (auto a = corners.begin(); a != corners.end(); ++a) {
                loop.edges.emplace_back(geometry::Line2d{*a, a + 1 == corners.end() ? *corners.begin() : *(a + 1)});
            }
            return geometry::BRep2d{{loop}};
        }

        /// The frame a sheet pin's prototype shape is drawn in: the pin
        /// text's placement, scaled by its height (see Stylesheet::sheetPins).
        Matrix3x3d sheetPinFrame(const schematic::SheetPin& pin) {
            return pin.text.placement.matrix() * geometry::scaleMatrix<2>(pin.text.font.height.value_or(0.0));
        }

        /// The prototype graphics of `pin`'s shape, or none.
        const std::vector<schematic::GraphicItem>* sheetPinPrototypes(const schematic::SheetPin& pin, const Environment& environment) {
            const auto found = environment.stylesheet.sheetPins.find(pin.shape);
            return found == environment.stylesheet.sheetPins.end() ? nullptr : &found->second;
        }

        /// The members a pad and each layer of its padstack shape themselves
        /// with.
        struct PadOutline {
            board::PadShape shape;
            Vector2d size;
            Point2d offset;
            double roundrectRratio;
            double chamferRatio;
            board::ChamferCorners chamfer;
            Vector2d rectangleDelta;
            const std::vector<board::PadPrimitive>* primitives;
        };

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
        /// pad is its primitives and the rectangle of its size.
        bool onPad(const Point2d& point, const PadOutline& pad, const Environment& environment) {
            const Vector2d p = point - pad.offset;
            const Vector2d half = pad.size / 2.0;
            const double smaller = std::min(pad.size.x(), pad.size.y());
            const Box2d box{half * -1.0, half};
            switch (pad.shape) {
                case board::PadShape::Circle:
                    return p.magnitude() <= half.x();
                case board::PadShape::Oval:
                    return geometry::RoundBox2d{box, smaller / 2.0}.contains(p);
                case board::PadShape::Trapezoid: {
                    const Vector2d d = pad.rectangleDelta / 2.0;
                    const auto outline = closedOutline({{-half.x() - d.y(), -half.y() - d.x()},
                                                        {half.x() + d.y(), -half.y() + d.x()},
                                                        {half.x() - d.y(), half.y() - d.x()},
                                                        {-half.x() + d.y(), half.y() + d.x()}});
                    return insideEdges(p, outline) || nearEdges(p, outline, 0.0, true);
                }
                case board::PadShape::Custom:
                    return box.contains(p) || std::ranges::any_of(*pad.primitives, [&](const auto& primitive) {
                               const auto* graphic = kicad::getIf<board::GraphicItem>(&primitive);
                               return graphic && graphic->hitTest(environment, p);
                           });
                case board::PadShape::Rectangle:
                case board::PadShape::RoundRectangle:
                    break;
            }
            const double radius = pad.shape == board::PadShape::RoundRectangle ? std::clamp(pad.roundrectRratio, 0.0, 0.5) * smaller : 0.0;
            if (!geometry::RoundBox2d{box, radius}.contains(p)) {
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

        /// The outline a pad shapes itself with.
        PadOutline padOutline(const board::Pad& pad) {
            return {pad.shape,
                    pad.size.value_or(Vector2d{}),
                    Point2d{},
                    pad.roundrectRratio.value_or(0.0),
                    pad.chamferRatio.value_or(0.0),
                    pad.chamfer.value_or(board::ChamferCorners{}),
                    pad.rectangleDelta.value_or(Vector2d{}),
                    &pad.primitives};
        }

        /// The outline a padstack layer shapes itself with, taking each member
        /// it leaves out from the pad's own outline `own`.
        PadOutline layerOutline(const board::PadstackLayer& layer, const PadOutline& own) {
            return {layer.shape.value_or(own.shape),
                    layer.size.value_or(own.size),
                    layer.offset.value_or(Point2d{}),
                    layer.roundrectRratio.value_or(own.roundrectRratio),
                    layer.chamferRatio.value_or(own.chamferRatio),
                    layer.chamfer.value_or(own.chamfer),
                    layer.rectangleDelta.value_or(own.rectangleDelta),
                    &layer.primitives};
        }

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
                    if (const auto* graphic = kicad::getIf<board::GraphicItem>(&primitive)) {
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

        /// Whether `point` lies in `item`'s bounding box (never, when it has none).
        bool inBoundingBox(const Item& item, const Environment& environment, const Point2d& point) {
            const auto box = item.boundingBox(environment);
            return box && box->contains(point);
        }

    }  // namespace

    // --- Board ------------------------------------------------------------------

    Result<Box2d> board::GraphicItem::boundingBox(const Environment&) const {
        const Point2d origin;
        Bounds bounds;
        switch (shape) {
            case GraphicShape::Line:
            case GraphicShape::Rectangle:
                bounds.add(start.value_or(origin));
                bounds.add(end.value_or(origin));
                break;
            case GraphicShape::Circle: {
                const Point2d c = center.value_or(origin);
                const double r = (end.value_or(c) - c).magnitude();
                bounds.add(c - r);
                bounds.add(c + r);
                break;
            }
            case GraphicShape::Arc:
                addArc(bounds, start.value_or(origin), mid.value_or(origin), end.value_or(origin));
                break;
            case GraphicShape::Polygon:
                addPath(bounds, points);
                break;
            case GraphicShape::Curve:
                addCurve(bounds, points);
                break;
            case GraphicShape::Ellipse:
            case GraphicShape::EllipseArc:
                addEllipse(bounds, *this, shape == GraphicShape::EllipseArc);
                break;
        }
        return widened(bounds.box(), halfWidth(stroke));
    }

    Result<Box2d> board::TextItem::boundingBox(const Environment& environment) const {
        return aligned(text.measure(environment.fontPaths, environment.useSystemFonts));
    }

    Result<std::vector<geometry::Polygon2d>> board::TextItem::polygons(const Environment& environment) const {
        return text.polygons(environment.fontPaths, environment.useSystemFonts);
    }

    Result<Box2d> board::TextBoxItem::boundingBox(const Environment&) const { return widened(frameBox(*this), border.value_or(true) ? halfWidth(stroke) : 0.0); }

    Result<std::vector<geometry::Polygon2d>> board::TextBoxItem::polygons(const Environment& environment) const {
        // The frame in the text's own axes: its corners turned back about the placement.
        const auto inverse = text.placement.matrix().inverse();
        Bounds frame;
        std::vector<Point2d> corners = pathPoints(points);
        if (corners.empty()) {
            corners = {text.placement.position, end.value_or(text.placement.position)};
        }
        for (const auto& corner : corners) {
            frame.add(geometry::transformPoint(inverse.value_or(Matrix3x3d::identity()), corner));
        }
        return framedText(text, frame.box(), text.placement, margins).polygons(environment.fontPaths, environment.useSystemFonts);
    }

    Result<Box2d> board::TableCell::boundingBox(const Environment&) const { return frameBox(*this); }

    Result<Box2d> board::TableItem::boundingBox(const Environment& environment) const {
        return tableBox(*this, environment);
    }

    Result<Box2d> board::ImageItem::boundingBox(const Environment&) const { return imageBox(data, at.value_or(Point2d{}), scale.value_or(1.0)); }

    Result<Box2d> board::TargetItem::boundingBox(const Environment&) const {
        return widened(square(at.value_or(Point2d{}), size.value_or(0.0)), std::max(width.value_or(0.0), 0.0) / 2.0);
    }

    namespace {

        /// A barcode's approximate artwork in its own frame (see
        /// BarcodeItem::boundingBox()): its symbol and text band, or, knocked
        /// out, the one box around both, widened.
        std::vector<Box2d> barcodeFrame(const board::BarcodeItem& b) {
            const Vector2d size = b.size.value_or(Vector2d{});
            const Box2d symbol{Point2d{-size.x() / 2.0, -size.y() / 2.0}, Point2d{size.x() / 2.0, size.y() / 2.0}};
            std::vector<Box2d> boxes{symbol};
            const std::string text = b.text.value_or("");
            if (!b.hide.value_or(false) && !text.empty()) {
                const double height = std::max(b.textHeight.value_or(0.0), 0.0);
                const double pen = std::round(height / 8.0 * 1e6) / 1e6;  // to the nearest nanometre
                const auto characters = std::ranges::count_if(text, [](char ch) { return (static_cast<unsigned char>(ch) & 0xC0) != 0x80; });
                const double half = std::max(size.x(), static_cast<double>(characters) * (height + pen)) / 2.0;
                const double top = symbol.max().y() + 1.0;
                boxes.push_back(Box2d{Point2d{-half, top}, Point2d{half, top + height + pen}});
            }
            if (!b.knockout.value_or(false)) {
                return boxes;
            }
            Bounds all;
            for (const auto& box : boxes) {
                all.add(box);
            }
            const double least = std::ceil(std::min(size.x(), size.y()) * 0.10 * 10.0 - 1e-9) / 10.0;
            const Vector2d margins = b.margins.value_or(Vector2d{});
            const Vector2d grow{std::max(margins.x(), least), std::max(margins.y(), least)};
            return {Box2d{all.box().min() - grow, all.box().max() + grow}};
        }

        /// A polar grid's sweep in degrees, at most a full turn.
        double gridSweep(const board::GridItem& g) {
            return std::clamp(g.extent.value_or(Vector2d{}).y(), 0.0, 360.0);
        }

    }  // namespace

    Result<Box2d> board::BarcodeItem::boundingBox(const Environment&) const {
        const Matrix3x3d matrix = at.value_or(geometry::RigidTransform{}).matrix();
        Bounds bounds;
        for (const auto& box : barcodeFrame(*this)) {
            bounds.add(box.transformed(matrix));
        }
        return bounds.box();
    }

    Result<Box2d> board::DrillMapItem::boundingBox(const Environment&) const {
        return std::unexpected(Error{ErrorCode::InvalidArgument, "a drill map's extent depends on its board: use Board::drillMapBoundingBox()"});
    }

    Result<Box2d> board::GridItem::boundingBox(const Environment&) const {
        const Point2d centre = at.value_or(Point2d{});
        const Vector2d reach = extent.value_or(Vector2d{});
        const geometry::RigidTransform frame{centre, angle};
        if (kind == GridKind::Cartesian) {
            return Box2d{Point2d{-reach.x(), -reach.y()}, Point2d{reach.x(), reach.y()}}.transformed(frame.matrix()).boundingBox();
        }
        // The apex, both ends of the sweep, and each axis direction it crosses.
        const double radius = std::max(reach.x(), 0.0);
        const double start = angle.value_or(Angled{}).degrees();
        const double sweep = gridSweep(*this);
        Bounds bounds;
        bounds.add(centre);
        const auto toward = [&](double degrees) {
            const Point2d p = geometry::transformPoint(geometry::RigidTransform{centre, Angled::degrees(degrees)}.matrix(), Point2d{radius, 0.0});
            bounds.add(p);
        };
        toward(start);
        toward(start + sweep);
        for (double axis = std::ceil(start / 90.0) * 90.0; axis < start + sweep; axis += 90.0) {
            toward(axis);
        }
        return bounds.box();
    }

    Result<Box2d> board::SegmentItem::boundingBox(const Environment&) const {
        return widened(Box2d{start, end}, std::max(width.value_or(0.0), 0.0) / 2.0);
    }

    Result<Box2d> board::TrackArcItem::boundingBox(const Environment&) const {
        Bounds bounds;
        addArc(bounds, start, mid, end);
        return widened(bounds.box(), std::max(width.value_or(0.0), 0.0) / 2.0);
    }

    Result<Box2d> board::ViaItem::boundingBox(const Environment&) const { return square(at, size.value_or(0.0)); }

    Result<Box2d> board::ReferencePointItem::boundingBox(const Environment&) const { return square(at, size.value_or(0.0)); }

    Result<Box2d> board::ZoneItem::boundingBox(const Environment&) const {
        Bounds bounds;
        for (const auto& polygon : polygons) {
            addPath(bounds, polygon.points);
        }
        return bounds.box();
    }

    Result<Box2d> board::Pad::boundingBox(const Environment& environment) const {
        // The same outlines hitTest() looks in.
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
        return local.box().transformed(at.value_or(geometry::RigidTransform{}).matrix()).boundingBox();
    }

    Result<Box2d> board::FootprintInstanceItem::boundingBox(const Environment& environment) const {
        Bounds local;
        const auto addText = [&](const kicad::Text& text) -> Result<void> {
            if (text.hidden.value_or(false)) {
                return {};
            }
            const auto box = text.measure(environment.fontPaths, environment.useSystemFonts);
            if (!box) {
                return std::unexpected(box.error());
            }
            local.add(*box);
            return {};
        };
        for (const auto& item : footprint.items) {
            Result<void> added;
            kicad::visit(
                [&](const auto& child) {
                    using Child = std::decay_t<decltype(child)>;
                    if constexpr (std::is_same_v<Child, FootprintText> || std::is_same_v<Child, FootprintProperty>) {
                        added = addText(child.attributes.text);
                    } else if constexpr (std::is_same_v<Child, GraphicItem> || std::is_same_v<Child, TextBoxItem> || std::is_same_v<Child, TableItem> ||
                                         std::is_same_v<Child, Pad> || std::is_same_v<Child, ZoneItem> || std::is_same_v<Child, ReferencePointItem> ||
                                         std::is_same_v<Child, BarcodeItem>) {
                        added = local.add(child.boundingBox(environment));
                    }
                },
                item);
            if (!added) {
                return std::unexpected(added.error());
            }
        }
        Matrix3x3d matrix = Matrix3x3d::identity();
        if (transform) {
            matrix = geometry::translationMatrix(transform->translate) * geometry::rotationMatrix(transform->rotate) *
                     geometry::scaleMatrix(transform->scale);
        }
        if (local.empty()) {
            const Point2d at = geometry::transformPoint(matrix, Point2d{});
            return Box2d{at, at};
        }
        return local.box().transformed(matrix).boundingBox();
    }

    // --- Schematic --------------------------------------------------------------

    Result<Box2d> schematic::GraphicItem::boundingBox(const Environment&) const {
        const Box2d box = kicad::visit([](const auto& s) { return Box2d{s.boundingBox()}; }, shape);
        return widened(box, halfWidth(stroke));
    }

    Result<Box2d> schematic::TextItem::boundingBox(const Environment& environment) const {
        return aligned(text.measure(environment.fontPaths, environment.useSystemFonts));
    }

    Result<std::vector<geometry::Polygon2d>> schematic::TextItem::polygons(const Environment& environment) const {
        return text.polygons(environment.fontPaths, environment.useSystemFonts);
    }

    Result<Box2d> schematic::TextBoxItem::boundingBox(const Environment&) const { return widened(placedBox(text.placement, size), halfWidth(stroke)).boundingBox(); }

    Result<std::vector<geometry::Polygon2d>> schematic::TextBoxItem::polygons(const Environment& environment) const {
        return framedText(text, Box2d{{}, size}, text.placement, margins).polygons(environment.fontPaths, environment.useSystemFonts);
    }

    Result<Box2d> schematic::WireItem::boundingBox(const Environment&) const {
        Bounds bounds;
        addPath(bounds, points);
        return widened(bounds.box(), halfWidth(stroke));
    }

    Result<Box2d> schematic::JunctionItem::boundingBox(const Environment&) const { return square(at.position, std::max(diameter.value_or(0.0), 0.0)); }

    Result<Box2d> schematic::NoConnectItem::boundingBox(const Environment& environment) const {
        Bounds local;
        for (const auto& prototype : environment.stylesheet.noConnect) {
            if (auto added = local.add(prototype.boundingBox(environment)); !added) {
                return std::unexpected(added.error());
            }
        }
        if (local.empty()) {
            return Box2d{at.position, at.position};
        }
        return local.box().transformed(at.matrix()).boundingBox();
    }

    Result<Box2d> schematic::BusEntryItem::boundingBox(const Environment&) const {
        return widened(Box2d{at.position, at.position + size.value_or(Point2d{})}, halfWidth(stroke));
    }

    Result<Box2d> schematic::ImageItem::boundingBox(const Environment&) const {
        const auto local = imageBox(data, Point2d{}, scale.value_or(1.0));
        if (!local) {
            return local;
        }
        return local->transformed(at.matrix()).boundingBox();
    }

    Result<Box2d> schematic::RuleAreaItem::boundingBox(const Environment& environment) const { return boundary.boundingBox(environment); }

    Result<Box2d> schematic::SheetPin::boundingBox(const Environment& environment) const {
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

    Result<Box2d> schematic::SheetItem::boundingBox(const Environment&) const { return widened(placedBox(at, size), halfWidth(stroke)).boundingBox(); }

    Result<Box2d> schematic::TableCell::boundingBox(const Environment&) const { return placedBox(text.placement, size).boundingBox(); }

    Result<Box2d> schematic::TableItem::boundingBox(const Environment& environment) const {
        return tableBox(*this, environment);
    }

    // --- Hit testing ------------------------------------------------------------

    bool board::GraphicItem::hitTest(const Environment&, const Point2d& point) const {
        const Point2d origin;
        const double reach = halfWidth(stroke);
        const bool filled = fill && fill->type && *fill->type != FillType::No;
        if (shape == GraphicShape::Arc) {
            return nearArc(point, start.value_or(origin), mid.value_or(origin), end.value_or(origin), reach);
        }
        if (const auto geometry = boardShape(*this)) {
            return hitsShape(point, *geometry, reach, filled);
        }
        return (filled && insidePath(point, points)) || nearPath(point, points, reach, shape == GraphicShape::Polygon);
    }

    bool board::TextItem::hitTest(const Environment& environment, const Point2d& point) const {
        const auto box = text.measure(environment.fontPaths, environment.useSystemFonts);
        return box && box->contains(point);
    }

    bool board::TextBoxItem::hitTest(const Environment& environment, const Point2d& point) const {
        if (points.empty()) {
            return inBoundingBox(*this, environment, point);
        }
        // A turned box is held as its corners.
        const double reach = border.value_or(true) ? halfWidth(stroke) : 0.0;
        return insidePath(point, points) || nearPath(point, points, reach, true);
    }

    bool board::TableCell::hitTest(const Environment&, const Point2d& point) const {
        if (points.empty()) {
            return frameBox(*this).contains(point);
        }
        // A turned cell is held as its corners.
        return insidePath(point, points) || nearPath(point, points, 0.0, true);
    }

    bool board::TableItem::hitTest(const Environment& environment, const Point2d& point) const {
        const double margin = tableMargin(*this);
        return std::ranges::any_of(cells, [&](const TableCell& cell) {
            if (cell.points.empty()) {
                return widened(frameBox(cell), margin).contains(point);
            }
            return cell.hitTest(environment, point) || nearPath(point, cell.points, margin, true);
        });
    }

    bool board::ImageItem::hitTest(const Environment& environment, const Point2d& point) const { return inBoundingBox(*this, environment, point); }

    bool board::TargetItem::hitTest(const Environment&, const Point2d& point) const {
        // The format names the target's shape but does not draw it; this
        // library takes it as two strokes across the square of side `size`,
        // through the middles of its sides for `plus` and its corners for `x`.
        const Vector2d p = point - at.value_or(Point2d{});
        const double half = size.value_or(0.0) / 2.0;
        const double reach = std::max(width.value_or(0.0), 0.0) / 2.0;
        if (shape == TargetShape::Plus) {
            return nearSegment(p, {-half, 0.0}, {half, 0.0}, reach) || nearSegment(p, {0.0, -half}, {0.0, half}, reach);
        }
        return nearSegment(p, {-half, -half}, {half, half}, reach) || nearSegment(p, {-half, half}, {half, -half}, reach);
    }

    bool board::BarcodeItem::hitTest(const Environment&, const Point2d& point) const {
        const auto local = localPoint(at.value_or(geometry::RigidTransform{}).matrix(), point);
        return local && std::ranges::any_of(barcodeFrame(*this), [&](const Box2d& box) { return box.contains(*local); });
    }

    bool board::DrillMapItem::hitTest(const Environment&, const Point2d&) const {
        return false;
    }

    bool board::GridItem::hitTest(const Environment&, const Point2d& point) const {
        const auto local = localPoint(geometry::RigidTransform{at.value_or(Point2d{}), angle}.matrix(), point);
        if (!local) {
            return false;
        }
        const Vector2d reach = extent.value_or(Vector2d{});
        if (kind == GridKind::Cartesian) {
            return std::abs(local->x()) <= reach.x() && std::abs(local->y()) <= reach.y();
        }
        if (local->magnitude() > reach.x()) {
            return false;
        }
        // Positive angles turn x toward y.
        double degrees = std::atan2(local->y(), local->x()) * 180.0 / std::numbers::pi;
        if (degrees < 0.0) {
            degrees += 360.0;
        }
        return degrees <= gridSweep(*this) || *local == Point2d{};
    }

    bool board::SegmentItem::hitTest(const Environment&, const Point2d& point) const {
        return nearSegment(point, start, end, std::max(width.value_or(0.0), 0.0) / 2.0);
    }

    bool board::TrackArcItem::hitTest(const Environment&, const Point2d& point) const {
        return nearArc(point, start, mid, end, std::max(width.value_or(0.0), 0.0) / 2.0);
    }

    bool board::ViaItem::hitTest(const Environment&, const Point2d& point) const {
        return (point - at).magnitude() <= std::max(size.value_or(0.0), 0.0) / 2.0;
    }

    bool board::ReferencePointItem::hitTest(const Environment& environment, const Point2d& point) const { return inBoundingBox(*this, environment, point); }

    bool board::ZoneItem::hitTest(const Environment&, const Point2d& point) const {
        return std::ranges::any_of(polygons, [&](const auto& polygon) { return insidePath(point, polygon.points) || nearPath(point, polygon.points, 0.0, true); });
    }

    bool board::Pad::hitTest(const Environment& environment, const Point2d& point) const {
        const Point2d local = *localPoint(at.value_or(geometry::RigidTransform{}).matrix(), point);
        const PadOutline own = padOutline(*this);
        if (onPad(local, own, environment)) {
            return true;
        }
        return padstack && std::ranges::any_of(padstack->layers, [&](const PadstackLayer& layer) { return onPad(local, layerOutline(layer, own), environment); });
    }

    bool board::FootprintInstanceItem::hitTest(const Environment& environment, const Point2d& point) const {
        Matrix3x3d matrix = Matrix3x3d::identity();
        if (transform) {
            matrix = geometry::translationMatrix(transform->translate) * geometry::rotationMatrix(transform->rotate) *
                     geometry::scaleMatrix(transform->scale);
        }
        const auto local = localPoint(matrix, point);
        if (!local) {
            return false;
        }
        const auto textHit = [&](const kicad::Text& text) {
            if (text.hidden.value_or(false)) {
                return false;
            }
            const auto box = text.measure(environment.fontPaths, environment.useSystemFonts);
            return box && box->contains(*local);
        };
        return std::ranges::any_of(footprint.items, [&](const FootprintItem& item) {
            return kicad::visit(
                [&](const auto& child) {
                    using Child = std::decay_t<decltype(child)>;
                    if constexpr (std::is_same_v<Child, FootprintText> || std::is_same_v<Child, FootprintProperty>) {
                        return textHit(child.attributes.text);
                    } else if constexpr (std::is_base_of_v<kicad::Item, Child>) {
                        return child.hitTest(environment, *local);
                    } else {
                        return false;
                    }
                },
                item);
        });
    }

    bool schematic::GraphicItem::hitTest(const Environment&, const Point2d& point) const {
        return hitsShape(point, shape, halfWidth(stroke), fill && fill->type && *fill->type != FillType::None);
    }

    bool schematic::TextItem::hitTest(const Environment& environment, const Point2d& point) const {
        const auto box = text.measure(environment.fontPaths, environment.useSystemFonts);
        return box && box->contains(point);
    }

    bool schematic::TextBoxItem::hitTest(const Environment&, const Point2d& point) const {
        const Point2d local = *localPoint(text.placement.matrix(), point);
        return widened(Box2d{{}, size}, halfWidth(stroke)).contains(local);
    }

    bool schematic::WireItem::hitTest(const Environment&, const Point2d& point) const { return nearPath(point, points, halfWidth(stroke), false); }

    bool schematic::JunctionItem::hitTest(const Environment&, const Point2d& point) const {
        return (point - at.position).magnitude() <= std::max(diameter.value_or(0.0), 0.0) / 2.0;
    }

    bool schematic::NoConnectItem::hitTest(const Environment& environment, const Point2d& point) const { return inBoundingBox(*this, environment, point); }

    bool schematic::BusEntryItem::hitTest(const Environment&, const Point2d& point) const {
        return nearSegment(point, at.position, at.position + size.value_or(Point2d{}), halfWidth(stroke));
    }

    bool schematic::ImageItem::hitTest(const Environment&, const Point2d& point) const {
        const auto box = imageBox(data, Point2d{}, scale.value_or(1.0));
        return box && box->contains(*localPoint(at.matrix(), point));
    }

    bool schematic::RuleAreaItem::hitTest(const Environment&, const Point2d& point) const {
        const auto* path = kicad::getIf<geometry::BRep2d>(&boundary.shape);
        return path && (insideEdges(point, *path) || nearEdges(point, *path, halfWidth(boundary.stroke), true));
    }

    bool schematic::SheetPin::hitTest(const Environment& environment, const Point2d& point) const {
        if (const auto box = text.measure(environment.fontPaths, environment.useSystemFonts); box && box->contains(point)) {
            return true;
        }
        const auto* prototypes = sheetPinPrototypes(*this, environment);
        const auto local = localPoint(sheetPinFrame(*this), point);
        return prototypes && local && std::ranges::any_of(*prototypes, [&](const GraphicItem& prototype) {
                   return hitsShape(*local, prototype.shape, halfWidth(prototype.stroke), true);
               });
    }

    bool schematic::SheetItem::hitTest(const Environment&, const Point2d& point) const { return widened(placedBox(at, size), halfWidth(stroke)).contains(point); }

    bool schematic::TableCell::hitTest(const Environment&, const Point2d& point) const { return placedBox(text.placement, size).contains(point); }

    bool schematic::TableItem::hitTest(const Environment&, const Point2d& point) const {
        const double margin = tableMargin(*this);
        return std::ranges::any_of(cells, [&](const TableCell& cell) { return widened(placedBox(cell.text.placement, cell.size), margin).contains(point); });
    }

    // --- Worksheet --------------------------------------------------------------

    Result<Box2d> worksheet::GeometryItem::boundingBox(const Setup& setup, const Vector2d& page) const {
        const auto resolve = [&](const Point2d& point, Anchor corner, std::int64_t copy) {
            return resolveCoordinate(Coordinate{point.x(), point.y(), corner}, setup, page, copy, incrementX.value_or(0.0), incrementY.value_or(0.0));
        };
        // A bitmap's box about the origin, decoded once for every copy.
        Box2d bitmap;
        if (const auto* shape = kicad::getIf<Bitmap>(&geometry)) {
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
            kicad::visit(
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
                        const geometry::RigidTransform placement = shape.placement.value_or(geometry::RigidTransform{});
                        const geometry::RigidTransform placed{resolve(placement.position, anchor, copy), placement.angle};
                        positions = {placed.position};
                        Bounds contours;
                        for (const auto& contour : shape.contours) {
                            for (const auto& point : contour.points) {
                                contours.add(geometry::transformPoint(placed.matrix(), point));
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

    Result<std::vector<geometry::Polygon2d>> worksheet::TextItem::polygons(const Setup& setup, const Vector2d& page, const std::vector<fs::path>& fontPaths,
                                                                           bool useSystemFonts) const {
        return outlines(drawnCopies(*this, setup, page), fontPaths, useSystemFonts);
    }

    // --- Drill maps ---------------------------------------------------------------

    namespace {

        std::int64_t nanometres(double mm) { return std::llround(mm * 1e6); }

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
            const board::Pad* pad = nullptr;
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
                    key += hole.slot ? "|s" + std::to_string(nanometres(hole.slot->second.x())) + "x" + std::to_string(nanometres(hole.slot->second.y())) : "|s-";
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
                    key += "|m" + machiningTuple(hole.pad ? hole.pad->frontPostMachining : std::nullopt) + "/" +
                           machiningTuple(hole.pad ? hole.pad->backPostMachining : std::nullopt);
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
            std::ranges::sort(groups, [](const Group& a, const Group& b) {
                return std::tuple(!a.plated, a.diameter, a.key) < std::tuple(!b.plated, b.diameter, b.key);
            });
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
            static constexpr std::array<std::string_view, 12> parts = {"x",  "o",  "+",  "s",  "d",  "xo",
                                                                       "x+", "o+", "os", "od", "+s", "xo+"};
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
            std::vector<board::GraphicItem> outline;
            double size = 0.0;
            double width = 0.0;
            bool guideCross = false;
            bool outlineSlots = false;
        };

        Matrix3x3d footprintMatrix(const board::FootprintInstanceItem& f) {
            if (!f.transform) {
                return Matrix3x3d::identity();
            }
            return geometry::translationMatrix(f.transform->translate) * geometry::rotationMatrix(f.transform->rotate) *
                   geometry::scaleMatrix(f.transform->scale);
        }

        /// Every hole a drill map can mark: pad holes on the normal F.Cu to B.Cu
        /// span, each via on its own layers, and each via backdrill.
        std::vector<DrillHole> drillHoles(const board::Content& board) {
            // A via's effective protection: its own, else the board's default
            // (before board::versions::viaProtectionDefaults, off for all but
            // tenting).
            const bool inherits = board.version >= board::versions::viaProtectionDefaults;
            const board::Setup defaults = board.setup.value_or(board::Setup{});
            const auto side = [](const std::optional<board::ViaProtection>& p, bool front) {
                return p ? (front ? p->front : p->back) : std::optional<bool>{};
            };
            const auto protectionOf = [&](const board::ViaItem& via) {
                const auto pick = [&](std::optional<bool> own, std::optional<bool> fallback, bool always) {
                    return own.value_or((inherits || always) && fallback.value_or(false)) ? '1' : '0';
                };
                return std::string{pick(via.filling, defaults.filling, false),
                                   pick(via.capping, defaults.capping, false),
                                   pick(side(via.covering, true), side(defaults.covering, true), false),
                                   pick(side(via.covering, false), side(defaults.covering, false), false),
                                   pick(side(via.plugging, true), side(defaults.plugging, true), false),
                                   pick(side(via.plugging, false), side(defaults.plugging, false), false),
                                   pick(side(via.tenting, true), side(defaults.tenting, true), true),
                                   pick(side(via.tenting, false), side(defaults.tenting, false), true)};
            };
            std::vector<DrillHole> holes;
            const board::DrillMapSpan normal{"F.Cu", "B.Cu", false, false};
            for (const auto& item : board.items) {
                if (const auto* via = kicad::getIf<board::ViaItem>(&item)) {
                    const board::ViaLayers layers = via->layers.value_or(board::ViaLayers{"F.Cu", "B.Cu"});
                    holes.push_back(DrillHole{via->at, std::nullopt, board::DrillMapSpan{layers.start, layers.end, false, false}, via->drill.value_or(0.0), true, 0,
                                              via->type == board::ViaType::Through ? 1 : 2, protectionOf(*via)});
                    if (via->backdrill) {
                        holes.push_back(DrillHole{via->at, std::nullopt,
                                                  board::DrillMapSpan{via->backdrill->startLayer, via->backdrill->endLayer, true, false},
                                                  via->backdrill->size.value_or(0.0), false, 1, 3, "00000000"});
                    }
                } else if (const auto* f = kicad::getIf<board::FootprintInstanceItem>(&item)) {
                    const Matrix3x3d matrix = footprintMatrix(*f);
                    for (const auto& child : f->footprint.items) {
                        const auto* pad = kicad::getIf<board::Pad>(&child);
                        if (pad == nullptr || !pad->drill || (pad->type != board::PadType::ThroughHole && pad->type != board::PadType::NonPlatedThroughHole)) {
                            continue;
                        }
                        const Matrix3x3d frame = matrix * pad->at.value_or(geometry::RigidTransform{}).matrix() *
                                                 geometry::translationMatrix(pad->drill->offset.value_or(Point2d{}));
                        DrillHole hole{geometry::transformPoint(frame, Point2d{}), std::nullopt, normal, pad->drill->diameter.value_or(0.0),
                                       pad->type == board::PadType::ThroughHole, 0, 4, "00000000", pad};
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
            art.size = std::max(map.size.value_or(0.0), 0.0);
            art.width = std::max(profile.width, 0.0);
            art.guideCross = map.guideCross.value_or(false);
            art.outlineSlots = map.outlineSlots.value_or(false);
            const std::vector<DrillHole> all = drillHoles(board);
            const auto marks = assignMarks(all, profile);
            const bool everything = !map.span || (!map.span->startLayer && !map.span->endLayer);
            for (const auto& hole : all) {
                if (everything || *map.span == hole.span) {
                    art.holes.push_back(hole);
                    art.marks.push_back(marks.at(symbolKey(hole, profile)));
                }
            }
            // The outline is the Edge.Cuts shapes, stroked at the profile width.
            const auto outline = [&](board::GraphicItem g, const Matrix3x3d& matrix) {
                if (g.layer != "Edge.Cuts") {
                    return;
                }
                const auto move = [&](Point2d& p) { p = geometry::transformPoint(matrix, p); };
                for (auto* p : {&g.start, &g.mid, &g.end, &g.center}) {
                    if (*p) {
                        move(**p);
                    }
                }
                for (auto& e : g.points) {
                    if (auto* p = kicad::getIf<Point2d>(&e)) {
                        move(*p);
                    } else if (auto* arc = kicad::getIf<PathArc>(&e)) {
                        move(arc->start);
                        move(arc->mid);
                        move(arc->end);
                    }
                }
                g.stroke = Stroke{};
                g.stroke->width = art.width;
                g.fill.reset();
                art.outline.push_back(std::move(g));
            };
            for (const auto& item : board.items) {
                if (const auto* g = kicad::getIf<board::GraphicItem>(&item)) {
                    outline(*g, Matrix3x3d::identity());
                } else if (const auto* f = kicad::getIf<board::FootprintInstanceItem>(&item)) {
                    for (const auto& child : f->footprint.items) {
                        if (const auto* line = kicad::getIf<board::GraphicItem>(&child)) {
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
            const auto* map = item != nullptr ? kicad::getIf<board::DrillMapItem>(item) : nullptr;
            if (map == nullptr) {
                return std::unexpected(Error{ErrorCode::InvalidArgument, "the item is not a drill map on this board"});
            }
            return map;
        }

    }  // namespace

    Result<Box2d> Board::drillMapBoundingBox(ItemId id, const Environment& environment) const {
        const auto map = drillMapOf(*this, id);
        if (!map) {
            return std::unexpected(map.error());
        }
        const Vector2d offset = (*map)->offset.value_or(Point2d{});
        const DrillMapArtwork art = drillMapArtwork(content(), **map);
        const double reach = (art.guideCross ? art.size : art.size / 2.0) + art.width / 2.0;
        Bounds bounds;
        for (const auto& hole : art.holes) {
            bounds.add(square(hole.at + offset, 2.0 * reach));
            if (art.outlineSlots && hole.slot) {
                const auto& [frame, size] = *hole.slot;
                const Box2d oval{Point2d{-size.x() / 2.0, -size.y() / 2.0}, Point2d{size.x() / 2.0, size.y() / 2.0}};
                bounds.add(widened(oval, art.width / 2.0).transformed(geometry::translationMatrix(offset) * frame));
            }
        }
        for (const auto& graphic : art.outline) {
            const auto box = graphic.boundingBox(environment);
            if (!box) {
                return std::unexpected(box.error());
            }
            bounds.add(box->transformed(geometry::translationMatrix(offset)));
        }
        return bounds.box(Point2d{} + offset);
    }

    Result<bool> Board::drillMapHitTest(ItemId id, const Environment& environment, const Point2d& point) const {
        const auto map = drillMapOf(*this, id);
        if (!map) {
            return std::unexpected(map.error());
        }
        const Point2d unmoved = point - (*map)->offset.value_or(Point2d{});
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
        const Point2d at = unmoved;
        return std::ranges::any_of(art.outline, [&](const board::GraphicItem& g) { return g.hitTest(environment, at); });
    }

}  // namespace kicad
