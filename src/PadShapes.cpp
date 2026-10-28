// The outlines of pads, in the frame of the footprint or board holding them.
#include <algorithm>
#include <cstdint>
#include <cmath>
#include <numbers>
#include <optional>
#include <ranges>
#include <string>
#include <variant>

#include "Detail/Shapes.hpp"
#include "KiCad/KiCad.hpp"

namespace kicad {

    namespace {

        using geometry::Arc2d;
        using geometry::BRep2d;
        using geometry::Line2d;

        /// The arc of the circle about `center` from `from` to `to`, turning
        /// from the x axis toward the y axis.
        Arc2d arcBetween(const Point2d& center, double radius, const Point2d& from, const Point2d& to) {
            const auto angleOf = [&](const Point2d& p) { return std::atan2(p.y() - center.y(), p.x() - center.x()); };
            constexpr double turn = 2.0 * std::numbers::pi;
            double sweep = std::fmod(angleOf(to) - angleOf(from), turn);
            if (sweep < 0.0) {
                sweep += turn;
            }
            return Arc2d{center, radius, geometry::Angled::radians(angleOf(from)), geometry::Angled::radians(sweep)};
        }

        /// `edge` with the line closing it from its end back to its start.
        BRep2d closedByChord(const BRep2d::Edge& edge) {
            return BRep2d{{BRep2d::Loop{{edge, Line2d{BRep2d::endPoint(edge), BRep2d::startPoint(edge)}}}}};
        }

        /// The region a custom pad's primitive covers, in the pad's frame: the
        /// inside of its outline when it is filled (an arc's or curve's closed
        /// by the line between its ends), joined with the stroke of its
        /// outline when it has a stroke width.
        BRep2d primitiveRegion(const board::GraphicItem& graphic) {
            const Point2d origin;
            const Point2d start = graphic.start.value_or(origin);
            const Point2d end = graphic.end.value_or(origin);
            const bool solid = graphic.fill && graphic.fill->type == board::FillType::Yes;
            const double width = graphic.stroke ? graphic.stroke->width.value_or(0.0) : 0.0;
            BRep2d fill;
            BRep2d stroke;
            const auto ofEdge = [&](const BRep2d::Edge& edge) {
                fill = closedByChord(edge);
                stroke = BRep2d::stroke(edge, width);
            };
            switch (graphic.shape) {
                case board::GraphicShape::Line:
                    stroke = Line2d{start, end}.strokeBrep(width);
                    break;
                case board::GraphicShape::Arc:
                    if (const auto arc = detail::arcThrough(start, graphic.mid.value_or(origin), end)) {
                        ofEdge(*arc);
                    } else {
                        stroke = Line2d{start, end}.strokeBrep(width);
                    }
                    break;
                case board::GraphicShape::Curve: {
                    std::vector<Point2d> points;
                    for (const auto& element : graphic.points) {
                        if (const auto* point = std::get_if<Point2d>(&element)) {
                            points.push_back(*point);
                        }
                    }
                    if (points.size() == 4) {
                        ofEdge(geometry::Bezier2d{points[0], points[1], points[2], points[3]});
                    }
                    break;
                }
                case board::GraphicShape::Rectangle: {
                    const geometry::Box2d box{start, end};
                    const geometry::RoundBox2d rounded{{box.min(), box.max()}, graphic.radius.value_or(0.0)};
                    fill = rounded.brep();
                    stroke = rounded.strokeBrep(width);
                    break;
                }
                case board::GraphicShape::Circle: {
                    const Point2d center = graphic.center.value_or(origin);
                    const geometry::Circle2d circle{center, (graphic.end.value_or(center) - center).magnitude()};
                    fill = circle.brep();
                    stroke = circle.strokeBrep(width);
                    break;
                }
                case board::GraphicShape::Polygon:
                    fill = BRep2d{{detail::pathLoop(graphic.points)}};
                    if (auto& edges = fill.loops.front().edges; !edges.empty() && BRep2d::endPoint(edges.back()) != BRep2d::startPoint(edges.front())) {
                        edges.emplace_back(Line2d{BRep2d::endPoint(edges.back()), BRep2d::startPoint(edges.front())});
                    }
                    stroke = fill.stroked(width);
                    break;
                case board::GraphicShape::Ellipse:
                case board::GraphicShape::EllipseArc: {
                    const geometry::Ellipse2d ellipse{graphic.center.value_or(origin), {graphic.majorRadius.value_or(0.0), graphic.minorRadius.value_or(0.0)},
                                                      graphic.rotationAngle.value_or(geometry::Angled{})};
                    if (graphic.shape == board::GraphicShape::Ellipse) {
                        fill = ellipse.brep();
                        stroke = ellipse.strokeBrep(width);
                        break;
                    }
                    // Forward from start to end, the whole ellipse when they
                    // differ by a whole number of turns, as Bounds.cpp sweeps it.
                    const geometry::Angled from = graphic.startAngle.value_or(geometry::Angled{});
                    const geometry::Angled to = graphic.endAngle.value_or(geometry::Angled{});
                    constexpr double turn = 2.0 * std::numbers::pi;
                    double sweep = std::fmod(to.radians() - from.radians(), turn);
                    sweep = sweep < 0.0 ? sweep + turn : sweep;
                    if (sweep == 0.0 && to.radians() != from.radians()) {
                        sweep = turn;
                    }
                    ofEdge(geometry::EllipseArc2d{ellipse.center, ellipse.radii, ellipse.rotation, from, geometry::Angled::radians(sweep)});
                    break;
                }
            }
            if (!solid || fill.loops.empty()) {
                return stroke;
            }
            return fill.simplified().united(stroke);
        }

