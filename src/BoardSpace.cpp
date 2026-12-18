// Where a board's items are on it: their footprints, their placement, and
// copies of them in board coordinates.
#include "Detail/BoardSpace.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "Detail/Copper.hpp"
#include "Detail/Pads.hpp"
#include "QiCad/Board.hpp"
#include "QiCad/Board/Items.hpp"
#include "QiCad/Geometry/Transform.hpp"

namespace qicad {

    namespace {

        using geo::BRep2d;
        using geo::Box2d;

        /// How a footprint's placement takes an item placed at some angle in
        /// it: to a frame of its own on the board, and within that, what its
        /// scale does to the item's geometry.
        struct Placing {
            geo::SimilarityTransform footprint;
            geo::RigidTransform position;
            /// Applied to local geometry: the scale turned into the item's
            /// own axes.  The identity with no scale, exactly.
            Matrix3x3d local = Matrix3x3d::identity();
            bool scaled = false;
            /// Whether `local` is one factor, `factor`, on both axes.
            bool even = true;
            double factor = 1.0;
            /// Whether `local` keeps the item's axes square to one another.
            bool square = true;

            [[nodiscard]] double mean() const { return (footprint.scale.x() + footprint.scale.y()) / 2.0; }
        };

        Placing placing(const geo::SimilarityTransform& footprint, const geo::RigidTransform& position) {
            Placing out;
            out.footprint = footprint;
            out.position = detail::boardPlacement(position, out.footprint);
            const Vector2d& scale = out.footprint.scale;
            out.scaled = scale != Vector2d{1.0, 1.0};
            out.even = scale.x() == scale.y();
            out.factor = scale.x();
            if (out.even) {
                if (out.scaled) {
                    out.local = geo::scaleMatrix(scale);
                }
                return out;
            }
            // The turn into the footprint, the scale, and the turn back.
            const double c = position.angle.cos();
            const double s = position.angle.sin();
            const double xx = scale.x() * c * c + scale.y() * s * s;
            const double yy = scale.x() * s * s + scale.y() * c * c;
            double xy = (scale.x() - scale.y()) * c * s;
            // A quarter turn's cosine is a rounding error, not a shear.
            if (std::abs(xy) < 1e-12 * std::max(scale.x(), scale.y())) {
                xy = 0.0;
            }
            out.square = xy == 0.0;
            out.local = geo::affineMatrix(Matrix2x2d{{xx, xy}, {xy, yy}}, Vector2d{});
            return out;
        }

        /// `shape` moved by `placing`'s scale, in the item's own frame.
        board::GraphicShape scaledShape(const board::GraphicShape& shape, const Matrix3x3d& matrix, bool even, double factor, bool square) {
            return qicad::visit(
                [&](const auto& s) -> board::GraphicShape {
                    using S = std::decay_t<decltype(s)>;
                    if constexpr (std::is_same_v<S, geo::Line2d> || std::is_same_v<S, geo::Bezier2d>) {
                        return s.transformed(matrix);
                    } else if constexpr (std::is_same_v<S, Box2d>) {
                        if (square) {
                            return Box2d{geo::transformPoint(matrix, s.start), geo::transformPoint(matrix, s.end)};
                        }
                        const Point2d corners[] = {s.start, {s.end.x(), s.start.y()}, s.end, {s.start.x(), s.end.y()}};
                        BRep2d out{{BRep2d::Loop{}}};
                        for (std::size_t i = 0; i < 4; ++i) {
                            out.loops.front().edges.emplace_back(
                                geo::Line2d{geo::transformPoint(matrix, corners[i]), geo::transformPoint(matrix, corners[(i + 1) % 4])});
                        }
                        return out;
                    } else if constexpr (std::is_same_v<S, geo::RoundBox2d>) {
                        if (even) {
                            return geo::RoundBox2d{Box2d{s.box.start * factor, s.box.end * factor}, s.radius * factor};
                        }
                        return detail::placedShape(s.brep(), matrix);
                    } else if constexpr (std::is_same_v<S, geo::Circle2d>) {
                        if (even) {
                            return geo::Circle2d{s.center * factor, s.radius * factor};
                        }
                        return geo::Ellipse2d{s.center, Vector2d{s.radius, s.radius}, Angled::degrees(0.0)}.transformed(matrix);
                    } else if constexpr (std::is_same_v<S, geo::Arc2d>) {
                        if (even) {
                            return geo::Arc2d{s.center * factor, s.radius * factor, s.start, s.sweep};
                        }
                        return s.transformed(matrix);
                    } else if constexpr (std::is_same_v<S, geo::Ellipse2d>) {
                        if (even) {
                            return geo::Ellipse2d{s.center * factor, s.radii * factor, s.rotation};
                        }
                        return s.transformed(matrix);
                    } else if constexpr (std::is_same_v<S, geo::EllipseArc2d>) {
                        if (even) {
                            return geo::EllipseArc2d{s.center * factor, s.radii * factor, s.rotation, s.start, s.sweep};
                        }
                        return s.transformed(matrix);
                    } else {
                        return detail::placedShape(s, matrix);
                    }
                },
                shape);
        }

