// Bounding boxes of board, schematic and worksheet items, and the outlines
// of their text.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include "Detail/ImageResolution.hpp"
#include "KiCad/KiCad.hpp"

namespace kicad {

    namespace {

        namespace fs = std::filesystem;
        using geometry::Box2d;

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
                if (const auto* point = std::get_if<Point2d>(&element)) {
                    bounds.add(*point);
                } else if (const auto* arc = std::get_if<PathArc>(&element)) {
                    addArc(bounds, arc->start, arc->mid, arc->end);
                }
            }
        }

        /// The `xy` points of a `pts` list, ignoring arcs and kept records.
        std::vector<Point2d> pathPoints(const std::vector<PathElement>& path) {
            std::vector<Point2d> out;
            for (const auto& element : path) {
                if (const auto* point = std::get_if<Point2d>(&element)) {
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

        /// A table's cells, widened by half its external border's stroke.
        template <class Table>
        Box2d tableBox(const Table& table) {
            Bounds bounds;
            for (const auto& cell : table.cells) {
                bounds.add(cell.boundingBox());
            }
            double margin = 0.0;
            if (table.border && table.border->external.value_or(true)) {
                margin = halfWidth(table.border->stroke);
            }
            return bounds.empty() ? bounds.box() : widened(bounds.box(), margin);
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
        Box2d placedBox(const geometry::RigidTransform& placement, const Vector2d& size) {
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

    }  // namespace

    // --- Board ------------------------------------------------------------------

    Box2d board::Graphic::boundingBox() const {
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

    Result<Box2d> board::TextItem::boundingBox(const std::vector<fs::path>& fontPaths, bool useSystemFonts) const {
        return text.measure(fontPaths, useSystemFonts);
    }

    Result<std::vector<geometry::Polygon2d>> board::TextItem::polygons(const std::vector<fs::path>& fontPaths, bool useSystemFonts) const {
        return text.polygons(fontPaths, useSystemFonts);
    }

    Box2d board::TextBoxItem::boundingBox() const { return widened(frameBox(*this), border.value_or(true) ? halfWidth(stroke) : 0.0); }

    Result<std::vector<geometry::Polygon2d>> board::TextBoxItem::polygons(const std::vector<fs::path>& fontPaths, bool useSystemFonts) const {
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
        return framedText(text, frame.box(), text.placement, margins).polygons(fontPaths, useSystemFonts);
    }

    Box2d board::TableCell::boundingBox() const { return frameBox(*this); }

    Box2d board::Table::boundingBox() const {
        return tableBox(*this);
    }

    Result<Box2d> board::Image::boundingBox() const { return imageBox(data, at.value_or(Point2d{}), scale.value_or(1.0)); }

    Box2d board::Target::boundingBox() const {
        return widened(square(at.value_or(Point2d{}), size.value_or(0.0)), std::max(width.value_or(0.0), 0.0) / 2.0);
    }

    Box2d board::Segment::boundingBox() const {
        return widened(Box2d{start, end}, std::max(width.value_or(0.0), 0.0) / 2.0);
    }

    Box2d board::TrackArc::boundingBox() const {
        Bounds bounds;
        addArc(bounds, start, mid, end);
        return widened(bounds.box(), std::max(width.value_or(0.0), 0.0) / 2.0);
    }

    Box2d board::Via::boundingBox() const { return square(at, size.value_or(0.0)); }

    Box2d board::ReferencePoint::boundingBox() const { return square(at, size.value_or(0.0)); }

    Box2d board::Zone::boundingBox() const {
        Bounds bounds;
        for (const auto& polygon : polygons) {
            addPath(bounds, polygon.points);
        }
        return bounds.box();
    }

    Box2d board::Pad::boundingBox() const {
        Bounds local;
        Vector2d half = size.value_or(Vector2d{}) / 2.0;
        if (shape == PadShape::Trapezoid && rectangleDelta) {
            half += Vector2d{std::abs(rectangleDelta->x()), std::abs(rectangleDelta->y())} / 2.0;
        }
        local.add(Box2d{half * -1.0, half});
        if (padstack) {
            for (const auto& layer : padstack->layers) {
                if (layer.size) {
                    const Point2d offset = layer.offset.value_or(Point2d{});
                    local.add(Box2d{offset - *layer.size / 2.0, offset + *layer.size / 2.0});
                }
                for (const auto& primitive : layer.primitives) {
                    if (const auto* graphic = std::get_if<Graphic>(&primitive)) {
                        local.add(graphic->boundingBox());
                    }
                }
            }
        }
        for (const auto& primitive : primitives) {
            if (const auto* graphic = std::get_if<Graphic>(&primitive)) {
                local.add(graphic->boundingBox());
            }
        }
        return local.box().transformed(at.value_or(geometry::RigidTransform{}).matrix());
    }

    Result<Box2d> board::FootprintInstance::boundingBox(const std::vector<fs::path>& fontPaths, bool useSystemFonts) const {
        Bounds local;
        const auto addText = [&](const kicad::Text& text) -> Result<void> {
            if (text.hidden.value_or(false)) {
                return {};
            }
            const auto box = text.measure(fontPaths, useSystemFonts);
            if (!box) {
                return std::unexpected(box.error());
            }
            local.add(*box);
            return {};
        };
        for (const auto& item : footprint.items()) {
            Result<void> added;
            std::visit(
                [&](const auto& child) {
                    using Child = std::decay_t<decltype(child)>;
                    if constexpr (std::is_same_v<Child, FootprintText> || std::is_same_v<Child, FootprintProperty>) {
                        added = addText(child.attributes.text);
                    } else if constexpr (std::is_same_v<Child, Graphic> || std::is_same_v<Child, TextBoxItem> || std::is_same_v<Child, Table> ||
                                         std::is_same_v<Child, Pad> || std::is_same_v<Child, Zone> || std::is_same_v<Child, ReferencePoint>) {
                        local.add(child.boundingBox());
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
        return local.box().transformed(matrix);
    }

    // --- Schematic --------------------------------------------------------------

    Box2d schematic::Graphic::boundingBox() const {
        const Point2d origin;
        Bounds bounds;
        switch (shape) {
            case Shape::Polyline:
                addPath(bounds, points);
                break;
            case Shape::Arc:
                addArc(bounds, start.value_or(origin), mid.value_or(origin), end.value_or(origin));
                break;
            case Shape::Circle: {
                const Point2d c = center.value_or(origin);
                const double r = std::abs(radius.value_or(0.0));
                bounds.add(c - r);
                bounds.add(c + r);
                break;
            }
            case Shape::Rectangle:
                bounds.add(start.value_or(origin));
                bounds.add(end.value_or(origin));
                break;
            case Shape::Bezier:
                addCurve(bounds, points);
                break;
            case Shape::Ellipse:
            case Shape::EllipseArc:
                addEllipse(bounds, *this, shape == Shape::EllipseArc);
                break;
        }
        return widened(bounds.box(), halfWidth(stroke));
    }

    Result<Box2d> schematic::TextItem::boundingBox(const std::vector<fs::path>& fontPaths, bool useSystemFonts) const {
        return text.measure(fontPaths, useSystemFonts);
    }

    Result<std::vector<geometry::Polygon2d>> schematic::TextItem::polygons(const std::vector<fs::path>& fontPaths, bool useSystemFonts) const {
        return text.polygons(fontPaths, useSystemFonts);
    }

    Box2d schematic::TextBoxItem::boundingBox() const { return widened(placedBox(text.placement, size), halfWidth(stroke)); }

    Result<std::vector<geometry::Polygon2d>> schematic::TextBoxItem::polygons(const std::vector<fs::path>& fontPaths, bool useSystemFonts) const {
        return framedText(text, Box2d{{}, size}, text.placement, margins).polygons(fontPaths, useSystemFonts);
    }

    Box2d schematic::Wire::boundingBox() const {
        Bounds bounds;
        addPath(bounds, points);
        return widened(bounds.box(), halfWidth(stroke));
    }

    Box2d schematic::Junction::boundingBox() const { return square(at.position, std::max(diameter.value_or(0.0), 0.0)); }

    Box2d schematic::NoConnect::boundingBox() const { return {at.position, at.position}; }

    Box2d schematic::BusEntry::boundingBox() const {
        return widened(Box2d{at.position, at.position + size.value_or(Point2d{})}, halfWidth(stroke));
    }

    Result<Box2d> schematic::Image::boundingBox() const { return imageBox(data, at.position, scale.value_or(1.0)); }

    Box2d schematic::RuleArea::boundingBox() const { return boundary.boundingBox(); }

    Result<Box2d> schematic::SheetPin::boundingBox(const std::vector<fs::path>& fontPaths, bool useSystemFonts) const {
        return text.measure(fontPaths, useSystemFonts);
    }

    Box2d schematic::Sheet::boundingBox() const { return widened(placedBox(at, size), halfWidth(stroke)); }

    Box2d schematic::TableCell::boundingBox() const { return placedBox(text.placement, size); }

    Box2d schematic::Table::boundingBox() const {
        return tableBox(*this);
    }

    // --- Worksheet --------------------------------------------------------------

    Result<Box2d> worksheet::GeometryItem::boundingBox(const Setup& setup, const Vector2d& page) const {
        const auto resolve = [&](const Point2d& point, Anchor corner, std::int64_t copy) {
            return resolveCoordinate(Coordinate{point.x(), point.y(), corner}, setup, page, copy, incrementX.value_or(0.0), incrementY.value_or(0.0));
        };
        // A bitmap's box about the origin, decoded once for every copy.
        Box2d bitmap;
        if (const auto* shape = std::get_if<Bitmap>(&geometry)) {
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
            std::visit(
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

}  // namespace kicad