        /// The outline of a rectangle of half-extents `half`, its corners
        /// rounded to `radius` and the corners named by `chamfer` cut back
        /// `cut` along both edges, as Bounds.cpp's onPad reads them: a corner
        /// both rounded and chamfered is the part of the rounded corner on the
        /// inner side of the chamfer.
        BRep2d::Loop rectangleLoop(const Vector2d& half, double radius, double cut, const board::ChamferCorners& chamfer) {
            struct Corner {
                Point2d at;
                Vector2d toPrevious;
                Vector2d toNext;
                bool chamfered;
            };
            // Turning from the x axis toward the y axis, starting along the
            // side at the smallest y.  y grows downward, so the top corners are
            // at -y.
            const Corner corners[] = {
                {{half.x(), -half.y()}, {-1, 0}, {0, 1}, chamfer.topRight},
                {{half.x(), half.y()}, {0, -1}, {-1, 0}, chamfer.bottomRight},
                {{-half.x(), half.y()}, {1, 0}, {0, -1}, chamfer.bottomLeft},
                {{-half.x(), -half.y()}, {0, 1}, {1, 0}, chamfer.topLeft},
            };
            BRep2d::Loop loop;
            std::optional<Point2d> last;
            std::optional<Point2d> first;
            const auto lineTo = [&](const Point2d& to) {
                if (last && *last != to) {
                    loop.edges.emplace_back(Line2d{*last, to});
                }
                if (!first) {
                    first = to;
                }
                last = to;
            };
            for (const Corner& c : corners) {
                // Points of the corner as distances along its two sides.
                const auto local = [&](double along, double across) { return c.at + c.toPrevious * along + c.toNext * across; };
                const Point2d center = local(radius, radius);
                const bool cuts = c.chamfered && cut > 0.0;
                if (cuts && cut >= radius) {
                    lineTo(local(cut, 0.0));
                    lineTo(local(0.0, cut));
                    continue;
                }
                // The chamfer meets the rounded corner where along + across =
                // cut, at s = cut - 2r about its centre.
                const double s = cut - 2.0 * radius;
                const double discriminant = 2.0 * radius * radius - s * s;
                if (radius > 0.0) {
                    lineTo(local(radius, 0.0));
                    if (cuts && discriminant > 0.0) {
                        const double d = std::sqrt(discriminant);
                        const Point2d in = local(radius + (s + d) / 2.0, radius + (s - d) / 2.0);
                        const Point2d out = local(radius + (s - d) / 2.0, radius + (s + d) / 2.0);
                        loop.edges.emplace_back(arcBetween(center, radius, *last, in));
                        last = in;
                        lineTo(out);
                        loop.edges.emplace_back(arcBetween(center, radius, out, local(0.0, radius)));
                    } else {
                        loop.edges.emplace_back(arcBetween(center, radius, *last, local(0.0, radius)));
                    }
                    last = local(0.0, radius);
                } else {
                    lineTo(c.at);
                }
            }
            lineTo(*first);
            return loop;
        }