        /// The points of a `pts` list moved by `matrix`.
        void movePoints(std::vector<PathElement>& points, const Matrix3x3d& matrix) {
            for (auto& element : points) {
                if (auto* point = qicad::getIf<Point2d>(&element)) {
                    *point = geo::transformPoint(matrix, *point);
                } else if (auto* arc = qicad::getIf<PathArc>(&element)) {
                    *arc = PathArc{geo::transformPoint(matrix, arc->start), geo::transformPoint(matrix, arc->mid), geo::transformPoint(matrix, arc->end)};
                }
            }
        }

        /// A text box or table cell in `footprint`, on the board.
        template <class Box>
        Box boxInBoardSpace(const Box& box, const geo::SimilarityTransform& footprint) {
            if (footprint.scale != Vector2d{1.0, 1.0}) {
                return detail::boxOnBoard(box, footprint);
            }
            // Unscaled, every corner only moves.
            Box out = box;
            const Matrix3x3d matrix = footprint.matrix();
            out.setPosition(detail::boardPlacement(box.position(), footprint));
            if (out.end) {
                out.end = geo::transformPoint(matrix, *out.end);
            }
            movePoints(out.points, matrix);
            return out;
        }

        /// A custom pad's primitives, scaled by `factors` along the pad's
        /// axes: their geometry, but not their strokes or line endings.
        void scalePrimitives(std::vector<board::PadPrimitive>& primitives, const Vector2d& factors) {
            for (auto& primitive : primitives) {
                if (auto* graphic = qicad::getIf<board::ShapeItem>(&primitive)) {
                    // As if in an unturned footprint with the pad's own scales.
                    const Placing placed = placing(geo::SimilarityTransform{{}, {}, factors}, graphic->position());
                    graphic->shape = scaledShape(graphic->shape, placed.local, placed.even, placed.factor, placed.square);
                    graphic->setPosition(placed.position);
                } else if (auto* spoke = qicad::getIf<board::PadThermalVector>(&primitive)) {
                    spoke->start = Point2d{spoke->start.x() * factors.x(), spoke->start.y() * factors.y()};
                    spoke->end = Point2d{spoke->end.x() * factors.x(), spoke->end.y() * factors.y()};
                }
            }
        }

        /// `outline` scaled by `factors`: its size and offset, and its radius
        /// ratio so that its corners keep their radius.
        void scaleOutline(detail::PadOutline& outline, const Vector2d& factors) {
            const double radius = std::clamp(outline.roundrectRratio, 0.0, 0.5) * std::min(outline.size.x(), outline.size.y());
            outline.size = Vector2d{outline.size.x() * factors.x(), outline.size.y() * factors.y()};
            outline.offset = Point2d{outline.offset.x() * factors.x(), outline.offset.y() * factors.y()};
            const double smaller = std::min(outline.size.x(), outline.size.y());
            outline.roundrectRratio = smaller > 0.0 ? radius / smaller : 0.0;
        }

        void scaleOptional(std::optional<double>& length, double factor) {
            if (length) {
                *length *= factor;
            }
        }

        /// `point` on the files' nanometre grid, if it is there but for
        /// rounding.
        Point2d onGrid(Point2d point) {
            for (double* coordinate : {&point.x(), &point.y()}) {
                if (const double whole = detail::nanometres(*coordinate); std::abs(*coordinate - whole) < 1e-9) {
                    *coordinate = whole;
                }
            }
            return point;
        }

    }  // namespace

    // --- Parents -------------------------------------------------------------

    void detail::ParentAccess::setParent(board::FootprintContent& content, const board::FootprintInstanceItem* parent) noexcept {
        const auto set = [parent](auto& child) {
            if constexpr (std::is_base_of_v<board::ParentedItem, std::decay_t<decltype(child)>>) {
                static_cast<board::ParentedItem&>(child)._parent = parent;
            }
        };
        for (auto& item : content.items) {
            std::visit(
                [&](auto& held) {
                    if constexpr (detail::isIndirect<std::decay_t<decltype(held)>>) {
                        if (held) {  // not moved from
                            set(*held);
                        }
                    } else {
                        set(held);
                    }
                },
                item);
        }
    }

    Matrix3x3d board::ParentedItem::parentTransform() const {
        return _parent ? detail::footprintPlacement(*_parent).matrix() : Matrix3x3d::identity();
    }

    void board::FootprintInstanceItem::adoptChildren() noexcept {
        detail::ParentAccess::setParent(footprint, this);
    }

    board::FootprintInstanceItem::FootprintInstanceItem(const FootprintInstanceItem& other)
        : PlacedItem(other),
          ParentedItem(other),
          footprint(other.footprint),
          scale(other.scale),
          placed(other.placed),
          path(other.path),
          sheetname(other.sheetname),
          sheetfile(other.sheetfile),
          unresolvedFrame(other.unresolvedFrame) {
        adoptChildren();
    }

    board::FootprintInstanceItem::FootprintInstanceItem(FootprintInstanceItem&& other) noexcept
        : PlacedItem(std::move(other)),
          ParentedItem(),
          footprint(std::move(other.footprint)),
          scale(other.scale),
          placed(other.placed),
          path(std::move(other.path)),
          sheetname(std::move(other.sheetname)),
          sheetfile(std::move(other.sheetfile)),
          unresolvedFrame(std::move(other.unresolvedFrame)) {
        adoptChildren();
    }

    board::FootprintInstanceItem& board::FootprintInstanceItem::operator=(const FootprintInstanceItem& other) {
        if (this != &other) {
            *this = FootprintInstanceItem(other);
        }
        return *this;
    }

    board::FootprintInstanceItem& board::FootprintInstanceItem::operator=(FootprintInstanceItem&& other) noexcept {
        if (this != &other) {
            PlacedItem::operator=(std::move(other));
            footprint = std::move(other.footprint);
            scale = other.scale;
            placed = other.placed;
            path = std::move(other.path);
            sheetname = std::move(other.sheetname);
            sheetfile = std::move(other.sheetfile);
            unresolvedFrame = std::move(other.unresolvedFrame);
            adoptChildren();
        }
        return *this;
    }

    // --- Copies in board coordinates --------------------------------------------