        /// The members a pad, or a layer of its padstack, shapes itself with.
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

        /// Whether `pattern`, a name in a pad's `layers`, names `layer`:
        /// itself, `*.SUFFIX` for every layer with that suffix, or `F&B.SUFFIX`
        /// for the front and back ones.
        bool namesLayer(const std::string& pattern, const std::string& layer) {
            if (pattern == layer) {
                return true;
            }
            const auto dot = pattern.find('.');
            if (dot == std::string::npos || !layer.ends_with(pattern.substr(dot))) {
                return false;
            }
            const std::string side = pattern.substr(0, dot);
            const std::string layerSide = layer.substr(0, layer.size() - (pattern.size() - dot));
            return side == "*" || (side == "F&B" && (layerSide == "F" || layerSide == "B"));
        }

        /// Whether `layer` is an inner copper layer, `In<N>.Cu`.
        bool innerCopper(const std::string& layer) { return layer.starts_with("In") && layer.ends_with(".Cu") && layer != "In.Cu"; }

        /// The members `pad` shapes itself with on `layer`: those of the
        /// padstack layer naming it (`Inner` naming every inner copper layer
        /// in `front_inner_back` mode), each one it leaves out taken from the
        /// pad, or the pad's own when no padstack layer names it.
        /// ErrorCode::InvalidArgument when the pad is not on `layer`.
        Result<PadOutline> outlineOn(const board::Pad& pad, const std::string& layer) {
            if (std::ranges::none_of(pad.layers, [&](const std::string& pattern) { return namesLayer(pattern, layer); })) {
                return std::unexpected(Error{ErrorCode::InvalidArgument, "the pad is not on layer " + layer});
            }
            const PadOutline own{pad.shape,
                                 pad.size.value_or(Vector2d{}),
                                 Point2d{},
                                 pad.roundrectRratio.value_or(0.0),
                                 pad.chamferRatio.value_or(0.0),
                                 pad.chamfer.value_or(board::ChamferCorners{}),
                                 pad.rectangleDelta.value_or(Vector2d{}),
                                 &pad.primitives};
            if (!pad.padstack || pad.padstack->mode.value_or(board::PadstackMode::Normal) == board::PadstackMode::Normal) {
                return own;
            }
            const std::string name = pad.padstack->mode == board::PadstackMode::FrontInnerBack && innerCopper(layer) ? "Inner" : layer;
            const auto found = std::ranges::find(pad.padstack->layers, name, &board::PadstackLayer::name);
            if (found == pad.padstack->layers.end()) {
                return own;
            }
            return PadOutline{found->shape.value_or(own.shape),
                              found->size.value_or(own.size),
                              found->offset.value_or(Point2d{}),
                              found->roundrectRratio.value_or(own.roundrectRratio),
                              found->chamferRatio.value_or(own.chamferRatio),
                              found->chamfer.value_or(own.chamfer),
                              found->rectangleDelta.value_or(own.rectangleDelta),
                              &found->primitives};
        }