    board::PadItem board::PadItem::toBoardSpace() const {
        PadItem out = *this;
        if (!parent()) {
            return out;
        }
        const Placing placed = placing(detail::footprintPlacement(*parent()), position());
        out.setPosition(placed.position);
        if (!placed.scaled) {
            return out;
        }
        // Each layer is scaled as its own shape is, so a record's members
        // left to the pad are given here.
        const detail::PadOutline own = detail::padOutline(*this);
        const Vector2d& scale = placed.footprint.scale;
        if (padstack) {
            for (std::size_t i = 0; i < padstack->layers.size(); ++i) {
                detail::PadOutline outline = detail::layerOutline(padstack->layers[i], own);
                const Vector2d factors = detail::padScaleFactors(outline.shape, scale, position().angle);
                scaleOutline(outline, factors);
                PadstackLayer& record = out.padstack->layers[i];
                record.size = outline.size;
                if (record.offset) {
                    record.offset = outline.offset;
                }
                if (record.roundrectRratio || roundrectRratio) {
                    record.roundrectRratio = outline.roundrectRratio;
                }
                scalePrimitives(record.primitives, factors);
            }
        }
        detail::PadOutline outline = own;
        const Vector2d factors = detail::padScaleFactors(shape, scale, position().angle);
        scaleOutline(outline, factors);
        if (size) {
            out.size = outline.size;
        }
        if (roundrectRratio) {
            out.roundrectRratio = outline.roundrectRratio;
        }
        scalePrimitives(out.primitives, factors);
        if (drill) {
            const Vector2d hole = detail::scaledDrillSize(*this, scale);
            if (drill->oval) {
                out.drill->width = drill->width ? std::optional(hole.x()) : std::nullopt;
                out.drill->height = drill->height ? std::optional(hole.y()) : std::nullopt;
            } else if (drill->diameter) {
                out.drill->diameter = hole.x();
            }
            if (drill->offset) {
                out.drill->offset = outline.offset;
            }
        }
        for (auto* opening : {&out.backdrill, &out.tertiaryDrill}) {
            if (*opening) {
                scaleOptional((*opening)->size, placed.mean());
            }
        }
        for (auto* machining : {&out.frontPostMachining, &out.backPostMachining}) {
            if (*machining) {
                scaleOptional((*machining)->size, placed.mean());
            }
        }
        return out;
    }

    board::ShapeItem board::ShapeItem::toBoardSpace() const {
        ShapeItem out = *this;
        if (!parent()) {
            return out;
        }
        const Placing placed = placing(detail::footprintPlacement(*parent()), position());
        out.setPosition(placed.position);
        if (placed.scaled) {
            out.shape = scaledShape(shape, placed.local, placed.even, placed.factor, placed.square);
            if (out.stroke && out.stroke->width) {
                out.stroke->width = detail::nanometres(*out.stroke->width * placed.mean());
            }
        }
        return out;
    }

    board::TextBoxItem board::TextBoxItem::toBoardSpace() const {
        if (!parent()) {
            return *this;
        }
        const geo::SimilarityTransform footprint = detail::footprintPlacement(*parent());
        TextBoxItem out = boxInBoardSpace(*this, footprint);
        if (footprint.scale != Vector2d{1.0, 1.0} && out.stroke && out.stroke->width) {
            out.stroke->width = detail::nanometres(*out.stroke->width * (footprint.scale.x() + footprint.scale.y()) / 2.0);
        }
        return out;
    }

    board::TableItem board::TableItem::toBoardSpace() const {
        TableItem out = *this;
        if (!parent()) {
            return out;
        }
        const geo::SimilarityTransform footprint = detail::footprintPlacement(*parent());
        for (auto& width : out.columnWidths) {
            width *= footprint.scale.x();
        }
        for (auto& height : out.rowHeights) {
            height *= footprint.scale.y();
        }
        for (auto& cell : out.cells) {
            cell = boxInBoardSpace(cell, footprint);
        }
        return out;
    }

    board::DimensionItem board::DimensionItem::toBoardSpace() const {
        DimensionItem out = *this;
        if (!parent()) {
            return out;
        }
        const geo::SimilarityTransform footprint = detail::footprintPlacement(*parent());
        const Matrix3x3d matrix = footprint.matrix();
        const bool scaled = footprint.scale != Vector2d{1.0, 1.0};
        if (type == DimensionType::Orthogonal && !scaled) {
            // Where the direction its height is along, and so its crossbar
            // across, turns to.
            const bool vertical = orientation.value_or(0) == 1;
            const Vector2d along = geo::transformDirection(matrix, vertical ? Vector2d{1.0, 0.0} : Vector2d{0.0, 1.0});
            constexpr double square = 1.0 - 1e-12;
            if (std::abs(along.x()) > square || std::abs(along.y()) > square) {
                const bool nowVertical = std::abs(along.x()) > square;
                if (nowVertical != vertical) {
                    out.orientation = nowVertical ? 1 : 0;
                }
                if (out.height && (nowVertical ? along.x() : along.y()) < 0.0) {
                    out.height = -*out.height;
                }
            } else {
                std::vector<Point2d*> measured;
                for (auto& element : out.points) {
                    if (auto* point = qicad::getIf<Point2d>(&element)) {
                        measured.push_back(point);
                    }
                }
                if (measured.size() >= 2) {
                    const Point2d& p = *measured[0];
                    Point2d& q = *measured[1];
                    // An aligned one's height is to the side the x axis turns
                    // to y on, seen along it.
                    const bool flips = vertical ? q.y() > p.y() : q.x() < p.x();
                    q = vertical ? Point2d{p.x(), q.y()} : Point2d{q.x(), p.y()};
                    if (out.height && flips) {
                        out.height = -*out.height;
                    }
                    out.type = DimensionType::Aligned;
                    out.orientation.reset();
                }
            }
        }
        movePoints(out.points, matrix);
        if (out.text) {
            if (scaled) {
                out.text->text = detail::scaledText(out.text->text, footprint.scale);
            }
            out.text->setPosition(detail::boardPlacement(text->position(), footprint));
        }
        return out;
    }

    board::BarcodeItem board::BarcodeItem::toBoardSpace() const {
        BarcodeItem out = *this;
        if (parent()) {
            const geo::SimilarityTransform footprint = detail::footprintPlacement(*parent());
            out.setPosition(detail::boardPlacement(position(), footprint));
            scaleOptional(out.textHeight, footprint.scale.y());
        }
        return out;
    }

    board::ConstraintItem board::ConstraintItem::toBoardSpace() const {
        return *this;
    }

    board::ImageItem board::ImageItem::toBoardSpace() const {
        ImageItem out = *this;
        if (parent()) {
            const Placing placed = placing(detail::footprintPlacement(*parent()), position());
            out.setPosition(placed.position);
            if (placed.scaled) {
                out.scale = scale.value_or(1.0) * placed.mean();
            }
        }
        return out;
    }

    board::ReferencePointItem board::ReferencePointItem::toBoardSpace() const {
        ReferencePointItem out = *this;
        if (parent()) {
            out.setPosition(detail::boardPlacement(position(), detail::footprintPlacement(*parent())));
        }
        return out;
    }

    board::ZoneItem board::ZoneItem::toBoardSpace() const {
        ZoneItem out = *this;
        if (parent()) {
            const Placing placed = placing(detail::footprintPlacement(*parent()), position());
            out.setPosition(placed.position);
            if (placed.scaled) {
                for (auto& polygon : out.polygons) {
                    polygon.shape = detail::placedShape(std::move(polygon.shape), placed.local);
                }
            }
        }
        return out;
    }

    // --- Tracks --------------------------------------------------------------

    Point2d board::SegmentItem::startPoint() const {
        return position().position;
    }

    Point2d board::SegmentItem::endPoint() const {
        return onGrid(geo::transformPoint(position().matrix(), Point2d{end}));
    }

    BRep2d board::SegmentItem::centreline() const {
        return BRep2d{{{{geo::Line2d{startPoint(), endPoint()}}}}};
    }

    Point2d board::TrackArcItem::startPoint() const {
        return onGrid(geo::transformPoint(position().matrix(), arc.startPoint()));
    }

    Point2d board::TrackArcItem::endPoint() const {
        return onGrid(geo::transformPoint(position().matrix(), arc.endPoint()));
    }

    BRep2d board::TrackArcItem::centreline() const {
        return detail::placedShape(BRep2d{{{{arc}}}}, position().matrix());
    }

}  // namespace qicad