        /// The outline `pad` describes, in the pad's own frame (before `at`).
        Result<BRep2d> padOutline(const PadOutline& pad) {
            const Vector2d half = pad.size / 2.0;
            const double smaller = std::min(pad.size.x(), pad.size.y());
            const auto placed = [&](BRep2d outline) { return outline.transformed(geometry::translationMatrix(pad.offset)); };
            switch (pad.shape) {
                case board::PadShape::Circle:
                    return placed(geometry::Circle2d{Point2d{}, half.x()}.brep());
                case board::PadShape::Oval:
                    return placed(geometry::RoundBox2d{{half * -1.0, half}, smaller / 2.0}.brep());
                case board::PadShape::Trapezoid: {
                    const Vector2d d = pad.rectangleDelta / 2.0;
                    const Point2d corners[] = {{-half.x() - d.y(), -half.y() - d.x()},
                                               {half.x() + d.y(), -half.y() + d.x()},
                                               {half.x() - d.y(), half.y() - d.x()},
                                               {-half.x() + d.y(), half.y() + d.x()}};
                    BRep2d::Loop loop;
                    for (std::size_t i = 0; i < 4; ++i) {
                        loop.edges.emplace_back(Line2d{corners[i], corners[(i + 1) % 4]});
                    }
                    return placed(BRep2d{{std::move(loop)}});
                }
                case board::PadShape::Custom: {
                    BRep2d out{{rectangleLoop(half, 0.0, 0.0, {})}};
                    for (const auto& primitive : *pad.primitives) {
                        if (const auto* graphic = std::get_if<board::GraphicItem>(&primitive)) {
                            out = out.united(primitiveRegion(*graphic));
                        }
                    }
                    return placed(std::move(out));
                }
                case board::PadShape::Rectangle:
                case board::PadShape::RoundRectangle:
                    break;
            }
            const double radius = pad.shape == board::PadShape::RoundRectangle ? std::clamp(pad.roundrectRratio, 0.0, 0.5) * smaller : 0.0;
            const double cut = std::clamp(pad.chamferRatio, 0.0, 0.5) * smaller;
            return placed(BRep2d{{rectangleLoop(half, radius, cut, pad.chamfer)}});
        }

        /// The outline of `pad` on `layer`, moved by `matrix`.
        Result<BRep2d> padOutline(const board::Pad& pad, const std::string& layer, const Matrix3x3d& matrix) {
            return outlineOn(pad, layer).and_then([](const PadOutline& outline) { return padOutline(outline); }).transform([&](BRep2d outline) {
                return outline.transformed(matrix);
            });
        }

        /// Whether `pad` is one of `items`, by address.
        bool holds(const std::vector<board::FootprintItem>& items, const board::Pad& pad) {
            return std::ranges::any_of(items, [&](const board::FootprintItem& item) { return std::get_if<board::Pad>(&item) == &pad; });
        }

        Error notHeld(const char* where) { return Error{ErrorCode::InvalidArgument, std::string("the pad is not one of ") + where}; }

    }  // namespace

    Result<geometry::BRep2d> Footprint::brep(const board::Pad& pad, const std::string& layer) const {
        if (!holds(items(), pad)) {
            return std::unexpected(notHeld("this footprint's pads"));
        }
        return padOutline(pad, layer, pad.at.value_or(geometry::RigidTransform{}).matrix());
    }

    Result<geometry::BRep2d> Board::brep(const board::Pad& pad, const std::string& layer) const {
        for (const auto& item : items()) {
            const auto* instance = std::get_if<board::FootprintInstanceItem>(&item);
            if (!instance || !holds(instance->footprint.items, pad)) {
                continue;
            }
            Matrix3x3d matrix = pad.at.value_or(geometry::RigidTransform{}).matrix();
            if (const auto& t = instance->transform) {
                matrix = geometry::translationMatrix(t->translate) * geometry::rotationMatrix(t->rotate) * geometry::scaleMatrix(t->scale) * matrix;
            }
            return padOutline(pad, layer, matrix);
        }
        return std::unexpected(notHeld("this board's footprints' pads"));
    }

    Result<geometry::BRep2d> Board::brep(const board::Pad& pad, std::int64_t layer) const {
        const auto found = std::ranges::find(layers(), layer, &board::LayerDefinition::id);
        if (found == layers().end()) {
            return std::unexpected(Error{ErrorCode::InvalidArgument, "the board defines no layer " + std::to_string(layer)});
        }
        return brep(pad, found->name);
    }

}  // namespace kicad
